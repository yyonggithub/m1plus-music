"""NetEase cache export (patch/neexport.c, patch/netag.c; docs/modules/neexport.md): container tag writing,
sanitized paths, background move worker, selection UI and API detail/lyric fetching."""
import json
import struct
from harness import *   # noqa: F401,F403  (test/patch.py initialises the harness before loading a module)

NT_SRC = '/mnt/mmc/ne-audio/1001.mp3'
NT_DST = '/mnt/mmc/Music/Artist/Album/1001.mp3.m1tmp'
NT_COVER = '/mnt/mmc/ne-covers/cover.jpg'
NT_TYPE = {'mp3': 1, 'flac': 2, 'm4a': 3}


def s32(v): return v - (1 << 32) if v & 0x80000000 else v


def _nt_job(m, src, dst, type='mp3', title=None, artist=None, album_artist=None, album=None, lyrics=None,
            track=0, disc=0, year=0, cover_path=None):
    """48-byte nt_job_t: src@0..cover_path@44 (patch/netag.h)."""
    def ptr(s): return m.cstr(s) if s is not None else 0
    t = NT_TYPE.get(type.lower(), 0) if isinstance(type, str) else type
    job = m.alloc(48)
    m.u.mem_write(job, struct.pack('<12I', ptr(src), ptr(dst), t, ptr(title), ptr(artist), ptr(album_artist),
                                   ptr(album), ptr(lyrics), track, disc, year, ptr(cover_path)))
    return job


def _flac_blocks(data):
    """[(type, payload, last)] from a FLAC stream starting at its fLaC marker."""
    assert data.startswith(b'fLaC')
    p, out = 4, []
    while p + 4 <= len(data):
        h = data[p:p + 4]
        last = 1 if h[0] & 0x80 else 0
        n = int.from_bytes(h[1:4], 'big')
        p += 4
        out.append((h[0] & 0x7f, data[p:p + n], last))
        p += n
        if last:
            break
    return out


def _mp4_box(t, payload):
    return struct.pack('>I', 8 + len(payload)) + t + payload


def _mp4_fixture(moov_first=True, include_udta=True):
    """Minimal M4A: ftyp, one mdat of audio, and moov (mvhd + trak/.../stco pointing at the audio)."""
    audio = b'\x01\x02\x03\x04' + b'AUDIO' * 16
    ftyp = _mp4_box(b'ftyp', b'M4A ' + b'\0' * 4 + b'mp42' + b'isom')
    mdat = _mp4_box(b'mdat', audio)

    def make_moov(offset):
        stco = _mp4_box(b'stco', b'\0' * 4 + struct.pack('>II', 1, offset))
        trak = _mp4_box(b'trak', _mp4_box(b'mdia', _mp4_box(b'minf', _mp4_box(b'stbl', stco))))
        body = _mp4_box(b'mvhd', b'\0' * 100) + trak + (_mp4_box(b'udta', b'') if include_udta else b'')
        return _mp4_box(b'moov', body)

    probe = make_moov(0)
    if moov_first:
        moov = make_moov(len(ftyp) + len(probe) + 8)
        src = ftyp + moov + mdat
    else:
        moov = make_moov(len(ftyp) + 8)
        src = ftyp + mdat + moov
    return src, audio


def _mp4_boxes(data, start=0, end=None):
    """[(type, payload_start, box_end)] of sibling boxes in data[start:end] (32/64-bit sizes, size 0 to end)."""
    end = len(data) if end is None else end
    out, p = [], start
    while p + 8 <= end:
        size = int.from_bytes(data[p:p + 4], 'big')
        hdr = 8
        if size == 1:
            assert p + 16 <= end, 'truncated MP4 64-bit box header'
            size = int.from_bytes(data[p + 8:p + 16], 'big')
            hdr = 16
        elif size == 0:
            size = end - p
        assert size >= hdr and p + size <= end, 'bad MP4 box size'
        out.append((bytes(data[p + 4:p + 8]), p + hdr, p + size))
        p += size
    assert p == end, 'trailing bytes in MP4 boxes'
    return out


def _mp4_atoms(data):
    return _mp4_boxes(data)


def _mp4_mdat(data):
    for t, s, e in _mp4_boxes(data):
        if t == b'mdat':
            return bytes(data[s:e])
    return None


def _mp4_ilst(data):
    def find(start, end, path):
        for t, s, e in _mp4_boxes(data, start, end):
            if t != path[0]:
                continue
            if len(path) == 1:
                return bytes(data[s:e])
            r = find(s + 4 if t == b'meta' else s, e, path[1:])
            if r is not None:
                return r
        return None
    return find(0, len(data), [b'moov', b'udta', b'meta', b'ilst']) or b''


def _mp4_hdlr(data):
    def find(start, end, path):
        for t, s, e in _mp4_boxes(data, start, end):
            if t != path[0]:
                continue
            if len(path) == 1:
                return bytes(data[s:e])
            r = find(s + 4 if t == b'meta' else s, e, path[1:])
            if r is not None:
                return r
        return None
    return find(0, len(data), [b'moov', b'udta', b'meta', b'hdlr']) or b''


def _mp4_stco_offsets(data):
    out = []

    def walk(start, end):
        for t, s, e in _mp4_boxes(data, start, end):
            if t == b'stco':
                n = int.from_bytes(data[s + 4:s + 8], 'big')
                out.extend(int.from_bytes(data[s + 8 + i * 4:s + 12 + i * 4], 'big') for i in range(n))
            elif t in (b'moov', b'trak', b'mdia', b'minf', b'stbl', b'edts', b'dinf', b'udta'):
                walk(s, e)
    walk(0, len(data))
    return out


def tag_tests(ctx):
    """nt_type_of and nt_write MP3 ID3v2.4 and FLAC Vorbis-comment tags, covers, lyrics, old-tag skip and refusals."""
    expect = ctx.expect
    m = Machine()
    src_data = b'ID3\x03\x00\x00\x00\x00\x00\x00OLD' + b'\xff\xfb' + b'A' * 64
    cover = jpeg_header(16) + b'X' * 8
    m.fs[NT_SRC] = src_data
    m.fs[NT_COVER] = cover
    job = _nt_job(m, NT_SRC, NT_DST, 'mp3', title='歌 Song', artist='Artist', album_artist='Album Artist',
                  album='Album', lyrics='[00:01.00]你好', track=3, disc=1, year=2020, cover_path=NT_COVER)
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=2_000_000))
    expect(r == 0 and NT_DST not in m.fail, 'nt_write returns NT_OK for an mp3 job')
    data = bytes(m.fs[NT_DST])
    expect(data.startswith(b'ID3\x04\x00\x00') and b'\x00' in data[6:10], 'mp3 output starts with an ID3v2.4 header')
    expect(b'TIT2' in data and '歌 Song'.encode() in data and b'TPE1' in data and b'TPE2' in data and b'TALB' in data,
           'ID3 text frames are written in UTF-8')
    expect(b'TRCK' in data and b'3/0' in data and b'TPOS' in data and b'1/0' in data and b'TDRC' in data and b'2020' in data,
           'track/disc/year frames are written')
    expect(b'USLT' in data and b'APIC' in data and b'image/jpeg' in data and cover in data,
           'USLT lyrics and APIC JPEG cover are written')
    expect('[00:01.00]你好'.encode() in data, 'the USLT text is the UTF-8 lyrics')
    expect(data.endswith(b'\xff\xfb' + b'A' * 64) and b'OLD' not in data,
           'the old ID3v2 tag is skipped and audio bytes are copied unchanged')

    expect(m.call(PSYMS['nt_type_of'], a0=m.cstr('MP3')) == 1
           and m.call(PSYMS['nt_type_of'], a0=m.cstr('flac')) == 2
           and m.call(PSYMS['nt_type_of'], a0=m.cstr('M4A')) == 3
           and m.call(PSYMS['nt_type_of'], a0=m.cstr('ogg')) == 0,
           'nt_type_of maps mp3/flac/m4a case-insensitively and refuses others')

    m = Machine()
    m.fs[NT_SRC] = src_data
    job = _nt_job(m, NT_SRC, NT_DST, 'mp3', title='Song', lyrics='\ufeff[00:01.00]你好')
    expect(s32(m.call(PSYMS['nt_write'], a0=job, count=2_000_000)) == 0
           and b'\xef\xbb\xbf' not in m.fs[NT_DST] and '[00:01.00]你好'.encode() in m.fs[NT_DST],
           'a UTF-8 BOM on the lyrics is not written into USLT')

    no_id3 = b'\xff\xfb' + b'B' * 48
    m = Machine()
    m.fs[NT_SRC] = no_id3
    job = _nt_job(m, NT_SRC, NT_DST, 'mp3', title='No Tag')
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=2_000_000))
    expect(r == 0 and bytes(m.fs[NT_DST]).startswith(b'ID3') and bytes(m.fs[NT_DST]).endswith(no_id3),
           'a no-ID3 MP3 starting with an MPEG frame is exported with its audio bytes unchanged')
    for label, data in (('empty', b''), ('arbitrary', b'not an mpeg frame')):
        m = Machine()
        m.fs[NT_SRC] = data
        job = _nt_job(m, NT_SRC, NT_DST, 'mp3', title='Bad')
        r = s32(m.call(PSYMS['nt_write'], a0=job, count=200_000))
        expect(r == -1 and NT_DST not in m.fs,
               f'{label} MP3 input without an ID3 tag is refused as NT_EFORMAT and creates no dst')

    m = Machine()
    src, dst = '/mnt/mmc/ne-audio/2.ogg', '/mnt/mmc/Music/bad.m1tmp'
    m.fs[src] = b'data'
    job = _nt_job(m, src, dst, 'ogg')
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=200_000))
    expect(r == -1 and dst not in m.fs, 'an unknown type returns NT_EFORMAT and creates no dst')

    m = Machine()
    m.fs[NT_SRC] = src_data
    m.fail.add(('write', NT_DST))
    job = _nt_job(m, NT_SRC, NT_DST, 'mp3', title='Song')
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=2_000_000))
    expect(r == -2 and NT_DST not in m.fs, 'a failed write removes dst and returns NT_EIO')

    m = Machine()
    old_vc = struct.pack('<I', 1) + b'v' + struct.pack('<I', 1) + struct.pack('<I', 9) + b'TITLE=Old'
    flac_src = (b'ID3\x03\x00\x00\x00\x00\x00\x00JUNK' + b'fLaC'
                + bytes([0x00, 0x00, 0x00, 0x22]) + b'\x00' * 34
                + bytes([0x84]) + len(old_vc).to_bytes(3, 'big') + old_vc
                + b'\xff\xf8' + b'F' * 64)
    m.fs[NT_SRC] = flac_src
    m.fs[NT_COVER] = cover
    job = _nt_job(m, NT_SRC, NT_DST, 'flac', title='歌 Song', artist='Artist', album_artist='Album Artist',
                  album='Album', lyrics='[00:01.00]你好', track=3, disc=1, year=2020, cover_path=NT_COVER)
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=2_000_000))
    expect(r == 0 and NT_DST not in m.fail, 'nt_write returns NT_OK for a flac job')
    data = bytes(m.fs[NT_DST])
    expect(not data.startswith(b'ID3') and data.startswith(b'fLaC'), 'leading ID3v2 before FLAC is dropped')
    blocks = _flac_blocks(data)
    expect([b[0] for b in blocks][:2] == [0, 4] and blocks[-1][2] == 1
           and all(b[2] == 0 for b in blocks[:-1]), 'metadata layout ends with the last flag')
    vc = blocks[1][1]
    expect(b'TITLE=\xe6\xad\x8c Song' in vc and b'ARTIST=Artist' in vc and b'ALBUM=Album' in vc
           and b'TRACKNUMBER=3' in vc and b'DATE=2020' in vc and b'LYRICS=[00:01.00]' in vc,
           'Vorbis comments carry UTF-8 tags and lyrics')
    expect(b'ALBUMARTIST=Album Artist' in vc and b'DISCNUMBER=1' in vc,
           'Vorbis comments include album artist and disc number')
    expect(any(b[0] == 6 for b in blocks) and b'\x03' in blocks[-1][1] and b'image/jpeg' in blocks[-1][1]
           and cover in blocks[-1][1], 'a front-cover PICTURE block is written')
    expect(data.endswith(b'\xff\xf8' + b'F' * 64) and b'Old' not in data,
           'old VORBIS_COMMENT is replaced and audio frames are unchanged')

    m = Machine()
    m.fs[NT_SRC] = b'not a flac file'
    job = _nt_job(m, NT_SRC, NT_DST, 'flac', title='Song')
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=200_000))
    expect(r == -1 and NT_DST not in m.fs, 'non-FLAC input returns NT_EFORMAT and creates no dst')

    m = Machine()
    m.fs[NT_SRC] = flac_src
    m.fs[NT_COVER] = cover
    m.fail.add(('write', NT_DST))
    job = _nt_job(m, NT_SRC, NT_DST, 'flac', title='Song', cover_path=NT_COVER)
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=2_000_000))
    expect(r == -2 and NT_DST not in m.fs, 'a failed FLAC write removes dst and returns NT_EIO')

    for moov_first in (True, False):
        src_mp4, audio = _mp4_fixture(moov_first)
        m = Machine()
        m.fs[NT_SRC] = src_mp4
        m.fs[NT_COVER] = cover
        job = _nt_job(m, NT_SRC, NT_DST, 'm4a', title='歌 Song', artist='Artist', album_artist='Album Artist',
                      album='Album', lyrics='[00:01.00]你好', track=3, disc=1, year=2020, cover_path=NT_COVER)
        r = s32(m.call(PSYMS['nt_write'], a0=job, count=8_000_000))
        expect(r == 0 and NT_DST not in m.fail, f'nt_write returns NT_OK for an m4a job (moov_first={moov_first})')
        data = bytes(m.fs[NT_DST])
        expect(data[:4] in (struct.pack('>I', 24),) or b'ftyp' in data[:40], 'M4A output keeps ftyp')
        atoms = _mp4_atoms(data)
        ilst = _mp4_ilst(data)
        expect(b'\xa9nam' in ilst and '歌 Song'.encode() in ilst and b'\xa9ART' in ilst and b'aART' in ilst
               and b'\xa9alb' in ilst, 'iTunes ilst text atoms are written')
        expect(b'trkn' in ilst and b'\x00\x03\x00\x00' in ilst and b'disk' in ilst and b'\xa9day' in ilst,
               'trkn/disk/year atoms are written')
        expect(_mp4_hdlr(data) == b'\0' * 8 + b'mdirappl' + b'\0' * 9, 'meta hdlr marks mdir/appl')
        expect(b'covr' in ilst and cover in ilst and b'\xa9lyr' in ilst and '你好'.encode() in ilst,
               'covr JPEG and lyrics atoms are written')
        expect(_mp4_mdat(data) == audio and _mp4_stco_offsets(data)[0] == data.index(b'mdat') + 4,
               'mdat bytes preserved and stco offset still points at the audio')
        expect(sorted(a[0] for a in atoms) == [b'ftyp', b'mdat', b'moov'],
               'top-level ftyp/mdat/moov boxes are preserved')

    m = Machine()
    m.fs[NT_SRC] = b'not an mp4 file'
    job = _nt_job(m, NT_SRC, NT_DST, 'm4a', title='Song')
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=500_000))
    expect(r == -1 and NT_DST not in m.fs, 'non-MP4 input returns NT_EFORMAT and creates no dst')

    m = Machine()
    m.fs[NT_SRC] = _mp4_fixture(True)[0][:-3]
    job = _nt_job(m, NT_SRC, NT_DST, 'm4a', title='Song')
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=500_000))
    expect(r == -1 and NT_DST not in m.fs, 'a truncated MP4 returns NT_EFORMAT and creates no dst')

    ftyp = _mp4_box(b'ftyp', b'M4A ' + b'\0' * 4 + b'mp42' + b'isom')
    mdat1 = _mp4_box(b'mdat', b'ONE!' * 8)
    mdat2 = _mp4_box(b'mdat', b'TWO!' * 8)

    def split_moov(o1, o2):
        stco = _mp4_box(b'stco', b'\0' * 4 + struct.pack('>III', 2, o1, o2))
        trak = _mp4_box(b'trak', _mp4_box(b'mdia', _mp4_box(b'minf', _mp4_box(b'stbl', stco))))
        return _mp4_box(b'moov', _mp4_box(b'mvhd', b'\0' * 100) + trak)

    probe = split_moov(0, 0)
    split_src = ftyp + mdat1 + split_moov(len(ftyp) + 8, len(ftyp) + len(mdat1) + len(probe) + 8) + mdat2
    m = Machine()
    m.fs[NT_SRC] = split_src
    job = _nt_job(m, NT_SRC, NT_DST, 'm4a', title='Song')
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=1_000_000))
    expect(r == -1 and NT_DST not in m.fs,
           'a split-mdat MP4 (mdat before and after moov) is refused as NT_EFORMAT and creates no dst')

    m = Machine()
    m.fs[NT_SRC] = _mp4_fixture(True)[0]
    m.fail.add(('write', NT_DST))
    job = _nt_job(m, NT_SRC, NT_DST, 'm4a', title='Song')
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=2_000_000))
    expect(r == -2 and NT_DST not in m.fs, 'a failed M4A write removes dst and returns NT_EIO')

    # nt_write_step: 64 KiB progress callback and mid-audio cancellation removes dst
    class StepM(Machine):
        def __init__(self):
            super().__init__()
            self.cb = self.alloc(4)
            self.steps, self.abort_at = [], None
            self.handlers[self.cb] = 'nt_step'

        def _hook(self, u, address, size, _):
            if address == self.cb:
                a0, a2, a3, sp = (u.reg_read(r) for r in (UC_MIPS_REG_A0, UC_MIPS_REG_A2, UC_MIPS_REG_A3, UC_MIPS_REG_SP))
                done = a2 | (a3 << 32)
                total = self.word(sp + 16) | (self.word(sp + 20) << 32)
                self.steps.append((a0, done, total))
                ret = 1 if self.abort_at is not None and len(self.steps) >= self.abort_at else 0
                u.reg_write(UC_MIPS_REG_V0, ret)
                u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA))
                return
            return super()._hook(u, address, size, _)

    ms = StepM()
    big_audio = b'\xff\xfb' + b'A' * (3 * 65536 + 1234)
    ms.fs[NT_SRC] = b'ID3\x03\x00\x00\x00\x00\x00\x00' + big_audio
    job = _nt_job(ms, NT_SRC, NT_DST, 'mp3', title='Big')
    ms.abort_at = 2
    r = s32(ms.call(PSYMS['nt_write_step'], a0=job, a1=ms.cb, a2=0x1234, count=4_000_000))
    expect(r == -4 and NT_DST not in ms.fs and len(ms.steps) == 2
           and all(c[0] == 0x1234 for c in ms.steps)
           and [c[1] for c in ms.steps] == [65536, 131072]
           and ms.steps[0][2] == ms.steps[1][2] > 131072,
           f'nt_write_step reports 64 KiB audio chunks and aborts mid-copy with NT_ECANCEL, removing dst ({ms.steps})')
    ms.abort_at = None
    ms.steps.clear()
    r = s32(ms.call(PSYMS['nt_write_step'], a0=job, a1=ms.cb, a2=0x1234, count=8_000_000))
    expect(r == 0 and NT_DST in ms.fs and len(ms.steps) == 4
           and ms.steps[-1][1] == len(big_audio) and ms.steps[-1][2] == len(big_audio) + 10 + 14
           and ms.fs[NT_DST].endswith(big_audio),
           f'nt_write_step with a continuing callback writes the whole file and reports progress ({len(ms.steps)}, {ms.steps[-1:]})')

    # FLAC mid-metadata/audio cancellation and M4A callback wiring
    ms = StepM()
    flac_big = b'fLaC' + bytes([0x80, 0, 0, 34]) + bytes(34) + b'\xff\xf8' + b'F' * (2 * 65536 + 77)
    ms.fs[NT_SRC] = flac_big
    job = _nt_job(ms, NT_SRC, NT_DST, 'flac', title='Big')
    ms.abort_at = 2
    r = s32(ms.call(PSYMS['nt_write_step'], a0=job, a1=ms.cb, a2=0, count=4_000_000))
    expect(r == -4 and NT_DST not in ms.fs and len(ms.steps) == 2
           and ms.steps[0][1] == 34 and ms.steps[1][1] == 34 + 65536,
           f'FLAC nt_write_step aborts at a chunk boundary after the metadata copy ({ms.steps})')
    ms = StepM()
    ms.fs[NT_SRC] = _mp4_fixture(True)[0]
    job = _nt_job(ms, NT_SRC, NT_DST, 'm4a', title='Song')
    ms.abort_at = 1
    r = s32(ms.call(PSYMS['nt_write_step'], a0=job, a1=ms.cb, a2=0, count=4_000_000))
    expect(r == -4 and NT_DST not in ms.fs and len(ms.steps) == 1 and ms.steps[0][1] > 0,
           f'M4A nt_write_step calls the step callback and removes dst on cancel ({ms.steps})')


def protect_tests(ctx):
    """Export protection set (ne_cache_export_protect/clear) merges with playback protection during cache eviction."""
    expect = ctx.expect
    NE = sibling('netease')
    m = NE._ne_cache_m()
    data = b'fLaC' + b'x' * 2996
    for sid in ('101', '102', '103'):
        NE._cache_file(m, sid, 'flac', data)
    NE._cache_index(m, [
        {'id': '101', 'title': 'One', 'size': 3000, 'last': 1, 'saved': 1},
        {'id': '102', 'title': 'Two', 'size': 3000, 'last': 2, 'saved': 2},
        {'id': '103', 'title': 'Three', 'size': 3000, 'last': 3, 'saved': 3},
    ])

    def lookup(sid):
        return s32(m.call(PSYMS['ne_cache_lookup'], a0=m.cstr(sid), a1=0, count=5_000_000))

    def set_reserved(v):
        m.call(PSYMS['ne_cache_set_reserved'], a0=v & 0xffffffff, a1=v >> 32, count=1_000_000)

    def protect(current, ids):
        arr = m.alloc(4 * len(ids)) if ids else 0
        for i, sid in enumerate(ids or ()):
            m.setword(arr + 4 * i, m.cstr(sid))
        m.call(PSYMS['ne_cache_protect_set'], a0=m.cstr(current) if current else 0, a1=arr,
               a2=len(ids or ()), count=1_000_000)

    def export_protect(ids):
        arr = m.alloc(4 * len(ids))
        for i, sid in enumerate(ids):
            m.setword(arr + 4 * i, m.cstr(sid))
        m.call(PSYMS['ne_cache_export_protect'], a0=arr, a1=len(ids), count=1_000_000)

    def download_cap(need):
        cap_addr = m.alloc(8)
        m.u.mem_write(cap_addr, bytes(8))
        r = s32(m.call(PSYMS['ne_cache_download_cap'], a0=need & 0xffffffff, a1=need >> 32, a2=cap_addr,
                      count=5_000_000))
        return r, struct.unpack('<Q', bytes(m.u.mem_read(cap_addr, 8)))[0]

    full = 8 << 30
    set_reserved(full - 9000)
    protect(None, ['101'])
    export_protect(['102'])
    r, cap = download_cap(3000)
    expect(r == 1 and cap == 3000 and lookup('101') == 1 and lookup('102') == 1 and lookup('103') == 0
           and f'{NE.NE_AUDIO_DIR}/103.flac' not in m.fs,
           f'a download needing room evicts only the unprotected 103, keeping playback 101 and export 102 ({r}, {cap})')

    set_reserved(full - 6000)
    protect('103', None)
    r, cap = download_cap(3000)
    expect(r == 1 and cap == 3000 and lookup('101') == 0 and lookup('102') == 1
           and f'{NE.NE_AUDIO_DIR}/101.flac' not in m.fs and f'{NE.NE_AUDIO_DIR}/102.flac' in m.fs,
           f'replacing the playback set with 103 leaves export 102 protected and evicts 101 ({r}, {cap})')

    set_reserved(full - 3000)
    r = download_cap(3000)[0]
    expect(r == 0 and lookup('102') == 1,
           'while export protection still holds 102, a full cache with no unprotected entry refuses room')

    m.call(PSYMS['ne_cache_export_clear'], count=1_000_000)
    r, cap = download_cap(3000)
    expect(r == 1 and cap == 3000 and lookup('102') == 0 and f'{NE.NE_AUDIO_DIR}/102.flac' not in m.fs,
           f'after ne_cache_export_clear the next request evicts 102 ({r}, {cap})')

    arr = m.alloc(4)
    m.setword(arr, m.cstr('102'))
    m.calloc_fail_size = 32
    r = s32(m.call(PSYMS['ne_cache_export_protect'], a0=arr, a1=1, count=1_000_000))
    m.calloc_fail_size = 0
    expect(r == 0, f'ne_cache_export_protect reports failure when its set allocation fails ({r})')
    r = s32(m.call(PSYMS['ne_cache_export_protect'], a0=arr, a1=1, count=1_000_000))
    expect(r == 1, f'ne_cache_export_protect reports success when the set is installed ({r})')
    m.call(PSYMS['ne_cache_export_clear'], count=1_000_000)


K_LYRIC, K_DETAIL, K_ALBUM_META, K_XLYRIC = 11, 14, 15, 16
META_OFF = 284   # sizeof the fields before meta in ne_result_t


def _meta_result(m, kind, gen):
    """ne_api_take_match into a ne_result_t buffer, decode the inline ne_meta_t and free the result."""
    NE = sibling('netease')
    out = m.alloc(NE.RES_SIZE)
    m.u.mem_write(out, bytes(NE.RES_SIZE))
    if m.call(PSYMS['ne_api_take_match'], a0=kind, a1=gen, a2=out, count=5_000_000) != 1:
        return None
    raw = bytes(m.u.mem_read(out, NE.RES_SIZE))

    def text(off, n): return raw[off:off + n].split(b'\0', 1)[0].decode('utf-8', 'replace')

    def num(off): return struct.unpack_from('<I', raw, off)[0]

    meta = {'title': text(META_OFF, 128), 'artist': text(META_OFF + 128, 256),
            'album': text(META_OFF + 384, 128), 'album_artist': text(META_OFF + 512, 128),
            'album_id': text(META_OFF + 640, 32), 'cover_url': text(META_OFF + 672, 256),
            'track': num(META_OFF + 928), 'disc': num(META_OFF + 932), 'year': num(META_OFF + 936),
            'artist_id': text(META_OFF + 940, 32), 'artist_name': text(META_OFF + 972, 128)}
    res = {'kind': s32(num(0)), 'gen': num(4), 'code': s32(num(8)), 'song_id': text(240, 32), 'meta': meta}
    m.call(PSYMS['ne_result_free'], a0=out, count=2_000_000)
    res['freed'] = m.word(out + 276) == 0 and m.word(out + 280) == 0
    return res


def api_export_tests(ctx):
    """NetEase song/album detail and explicit lyric API jobs (patch/neparse.c, patch/neapi.c)."""
    expect = ctx.expect
    NE = sibling('netease')
    JAR = 'MUSIC_U=token; __csrf=csrf'
    EMPTY_META = {'title': '', 'artist': '', 'album': '', 'album_artist': '', 'album_id': '', 'cover_url': '',
                  'track': 0, 'disc': 0, 'year': 0, 'artist_id': '', 'artist_name': ''}

    def body(x):
        return {'rc': 0, 'code': 200, 'body': json.dumps(x, ensure_ascii=False).encode()}

    def work(m):
        expect(m.thread is not None, 'queueing the job starts the worker')
        m.call(m.thread[0], a0=m.thread[1], count=1 << 30)

    # /api/v3/song/detail: one-id c form, matching songs[] entry parsed into ne_meta_t
    songs = [{'id': 77, 'name': '歌', 'ar': [{'id': 123, 'name': 'A'}, {'id': 124, 'name': 'B'}],
              'al': {'id': 55, 'name': 'Album', 'picUrl': 'https://p1.music.126.net/c'},
              'dt': 1000, 'no': 4, 'publishTime': 1577836800000}]
    m = NE.api_m([body({'code': 200, 'songs': songs})], jar=JAR)
    rr = s32(m.call(PSYMS['ne_api_song_detail'], a0=m.cstr('77'), a1=9, count=2_000_000))
    expect(rr == NE.NE_OK, f'song detail command queues ({rr})')
    work(m)
    res = _meta_result(m, K_DETAIL, 9)
    expect(res is not None and res['kind'] == K_DETAIL and res['gen'] == 9 and res['code'] == NE.NE_OK
           and res['song_id'] == '77' and res['freed']
           and res['meta'] == {'title': '歌', 'artist': 'A, B', 'album': 'Album', 'album_artist': '',
                               'album_id': '55', 'cover_url': 'https://p1.music.126.net/c',
                               'track': 4, 'disc': 0, 'year': 2020,
                               'artist_id': '123', 'artist_name': 'A'},
           f'song detail meta carries title/artists/album/album id/cover/track/year/primary artist ({res})')
    req = m.site.reqs[0]
    expect(req['url'] == 'https://interface.music.163.com/api/v3/song/detail'
           and json.loads(NE.form_dict(req)['c']) == [{'id': 77}],
           f'song detail POSTs one id in the song-detail c form ({req["url"]}, {req["form"]})')

    # picks the matching songs[] entry (not just songs[0])
    reordered = [dict(songs[0], id=88, name='Other'), songs[0]]
    m = NE.api_m([body({'code': 200, 'songs': reordered})], jar=JAR)
    m.call(PSYMS['ne_api_song_detail'], a0=m.cstr('77'), a1=10, count=2_000_000)
    work(m)
    res = _meta_result(m, K_DETAIL, 10)
    expect(res is not None and res['meta']['title'] == '歌' and res['meta']['album_id'] == '55',
           f'song detail uses the entry matching the requested id ({res})')

    # empty or missing ar leaves both the joined artist and the primary artist fields empty
    for label, song in (('empty ar', dict(songs[0], ar=[])),
                        ('missing ar', {k: v for k, v in songs[0].items() if k != 'ar'})):
        m = NE.api_m([body({'code': 200, 'songs': [song]})], jar=JAR)
        rr = s32(m.call(PSYMS['ne_api_song_detail'], a0=m.cstr('77'), a1=13, count=2_000_000))
        work(m)
        res = _meta_result(m, K_DETAIL, 13)
        expect(rr == NE.NE_OK and res is not None and res['meta']['artist'] == ''
               and res['meta']['artist_id'] == '' and res['meta']['artist_name'] == '',
               f'{label}: empty joined and primary artist ({res})')

    # zero, negative or non-numeric ids are missing metadata, not a partial or corrupted id
    for label, ar, al, album_id, artist_id, artist_name in (
            ('zero artist id', [{'id': 0, 'name': 'A'}], {'id': 55, 'name': 'Album'}, '55', '', 'A'),
            ('zero string artist id', [{'id': '0', 'name': 'A'}], {'id': 55, 'name': 'Album'}, '55', '', 'A'),
            ('negative artist id', [{'id': -5, 'name': 'A'}], {'id': 55, 'name': 'Album'}, '55', '', 'A'),
            ('non-numeric artist id', [{'id': 'abc', 'name': 'A'}], {'id': 55, 'name': 'Album'}, '55', '', 'A'),
            ('zero album id', [{'id': 123, 'name': 'A'}], {'id': 0, 'name': 'Album'}, '', '123', 'A')):
        m = NE.api_m([body({'code': 200, 'songs': [{'id': 77, 'name': 'S', 'ar': ar, 'al': al}]})], jar=JAR)
        rr = s32(m.call(PSYMS['ne_api_song_detail'], a0=m.cstr('77'), a1=14, count=2_000_000))
        work(m)
        res = _meta_result(m, K_DETAIL, 14)
        expect(rr == NE.NE_OK and res is not None and res['meta']['album_id'] == album_id
               and res['meta']['artist_id'] == artist_id and res['meta']['artist_name'] == artist_name
               and res['meta']['artist'] == 'A',
               f'{label}: malformed or zero ids are missing metadata ({res})')

    # an id string that does not fit the field is missing metadata, as an overlong numeric token is: it must not be truncated
    for label, ar, al, album_id, artist_id in (
            ('overlong string artist id', [{'id': '1' * 40, 'name': 'A'}], {'id': 55, 'name': 'Album'}, '55', ''),
            ('overlong string album id', [{'id': 123, 'name': 'A'}], {'id': '2' * 40, 'name': 'Album'}, '', '123'),
            ('longest fitting string artist id', [{'id': '9' * 31, 'name': 'A'}], {'id': 55, 'name': 'Album'}, '55',
             '9' * 31)):
        m = NE.api_m([body({'code': 200, 'songs': [{'id': 77, 'name': 'S', 'ar': ar, 'al': al}]})], jar=JAR)
        rr = s32(m.call(PSYMS['ne_api_song_detail'], a0=m.cstr('77'), a1=15, count=2_000_000))
        work(m)
        res = _meta_result(m, K_DETAIL, 15)
        expect(rr == NE.NE_OK and res is not None and res['meta']['album_id'] == album_id
               and res['meta']['artist_id'] == artist_id and res['meta']['artist_name'] == 'A',
               f'{label}: an id string that does not fit is missing metadata, one that fits is kept ({res})')

    # /api/v1/album/<id>: album artist/year plus matching song track/disc
    album_payload = {'code': 200, 'album': {'id': 55, 'artist': {'name': 'Album Artist'}, 'publishTime': 1577836800000},
                     'songs': [{'id': 77, 'no': 4}]}
    m = NE.api_m([body(album_payload)], jar=JAR)
    rr = s32(m.call(PSYMS['ne_api_album_detail'], a0=m.cstr('55'), a1=m.cstr('77'), a2=11, count=2_000_000))
    expect(rr == NE.NE_OK, f'album detail command queues ({rr})')
    work(m)
    res = _meta_result(m, K_ALBUM_META, 11)
    expect(res is not None and res['kind'] == K_ALBUM_META and res['gen'] == 11 and res['code'] == NE.NE_OK
           and res['song_id'] == '77' and res['freed']
           and res['meta']['album_artist'] == 'Album Artist' and res['meta']['album_id'] == '55'
           and res['meta']['track'] == 4 and res['meta']['disc'] == 0 and res['meta']['year'] == 2020,
           f'album meta fills album artist/track/disc/year and album id ({res})')
    req = m.site.reqs[0]
    expect(req['url'] == 'https://interface.music.163.com/api/v1/album/55' and req['form'] == [] and req['body'] == b'',
           f'album detail POSTs an empty form to /api/v1/album/<id> ({req["url"]}, {req["body"]})')

    # matching song in songs[], cd string as disc, multiple album artists joined like song artists
    album2 = {'code': 200, 'album': {'id': 56, 'artists': [{'name': 'One'}, {'name': 'Two'}], 'publishTime': 1609459200000},
              'songs': [{'id': 78, 'no': 1, 'cd': '1'}, {'id': 79, 'no': 2, 'cd': '02'}]}
    m = NE.api_m([body(album2)], jar=JAR)
    m.call(PSYMS['ne_api_album_detail'], a0=m.cstr('56'), a1=m.cstr('79'), a2=12, count=2_000_000)
    work(m)
    res = _meta_result(m, K_ALBUM_META, 12)
    expect(res is not None and res['meta']['album_artist'] == 'One, Two' and res['meta']['track'] == 2
           and res['meta']['disc'] == 2 and res['meta']['year'] == 2021,
           f'album meta matches the requested song and parses cd as disc ({res})')

    # explicit export lyric: reuses /api/song/lyric parse/cache, result kind NE_KIND_XLYRIC
    lrc = '[00:01.00]Hi'
    m = NE.api_m([body({'code': 200, 'lrc': {'lyric': lrc}})], jar=JAR)
    rr = s32(m.call(PSYMS['ne_api_export_lyric'], a0=m.cstr('77'), a1=10, count=2_000_000))
    expect(rr == NE.NE_OK, f'export lyric command queues ({rr})')
    work(m)
    res = _meta_result(m, K_XLYRIC, 10)
    expect(res is not None and res['kind'] == K_XLYRIC and res['gen'] == 10 and res['code'] == NE.NE_OK
           and res['song_id'] == '77' and res['freed']
           and m.call(PSYMS['ne_lyric_cache_exists'], a0=m.cstr('77'), count=2_000_000) == 1,
           f'export lyric returns NE_KIND_XLYRIC NE_OK, caches the LRC and keeps the song id ({res})')
    req = m.site.reqs[0]
    expect(req['url'] == 'https://interface.music.163.com/api/song/lyric'
           and NE.form_dict(req) == {'id': '77', 'lv': '1', 'kv': '1', 'tv': '-1'},
           f'export lyric reuses the /api/song/lyric form POST ({req["url"]}, {req["form"]})')
    pth = m.alloc(96)
    m.call(PSYMS['ne_lyric_cache_path'], a0=m.cstr('77'), a1=pth, a2=96, count=2_000_000)
    expect(m.fs.get(m.read_cstr(pth)) == b'\xef\xbb\xbf' + lrc.encode(), 'export lyric caches the UTF-8 BOM LRC file')

    m = NE.api_m([body({'code': 200, 'lrc': {'lyric': ''}})], jar=JAR)
    rr = s32(m.call(PSYMS['ne_api_export_lyric'], a0=m.cstr('78'), a1=11, count=2_000_000))
    work(m)
    res = _meta_result(m, K_XLYRIC, 11)
    expect(rr == NE.NE_OK and res is not None and res['kind'] == K_XLYRIC and res['gen'] == 11
           and res['code'] == NE.NE_NOLYRICS and res['song_id'] == '78'
           and m.call(PSYMS['ne_lyric_cache_exists'], a0=m.cstr('78'), count=2_000_000) == 0,
           f'empty export lyric is NE_NOLYRICS without a cache file ({res})')

    # queued playback lyrics and export lyrics never consume each other (kind-matched takes, either queue order)
    lyric_ans = body({'code': 200, 'lrc': {'lyric': '[00:01.00]A'}})
    m = NE.api_m([lyric_ans, lyric_ans], jar=JAR)
    m.call(PSYMS['ne_api_export_lyric'], a0=m.cstr('81'), a1=20, count=2_000_000)
    m.call(PSYMS['ne_api_lyric'], a0=m.cstr('82'), a1=21, count=2_000_000)
    work(m)
    r_l = _meta_result(m, K_LYRIC, 21)
    r_x = _meta_result(m, K_XLYRIC, 20)
    expect(r_l is not None and r_l['kind'] == K_LYRIC and r_l['song_id'] == '82' and r_l['code'] == NE.NE_OK
           and r_x is not None and r_x['kind'] == K_XLYRIC and r_x['song_id'] == '81' and r_x['code'] == NE.NE_OK,
           f'an export lyric result does not swallow a queued playback lyric ({r_l}, {r_x})')
    m = NE.api_m([lyric_ans, lyric_ans], jar=JAR)
    m.call(PSYMS['ne_api_lyric'], a0=m.cstr('82'), a1=21, count=2_000_000)
    m.call(PSYMS['ne_api_export_lyric'], a0=m.cstr('81'), a1=20, count=2_000_000)
    work(m)
    x2 = _meta_result(m, K_XLYRIC, 20)
    l2 = _meta_result(m, K_LYRIC, 21)
    expect(x2 is not None and x2['kind'] == K_XLYRIC and x2['song_id'] == '81'
           and l2 is not None and l2['kind'] == K_LYRIC and l2['song_id'] == '82',
           f'a playback lyric result does not swallow a queued export lyric ({x2}, {l2})')

    # failures and business errors return NE_ERR/NE_AUTH and leave the inline meta zeroed
    for label, ans, want in (
            ('song detail HTTP 500', {'rc': 0, 'code': 500, 'body': b''}, NE.NE_ERR),
            ('song detail business 500', body({'code': 500, 'songs': songs}), NE.NE_ERR),
            ('song detail malformed', body({'code': 200, 'songs': 'bad'}), NE.NE_ERR)):
        m = NE.api_m([ans], jar=JAR)
        rr = s32(m.call(PSYMS['ne_api_song_detail'], a0=m.cstr('77'), a1=9, count=2_000_000))
        work(m)
        res = _meta_result(m, K_DETAIL, 9)
        expect(rr == NE.NE_OK and res is not None and res['kind'] == K_DETAIL and res['gen'] == 9
               and res['code'] == want and res['meta'] == EMPTY_META,
               f'{label}: code {want} with zeroed meta ({res})')

    for label, ans in (('album HTTP 500', {'rc': 0, 'code': 500, 'body': b''}),
                       ('album business 500', body({'code': 500, 'album': album_payload['album'],
                                                    'songs': album_payload['songs']}))):
        m = NE.api_m([ans], jar=JAR)
        rr = s32(m.call(PSYMS['ne_api_album_detail'], a0=m.cstr('55'), a1=m.cstr('77'), a2=11, count=2_000_000))
        work(m)
        res = _meta_result(m, K_ALBUM_META, 11)
        expect(rr == NE.NE_OK and res is not None and res['kind'] == K_ALBUM_META and res['code'] == NE.NE_ERR
               and res['meta'] == EMPTY_META, f'{label}: NE_ERR with zeroed meta ({res})')

    for label, ans, want in (
            ('export lyric HTTP 500', {'rc': 0, 'code': 500, 'body': b''}, NE.NE_ERR),
            ('export lyric auth 301', body({'code': 301, 'lrc': {'lyric': lrc}}), NE.NE_AUTH)):
        m = NE.api_m([ans], jar=JAR)
        rr = s32(m.call(PSYMS['ne_api_export_lyric'], a0=m.cstr('79'), a1=12, count=2_000_000))
        work(m)
        res = _meta_result(m, K_XLYRIC, 12)
        expect(rr == NE.NE_OK and res is not None and res['kind'] == K_XLYRIC and res['code'] == want
               and res['meta'] == EMPTY_META
               and m.call(PSYMS['ne_lyric_cache_exists'], a0=m.cstr('79'), count=2_000_000) == 0,
               f'{label}: code {want}, no cache file and zeroed meta ({res})')

    # unsafe ids are refused before queueing/starting the worker
    m = NE.api_m([], jar=JAR)
    expect(s32(m.call(PSYMS['ne_api_song_detail'], a0=m.cstr('77/88'), a1=1, count=2_000_000)) == NE.NE_ERR
           and s32(m.call(PSYMS['ne_api_album_detail'], a0=m.cstr('55/1'), a1=m.cstr('77'), a2=1, count=2_000_000)) == NE.NE_ERR
           and s32(m.call(PSYMS['ne_api_album_detail'], a0=m.cstr('55'), a1=m.cstr('7 7'), a2=1, count=2_000_000)) == NE.NE_ERR
           and s32(m.call(PSYMS['ne_api_album_detail'], a0=m.cstr('55'), a1=0, a2=1, count=2_000_000)) == NE.NE_ERR
           and s32(m.call(PSYMS['ne_api_export_lyric'], a0=m.cstr('x' * 32), a1=1, count=2_000_000)) == NE.NE_ERR
           and m.thread is None and not m.site.reqs,
           'invalid song/album ids are refused before queueing')


# ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------
# Shared LVGL folder picker destination mode (patch/lvedit.c lvlupick_open_destination, patch/neexport.c).
CARD = {
    '/mnt/mmc': [('Hi-Res', 4), ('.m1plus', 4), ('lost+found', 4), ('readme.mp3', 8),
                 ('Downloads', 4), ('Albums', 4)],
    '/mnt/mmc/Hi-Res': [('DSD', 4), ('FLAC 24-96', 4), ('x.flac', 8)],
    '/mnt/mmc/Hi-Res/DSD': [('Mastered', 4)],
    '/mnt/mmc/Hi-Res/DSD/Mastered': [],
    '/mnt/mmc/Hi-Res/FLAC 24-96': [('a.flac', 8)],
    '/mnt/mmc/Downloads': [],
    '/mnt/mmc/Albums': [('Rock', 4), ('Pop', 4)],
    '/mnt/mmc/Albums/Rock': [('Deep', 4)],
    '/mnt/mmc/Albums/Pop': [],
    '/mnt/mmc/Albums/Rock/Deep': [],
}
ROOT_ORDER = ['Albums', 'Downloads', 'Hi-Res']

def move_picker_machine(card=None):
    """The shared LVGL folder picker on a fake card, its destination callback as a trap."""
    LVE = sibling('lvedit')

    class MoveLV(LVE.LVE):
        def __init__(self, listing):
            super().__init__(listing=listing)
            self.dest_paths, self.dest_ret = [], 1

        def _hook(self, u, address, size, data):
            if self.handlers.get(address) == 'dest_cb':
                self.dest_paths.append(self.read_cstr(u.reg_read(UC_MIPS_REG_A0)))
                u.reg_write(UC_MIPS_REG_V0, self.dest_ret & 0xffffffff)
                u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA))
                return
            return super()._hook(u, address, size, data)

    m = MoveLV({k: list(v) for k, v in (card or CARD).items()})
    m.cb = m.alloc(8)
    m.handlers[m.cb] = 'dest_cb'
    return m


def picker_model(m):
    """The LVGL folder picker's current model: title, pill, notes and rows (patch/lvedit.c lve_lp.m)."""
    import struct
    LVNE = sibling('lvne')
    p = PSYMS['lve_lp'] + 4
    w = lambda off: m.word(p + off)
    s = lambda off: LVNE.u8read(m, w(off)) if w(off) else ''
    n = w(0)
    fn = w(72)
    buf = m.alloc(64)
    rows = []
    for i in range(n):
        m.u.mem_write(buf, bytes(64))
        m.call(fn, a0=i, a1=buf, count=2_000_000)
        raw = bytes(m.u.mem_read(buf, 56))
        rows.append({'title': LVNE.u8read(m, struct.unpack_from('<I', raw, 0)[0]),
                     'flags': struct.unpack_from('<i', raw, 20)[0]})
    return {'title': s(76), 'count': n, 'pill0': s(96), 'pill1': s(100), 'notes': s(168),
            'empty': s(80), 'selall': s(224) if w(224) else '', 'mark': w(188), 'rows': rows}


def picker_painted(m):
    LVNE = sibling('lvne')
    recs = LVNE._capture(m, ('lvu_put_text',), lambda: (m.call(PSYMS['lvl_redraw'], count=100000), m.tick()))
    return [txt for n, a, st, txt in recs if n == 'lvu_put_text']


def move_picker_tests(ctx):
    """Shared LVGL folder picker destination mode: folder browsing (including empty/leaf folders), Move Here
    path callback, start path, Back/cancel, and real neexport arming/disarming; removed legacy assets/pages."""
    expect = ctx.expect
    import os
    import pod_i18n
    import pod_pages as P
    LVE = sibling('lvedit')
    NE_ = sibling('netease')
    NAV_H, ROW_H = LVE.NAV_H, 52
    Y0 = NAV_H + 8 + O['SG_PILL_H'] + 8

    raw_ui = os.path.join(WORK, 'rootfs/release/assets/default/raw/ui')
    for a in ('m1plus_neset', 'm1plus_netquality', 'm1plus_necache', 'm1plus_lupick'):
        expect(not os.path.exists(os.path.join(raw_ui, a + '.bin')), f'{a} AWTK asset is not built')
    expect(all(k not in P.PAGE_ORDER for k in ('m1plus_neset', 'm1plus_netquality', 'm1plus_necache', 'm1plus_lupick'))
           and not any(hasattr(P, x) for x in ('NESET_PAGE', 'NEQUAL_PAGE', 'NECACHE_PAGE', 'LUPICK_PAGE')),
           'the NetEase AWTK settings/pickers and folder picker are not in the page registry')
    expect('lupick_open' not in PSYMS and 'lupick_open_move' not in PSYMS, 'the legacy AWTK picker entry points are gone')
    expect('Move Here' in pod_i18n.TEXT and all(pod_i18n.TEXT['Move Here'][loc] for loc in pod_i18n.LOCALES),
           'Move Here is translated in all 13 languages')

    def open_dest(m, start='/mnt/mmc'):
        m.calls = []
        r = s32(m.call(PSYMS['lvlupick_open_destination'], a0=m.cb, a1=m.cstr(start), count=900_000_000))
        opened = list(m.calls)
        m.settle()
        return r, opened

    def tap_row(m, r, x=150):
        return m.tap_at(x, Y0 + r * ROW_H + ROW_H // 2)

    def tap_pill(m):
        return m.tap_at(160, NAV_H + 8 + O['SG_PILL_H'] // 2)

    def back_nav(m):
        return m.tap_at(25, 25)

    # Opening destination mode: shared LVGL page, generated folders only, no Select All or marks, Move Here live.
    m = move_picker_machine()
    r, opened = open_dest(m)
    expect(r == 0 and ('window_open', 'm1plus_lvgl') in opened
           and not any(c[:2] == ('window_open', 'm1plus_lupick') for c in opened),
           f'lvlupick_open_destination opens the shared LVGL picker, not m1plus_lupick ({opened[:4]})')
    mo = picker_model(m)
    expect(mo['title'] == 'Choose Folders' and [x['title'] for x in mo['rows']] == ROOT_ORDER
           and [bool(x['flags'] & 1) for x in mo['rows']] == [True, False, True]
           and mo['pill0'] == 'Move Here' and mo['pill1'] == '' and mo['selall'] == '' and mo['mark'] == 0
           and all(x['flags'] & 256 == 0 for x in mo['rows']) and mo['notes'] == '',
           f'destination mode lists the folders sorted, with chevrons only on folders with subfolders, no marks and no scan note ({mo})')
    painted = picker_painted(m)
    expect(all(n in painted for n in ROOT_ORDER) and 'Move Here' in painted,
           f'the destination picker paints its folder rows and Move Here pill ({painted[:12]})')

    # Empty folder entered; Back returns to root without closing.
    calls = tap_row(m, 1)
    expect(picker_model(m)['title'] == 'Downloads' and picker_model(m)['count'] == 0
           and picker_model(m)['empty'] == 'No folders' and picker_model(m)['pill0'] == 'Move Here'
           and not m.dest_paths,
           f'an empty folder can be entered and stays selectable with Move Here ({picker_model(m)}, {m.dest_paths})')
    expect('navigator_back' not in [c[0] for c in calls], 'entering a folder does not close the picker')
    back_nav(m)
    expect(picker_model(m)['title'] == 'Choose Folders' and 'navigator_back' not in m.names(),
           'Back in a subfolder returns to the root without closing the picker')

    # Folder holding files but no subfolders can also be entered.
    tap_row(m, 2)
    expect(picker_model(m)['title'] == 'Hi-Res' and [x['title'] for x in picker_model(m)['rows']] == ['DSD', 'FLAC 24-96'],
           f'a folder with subfolders enters on tap ({picker_model(m)})')
    tap_row(m, 1)
    expect(picker_model(m)['title'] == 'FLAC 24-96' and picker_model(m)['count'] == 0
           and picker_model(m)['empty'] == 'No folders' and picker_model(m)['pill0'] == 'Move Here',
           f'a folder holding only files can be entered in destination mode ({picker_model(m)})')
    back_nav(m); back_nav(m)

    # The old select-circle zone also enters the folder instead of toggling a mark.
    tap_row(m, 0, x=28)
    expect(picker_model(m)['title'] == 'Albums' and [x['title'] for x in picker_model(m)['rows']] == ['Pop', 'Rock']
           and picker_model(m)['mark'] == 0,
           f'the left mark zone enters the folder rather than toggling in destination mode ({picker_model(m)})')
    back_nav(m)

    # Move Here hands the current full path to the callback and closes when accepted.
    tap_row(m, 1)  # Downloads (empty)
    m.dest_paths.clear()
    calls = tap_pill(m)
    m.settle()
    expect(m.dest_paths == ['/mnt/mmc/Downloads'] and 'navigator_back' in [c[0] for c in calls],
           f'Move Here calls the path callback with the current full path then closes ({m.dest_paths}, {m.names()[:8]})')
    m.destroy()

    # Refused callback: picker stays open and unchanged.
    m = move_picker_machine()
    m.dest_ret = 0
    open_dest(m)
    tap_row(m, 2)
    m.dest_paths.clear()
    calls = tap_pill(m)
    expect(m.dest_paths == ['/mnt/mmc/Hi-Res'] and 'navigator_back' not in [c[0] for c in calls]
           and picker_model(m)['title'] == 'Hi-Res',
           f'a refused Move Here callback leaves the destination picker open ({m.dest_paths}, {m.names()[:8]}, {picker_model(m)["title"]})')
    m.destroy()

    # start path is honoured; Back walks up towards /mnt/mmc.
    m = move_picker_machine()
    r, _ = open_dest(m, '/mnt/mmc/Albums')
    expect(r == 0 and picker_model(m)['title'] == 'Albums'
           and [x['title'] for x in picker_model(m)['rows']] == ['Pop', 'Rock'],
           f'the start path opens at that folder ({picker_model(m)})')
    back_nav(m)
    expect(picker_model(m)['title'] == 'Choose Folders' and 'navigator_back' not in m.names(),
           f'Back from the start folder goes up to /mnt/mmc ({picker_model(m)["title"]})')
    calls = back_nav(m)
    expect('navigator_back' in [c[0] for c in calls], 'Back at /mnt/mmc closes the destination picker')
    m.destroy()

    # Empty root shows No folders while Move Here stays enabled; closing without choosing is safe.
    m = move_picker_machine({'/mnt/mmc': []})
    open_dest(m)
    expect(picker_model(m)['count'] == 0 and picker_model(m)['empty'] == 'No folders'
           and picker_model(m)['pill0'] == 'Move Here',
           f'an empty root shows No folders while Move Here stays live ({picker_model(m)})')
    m.destroy()

    # Real neexport flow: Move to Folder opens the shared LVGL picker, arms the selected path, and
    # cancelling/closing disarms the armed export.
    def arm_one(m):
        NE_._cache_file(m, '9001', 'flac', b'fLaC' + b'x' * 40)
        NE_._cache_index(m, [{'id': '9001', 'title': 'Move Me', 'sub': 'Artist', 'album': 'Album', 'art': '',
                              'level': 'lossless', 'type': 'flac', 'size': 48, 'dur': 1000, 'last': 1, 'saved': 1}],
                         next_seq=2)
        arr = m.alloc(4)
        m.setword(arr, m.cstr('9001'))
        return s32(m.call(PSYMS['ne_export_arm'], a0=arr, a1=1, count=20_000_000))

    def open_move(m, start='/mnt/mmc'):
        m.calls = []
        r = s32(m.call(PSYMS['ne_export_move_open'], a0=m.cstr(start), count=900_000_000))
        opened = list(m.calls)
        m.settle()
        return r, opened

    m = move_picker_machine()
    expect(arm_one(m) == 1 and m.call(PSYMS['ne_export_count'], count=1_000_000) == 1,
           'the export arms one cached song before the shared destination picker opens')
    r, opened = open_move(m)
    expect(r == 0 and ('window_open', 'm1plus_lvgl') in opened
           and not any(c[:2] == ('window_open', 'm1plus_lupick') for c in opened),
           'ne_export_move_open opens the shared LVGL destination picker')
    tap_row(m, 2)
    m.calls = []
    calls = tap_pill(m)
    m.settle()
    expect(m.call(PSYMS['ne_export_active'], count=1_000_000) == 1
           and m.read_cstr(m.call(PSYMS['ne_export_target'], count=1_000_000)) == '/mnt/mmc/Hi-Res'
           and 'navigator_back' in [c[0] for c in calls],
           f'Move Here starts the export with the current folder path and closes ({calls[-6:]}, {m.call(PSYMS["ne_export_target"], count=1_000_000)})')
    m.call(PSYMS['ne_export_cancel'], count=2_000_000)
    m.destroy()

    # Refused ne_export_begin (card unmounted): picker stays open; closing it disarms the armed export.
    m = move_picker_machine()
    expect(arm_one(m) == 1, 'export arms before the refused-begin check')
    open_move(m)
    tap_row(m, 2)  # Hi-Res
    m.card_mounted = False
    calls = tap_pill(m)
    m.settle()
    expect('navigator_back' not in [c[0] for c in calls] and picker_model(m)['title'] == 'Hi-Res'
           and m.call(PSYMS['ne_export_active'], count=1_000_000) == 0
           and m.call(PSYMS['ne_export_count'], count=1_000_000) == 1,
           f'refused ne_export_begin leaves the destination picker open and the export armed ({m.names()[:8]}, {picker_model(m)["title"]})')
    m.card_mounted = True
    m.destroy()
    expect(m.call(PSYMS['ne_export_count'], count=1_000_000) == 0,
           'destroying the unchosen refused destination picker disarms the export')

    # Back at the root without choosing disarms; hardware close without Back disarms too.
    m = move_picker_machine()
    expect(arm_one(m) == 1, 'export arms before the Back-disarm check')
    open_move(m)
    calls = back_nav(m)
    expect('navigator_back' in [c[0] for c in calls] and m.call(PSYMS['ne_export_active'], count=1_000_000) == 0,
           f'Back at the destination picker root closes without starting the export ({m.names()[:8]})')
    m.destroy()
    expect(m.call(PSYMS['ne_export_count'], count=1_000_000) == 0,
           'destroying the unchosen destination picker after Back disarms the export')

    m = move_picker_machine()
    expect(arm_one(m) == 1, 'export arms before the hardware-close check')
    open_move(m)
    m.destroy()
    expect(m.call(PSYMS['ne_export_count'], count=1_000_000) == 0,
           'closing the destination picker directly disarms the export')


def path_tests(ctx):
    """Export destination component cleaning and audio/lrc/cover path construction (neexport.c)."""
    expect = ctx.expect
    m = Machine()

    def raw_cstr(b):
        a = m.alloc(len(b) + 1)
        m.u.mem_write(a, b + b'\0')
        return a

    def comp(s, cap=64):
        src = m.cstr(s) if isinstance(s, str) else raw_cstr(s)
        out = m.alloc(cap)
        m.u.mem_write(out, b'\xcc' * cap)
        m.call(PSYMS['ne_export_component'], a0=src, a1=out, a2=cap, count=1_000_000)
        return bytes(m.u.mem_read(out, cap)).split(b'\0', 1)[0]

    expect(comp('A/B:C*D?E"F<G>H|I') == b'A_B_C_D_E_F_G_H_I', 'illegal FAT path characters become underscores')
    expect(comp('  ..song.  ') == b'_song' and comp('.m1plus') == b'_m1plus',
           'whitespace and trailing dots are trimmed and a leading dot run becomes one underscore')
    expect(comp('') == b'Unknown' and comp('..') == b'Unknown' and comp('Unknown') == b'Unknown',
           'empty, dot-only and Unknown components resolve to Unknown')
    bad = comp(b'x\xffy\xe6\xad')
    bad.decode('utf-8')
    expect(b'_' in bad, f'invalid or truncated UTF-8 becomes underscores ({bad!r})')
    long_utf8 = comp('歌' * 100, 64)
    expect(len(long_utf8) < 64 and long_utf8.decode('utf-8') == '歌' * 21,
           f'a long UTF-8 name truncates on a character boundary below cap ({len(long_utf8)})')
    expect(comp('x' * 300, 32) == b'x' * 31 and len(comp('x' * 300, 32)) < 32,
           'an ASCII name truncates to cap - 1 bytes')

    def paths(root, artist, album, title, typ, cap=512):
        bufs = [m.alloc(cap) for _ in range(3)]
        for b in bufs:
            m.u.mem_write(b, b'\xcc' * cap)
        for i, v in enumerate((m.cstr(typ), bufs[0], bufs[1], bufs[2], cap)):
            m.setword(STACK + 16 + 4 * i, v)
        r = s32(m.call(PSYMS['ne_export_paths'], a0=m.cstr(root), a1=m.cstr(artist), a2=m.cstr(album),
                       a3=m.cstr(title), count=1_000_000))
        raw = [bytes(m.u.mem_read(b, cap)).split(b'\0', 1)[0] for b in bufs]
        return r, [x.decode('utf-8') for x in raw] if r else raw

    r, out = paths('/mnt/mmc/Music', '歌手', '专辑', '歌名', 'flac')
    expect(r == 1 and out == ['/mnt/mmc/Music/歌手/专辑/歌名.flac', '/mnt/mmc/Music/歌手/专辑/歌名.lrc',
                              '/mnt/mmc/Music/歌手/专辑/cover.jpg'],
           f'paths builds audio, lyric and cover under the destination root ({r}, {out})')
    r, out = paths('/mnt/mmc', '.m1plus', '', 'X', 'mp3')
    expect(r == 1 and out == ['/mnt/mmc/_m1plus/Unknown/X.mp3', '/mnt/mmc/_m1plus/Unknown/X.lrc',
                              '/mnt/mmc/_m1plus/Unknown/cover.jpg'],
           f'paths sanitizes artist/album components ({r}, {out})')

    expect(paths('/tmp/x', 'A', 'B', 'C', 'mp3')[0] == 0, 'a root outside /mnt/mmc is refused')
    expect(paths('/mnt/mmc/Music/..', 'A', 'B', 'C', 'mp3')[0] == 0
           and paths('/mnt/mmc/../x', 'A', 'B', 'C', 'mp3')[0] == 0, 'a root with a .. component is refused')
    expect(paths('/mnt/mmc', 'A', 'B', 'C', 'ogg')[0] == 0
           and paths('/mnt/mmc', 'A', 'B', 'C', '')[0] == 0, 'an unknown audio type is refused')
    r_bad, out_bad = paths('/mnt/mmc', 'A', 'B', 'C', 'ogg')
    expect(r_bad == 0 and all(x == b'' for x in out_bad),
           f'a refused path request clears every output buffer ({out_bad})')
    expect(paths('/mnt/mmc', 'A', 'B', 'C', 'mp3', cap=16)[0] == 0,
           'outputs that do not fit cap are refused')
    expect(paths('/mnt/mmc/' + 'a' * 510, 'A', 'B', 'C', 'mp3')[0] == 0,
           'a path of 512 bytes or more is refused')


def _nt_parse(data, typ):
    """Decode the metadata written by netag: normalized title/artist/album/album_artist/track/disc/year/lyrics,
    cover bytes, and the remaining audio payload bytes."""
    if typ == 'mp3':
        assert data.startswith(b'ID3\x04\x00\x00'), 'expected ID3v2.4'
        sz = (data[6] << 21) | (data[7] << 14) | (data[8] << 7) | data[9]
        tag = data[10:10 + sz]
        p, frames = 0, {}
        while p + 10 <= len(tag) and tag[p:p + 4] != b'\0\0\0\0':
            fid = tag[p:p + 4]
            n = (tag[p + 4] << 21) | (tag[p + 5] << 14) | (tag[p + 6] << 7) | tag[p + 7]
            payload = tag[p + 10:p + 10 + n]
            if fid in (b'TIT2', b'TPE1', b'TPE2', b'TALB', b'TRCK', b'TPOS', b'TDRC'):
                frames[fid] = payload[1:].decode('utf-8')
            elif fid == b'USLT':
                frames[fid] = payload[5:].decode('utf-8')
            elif fid == b'APIC':
                frames[fid] = payload
            p += 10 + n
        audio = data[10 + sz:]
        apic = frames.get(b'APIC')
        cover = apic[14:] if apic is not None else None
        track = int(frames[b'TRCK'].split('/', 1)[0]) if b'TRCK' in frames else 0
        disc = int(frames[b'TPOS'].split('/', 1)[0]) if b'TPOS' in frames else 0
        return {'title': frames.get(b'TIT2', ''), 'artist': frames.get(b'TPE1', ''),
                'album': frames.get(b'TALB', ''), 'album_artist': frames.get(b'TPE2', ''),
                'track': track, 'disc': disc, 'year': int(frames.get(b'TDRC', '0') or 0),
                'lyrics': frames.get(b'USLT', ''), 'cover': cover, 'audio': audio}
    if typ == 'flac':
        blocks = _flac_blocks(data)
        vc, cover = {}, None
        meta = 4
        for t, payload, _last in blocks:
            meta += 4 + len(payload)
            if t == 4:
                p = 4
                vl = int.from_bytes(payload[:4], 'little'); p += vl
                cnt = int.from_bytes(payload[p:p + 4], 'little'); p += 4
                for _ in range(cnt):
                    ll = int.from_bytes(payload[p:p + 4], 'little'); p += 4
                    item = payload[p:p + ll]; p += ll
                    k, _, v = item.partition(b'=')
                    vc[k] = v
            elif t == 6:
                p = 8
                ml = int.from_bytes(payload[4:8], 'big'); p += ml
                dl = int.from_bytes(payload[p:p + 4], 'big'); p += 4 + dl
                p += 16
                cl = int.from_bytes(payload[p:p + 4], 'big'); p += 4
                cover = payload[p:p + cl]
        def s(k): return vc.get(k, b'').decode('utf-8')
        return {'title': s(b'TITLE'), 'artist': s(b'ARTIST'), 'album': s(b'ALBUM'),
                'album_artist': s(b'ALBUMARTIST'), 'track': int(s(b'TRACKNUMBER') or 0),
                'disc': int(s(b'DISCNUMBER') or 0), 'year': int(s(b'DATE') or 0),
                'lyrics': s(b'LYRICS'), 'cover': cover, 'audio': data[meta:]}
    if typ == 'm4a':
        ilst = _mp4_ilst(data)
        items, p = {}, 0
        for t, s, e in _mp4_boxes(ilst):
            q = s
            for dt, ds, de in _mp4_boxes(ilst, q, e):
                if dt == b'data':
                    items[t] = bytes(ilst[ds + 8:de])
        def txt(k): return items.get(k, b'').decode('utf-8')
        trkn, disk = items.get(b'trkn', b'\0' * 6), items.get(b'disk', b'\0' * 6)
        return {'title': txt(b'\xa9nam'), 'artist': txt(b'\xa9ART'), 'album': txt(b'\xa9alb'),
                'album_artist': txt(b'aART'), 'track': int.from_bytes(trkn[2:4], 'big'),
                'disc': int.from_bytes(disk[2:4], 'big'), 'year': int(txt(b'\xa9day') or 0),
                'lyrics': txt(b'\xa9lyr'), 'cover': items.get(b'covr'), 'audio': _mp4_mdat(data)}
    raise AssertionError(f'unknown fixture type {typ}')


def flow_tests(ctx):
    """Background export session and file worker: detail/album/lyric/cover orchestration, MP3/FLAC/M4A
    writes, conflicts/errors, cancel/kill/auth, Clear All, playback removal and crash-safe retry."""
    expect = ctx.expect
    NE = sibling('netease')
    XE_OK, XE_EXISTS, XE_FORMAT, XE_CARD, XE_IO, XE_TRY, XE_CANCEL = range(7)
    XE_KEPT = 7
    ROW_SIZE = 172
    MP3_SRC = b'ID3\x03\x00\x00\x00\x00\x00\x00OLD' + b'\xff\xfb' + b'A' * 300
    FLAC_SRC = b'fLaC' + bytes([0x80, 0x00, 0x00, 34]) + bytes(34) + b'\xff\xf8' + b'F' * 300
    M4A_SRC, M4A_AUDIO = _mp4_fixture(True)
    COVER = jpeg_header(16) + b'COVER' * 4
    COVER2 = jpeg_header(16) + b'FETCH' * 4
    COVER3 = jpeg_header(16) + b'THIRD' * 4
    YEAR_MS = {2020: 1577836800000, 2021: 1609459200000, 2022: 1640995200000}

    def no_tmp(m):
        return not any(k.endswith('.m1tmp') for k in m.fs)

    def kp(s):
        return s.encode('utf-8').decode('latin-1')

    def lrc_of(path):
        return path.rsplit('.', 1)[0] + '.lrc'

    def cache_path(sid, typ):
        return f'{NE.NE_AUDIO_DIR}/{sid}.{typ}'

    def cover_path(m, url):
        p = NE._cache_cover_path(m, url)
        m.fs[p] = b'\xff\xd8\xff\xe0' + b'c' * 16
        return p

    def cover_with(m, url, data):
        p = NE._cache_cover_path(m, url)
        m.fs[p] = data
        return p

    def lyric_path(m, sid, text=None):
        p = m.alloc(96)
        m.call(PSYMS['ne_lyric_cache_path'], a0=m.cstr(sid), a1=p, a2=96, count=2_000_000)
        path = m.read_cstr(p)
        if text is not None:
            m.fs[path] = b'\xef\xbb\xbf' + text.encode()
        return path

    def make_route(details=None, albums=None, lyrics=None, covers=None):
        details, albums, lyrics, covers = details or {}, albums or {}, lyrics or {}, covers or {}

        def route(req):
            url = req['url']
            if url.endswith('/api/v3/song/detail'):
                form = NE.form_dict(req)
                ids = json.loads(form['c'])
                sid = str(ids[0]['id'])
                spec = details.get(sid)
                if spec is None:
                    return {'rc': 0, 'code': 500, 'body': b''}
                if callable(spec):
                    return spec(req)
                if 'rc' in spec:
                    return spec
                ar = spec.get('artists') or [spec.get('artist', '')]
                album_id = spec.get('album_id', '')
                al = {'id': int(album_id) if str(album_id).isdigit() else album_id,
                      'name': spec.get('album', ''), 'picUrl': spec.get('cover_url', '')}
                song = {'id': int(sid) if sid.isdigit() else sid, 'name': spec.get('title', ''),
                        'ar': [{'name': x} for x in ar], 'al': al, 'dt': 1000,
                        'no': spec.get('track', 0), 'disc': spec.get('disc', 0)}
                if spec.get('year'):
                    song['publishTime'] = YEAR_MS[spec['year']]
                return NE._body({'code': 200, 'songs': [song]})
            if '/api/v1/album/' in url:
                album_id = url.rsplit('/', 1)[-1]
                spec = albums.get(album_id)
                if spec is None:
                    return {'rc': 0, 'code': 500, 'body': b''}
                if callable(spec):
                    return spec(req)
                if 'rc' in spec:
                    return spec
                sid = str(spec.get('song_id', ''))
                al = {'id': int(album_id) if album_id.isdigit() else album_id,
                      'name': spec.get('album', ''), 'picUrl': spec.get('cover_url', '')}
                if spec.get('album_artist'):
                    al['artist'] = {'name': spec['album_artist']}
                if spec.get('year'):
                    al['publishTime'] = YEAR_MS[spec['year']]
                song = {'id': int(sid) if sid.isdigit() else sid, 'no': spec.get('track', 0)}
                if spec.get('disc'):
                    song['cd'] = str(spec['disc'])
                return NE._body({'code': 200, 'album': al, 'songs': [song]})
            if url.endswith('/api/song/lyric'):
                sid = NE.form_dict(req).get('id', '')
                spec = lyrics.get(sid)
                if spec is None:
                    return NE._body({'code': 200, 'lrc': {'lyric': ''}})
                if callable(spec):
                    return spec(req)
                if isinstance(spec, dict):
                    return spec if 'rc' in spec else NE._body(spec)
                return NE._body({'code': 200, 'lrc': {'lyric': spec}})
            if url.endswith('/api/song/enhance/player/url/v1'):
                form = NE.form_dict(req)
                ids = [str(x) for x in json.loads(form.get('ids', '[]'))]
                return NE._url_answer(ids)
            for cu, cv in covers.items():
                if url == cu or url.startswith(cu + '?') or url.startswith(cu + '&'):
                    if callable(cv):
                        return cv(req)
                    return {'rc': 0, 'code': 200, 'body': cv, 'ctype': 'image/jpeg'}
            if url.startswith('http'):
                return {'rc': 0, 'code': 404, 'body': b''}
            return NE._body({'code': 200})
        return route

    def make_m(specs, details=None, albums=None, lyrics=None, covers=None, cached_covers=None,
               cached_lyrics=None, logged=True):
        m = NE.page_m(make_route(details, albums, lyrics, covers), logged=logged)
        entries = []
        for i, sp in enumerate(specs):
            data, typ = sp['data'], sp.get('type', 'flac')
            NE._cache_file(m, sp['id'], typ, data)
            entries.append({'id': sp['id'], 'title': sp.get('title', f"Song {sp['id']}"),
                            'sub': sp.get('artist', 'Artist'), 'album': sp.get('album', 'Album'),
                            'art': sp.get('art', ''), 'level': 'lossless', 'type': typ,
                            'size': len(data), 'dur': 1000, 'last': 100 - i, 'saved': i + 1})
        NE._cache_index(m, entries, next_seq=200)
        for url, data in (cached_covers or {}).items():
            cover_with(m, url, data)
        for sid, text in (cached_lyrics or {}).items():
            lyric_path(m, sid, text)
        return m

    def arm(m, ids):
        arr = m.alloc(4 * len(ids)) if ids else 0
        for i, sid in enumerate(ids):
            m.setword(arr + 4 * i, m.cstr(sid))
        return s32(m.call(PSYMS['ne_export_arm'], a0=arr, a1=len(ids), count=20_000_000))

    def begin(m, target='/mnt/mmc/Music'):
        before = len(m.timers)
        r = s32(m.call(PSYMS['ne_export_begin'], a0=m.cstr(target), count=20_000_000))
        new = m.timers[before:]
        return r, (new[0][0] if new else None)

    def drain(m):
        ran = []
        while m.thread is not None:
            fn, arg = m.thread
            m.thread = None
            m.call(fn, a0=arg, count=1 << 30)
            ran.append(fn)
        return ran

    def tick(m, cb):
        m.call(cb, a0=0, count=80_000_000)
        drain(m)

    def row(m, i):
        out = m.alloc(ROW_SIZE)
        m.u.mem_write(out, bytes(ROW_SIZE))
        if m.call(PSYMS['ne_export_row'], a0=i, a1=out, count=2_000_000) != 1:
            return None
        raw = bytes(m.u.mem_read(out, ROW_SIZE))
        state, pct, err = struct.unpack_from('<iIi', raw, 160)
        return {'id': raw[:32].split(b'\0', 1)[0].decode('utf-8', 'replace'),
                'title': raw[32:160].split(b'\0', 1)[0].decode('utf-8', 'replace'),
                'state': state, 'pct': pct, 'err': err}

    def active(m):
        return s32(m.call(PSYMS['ne_export_active'], count=1_000_000))

    def run(m, cb, limit=250):
        for n in range(limit):
            if not active(m):
                return n
            tick(m, cb)
        raise AssertionError(f'export did not finish in {limit} ticks (active {active(m)}, row {row(m, 0)})')

    def run_calls(m, cb, limit=250):
        calls = []
        for _ in range(limit):
            if not active(m):
                return calls
            m.call(cb, a0=0, count=80_000_000)
            calls += list(m.calls)
            drain(m)
        raise AssertionError(f'export did not finish in {limit} ticks (active {active(m)}, row {row(m, 0)})')

    def run_log(m, cb, limit=250):
        calls = []
        for _ in range(limit):
            if not active(m):
                return calls
            m.call(cb, a0=0, count=80_000_000)
            calls += list(m.calls)
            while m.thread is not None:
                fn, arg = m.thread
                m.thread = None
                m.call(fn, a0=arg, count=1 << 30)
                calls += list(m.calls)
        raise AssertionError(f'export did not finish in {limit} ticks (active {active(m)}, row {row(m, 0)})')

    def err_key(m, err):
        return m.read_cstr(m.call(PSYMS['ne_export_err_key'], a0=err, count=500_000))

    def reqs(m, needle, **form):
        out = []
        for r in m.site.reqs:
            if needle not in r['url']:
                continue
            if form and any(NE.form_dict(r).get(k) != v for k, v in form.items()):
                continue
            out.append(r)
        return out

    def export_one(m, ids, target='/mnt/mmc/Music'):
        assert arm(m, ids) == len(ids)
        ok, cb = begin(m, target)
        assert ok == 1 and cb is not None
        run(m, cb)
        return cb

    # 1. Full MP3/FLAC/M4A flow: detail + album meta + cached/fetched lyrics and covers, then compaction.
    art11 = 'https://p1.music.126.net/export-11.jpg'
    art12 = 'https://p1.music.126.net/export-12.jpg'
    art13 = 'https://p1.music.126.net/export-13.jpg'
    m = make_m([
        {'id': '11', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Cache MP3', 'artist': 'Cache A', 'album': 'Cache Al', 'art': art11},
        {'id': '12', 'type': 'flac', 'data': FLAC_SRC, 'title': 'Cache FLAC', 'artist': 'Cache B', 'album': 'Cache Bl', 'art': art12},
        {'id': '13', 'type': 'm4a', 'data': M4A_SRC, 'title': 'Cache M4A', 'artist': 'Cache C', 'album': 'Cache Cl', 'art': art13}],
        details={
            '11': {'title': 'Detail MP3 歌', 'artist': 'Detail Artist 11', 'album': 'Detail Album 11', 'album_id': '211',
                   'cover_url': art11, 'track': 1, 'disc': 1, 'year': 2020},
            '12': {'title': 'Detail FLAC', 'artist': 'Detail Artist 12', 'album': 'Detail Album 12', 'album_id': '212',
                   'cover_url': art12, 'track': 2, 'disc': 1, 'year': 2021},
            '13': {'title': 'Detail M4A', 'artist': 'Detail Artist 13', 'album': 'Detail Album 13', 'album_id': '213',
                   'cover_url': 'https://p1.music.126.net/export-fetched-13.jpg', 'track': 3, 'disc': 2, 'year': 2022}},
        albums={
            '211': {'song_id': '11', 'album': 'Detail Album 11', 'album_artist': 'Album Artist 11', 'track': 1, 'disc': 1, 'year': 2020},
            '212': {'song_id': '12', 'album': 'Detail Album 12', 'album_artist': 'Album Artist 12', 'track': 2, 'disc': 1, 'year': 2021},
            '213': {'song_id': '13', 'album': 'Detail Album 13', 'album_artist': 'Album Artist 13', 'track': 3, 'disc': 2, 'year': 2022}},
        lyrics={'11': '[00:01.00]Gyric 11', '13': '[00:03.00]Lyric 13'},
        covers={'https://p1.music.126.net/export-fetched-13.jpg': COVER2},
        cached_covers={art11: COVER, art12: COVER3},
        cached_lyrics={'12': '[00:02.00]Cached 12'})
    before_files = set(m.fs)
    expect(arm(m, ['11', '12', '13']) == 3
           and m.call(PSYMS['ne_export_count'], count=1_000_000) == 3
           and row(m, 0)['state'] == 0 and row(m, 2)['title'] == 'Cache M4A',
           'arm snapshots the cached rows with their cached titles, all waiting')
    ok, cb = begin(m)
    begin_calls = list(m.calls)
    act = active(m)
    expect(ok == 1 and act == 1 and cb is not None
           and any(c[0] == 'timer_add' and c[1] == cb for c in begin_calls),
           'begin accepts the armed session and starts its own timer')
    run(m, cb)
    expect(active(m) == 0 and m.call(PSYMS['ne_export_count'], count=1_000_000) == 3
           and [row(m, i)['state'] for i in range(3)] == [2, 2, 2]
           and all(row(m, i)['pct'] == 100 and row(m, i)['err'] == 0 for i in range(3))
           and row(m, 0)['title'] == 'Detail MP3 歌'
           and s32(m.call(PSYMS['ne_export_fail_count'], count=1_000_000)) == 0
           and s32(m.call(PSYMS['ne_export_warn_count'], count=1_000_000)) == 0,
           'all three songs finish Done with detail titles and no failures or warnings')
    root = '/mnt/mmc/Music'
    p11 = kp(f'{root}/Detail Artist 11/Detail Album 11/Detail MP3 歌.mp3')
    p12 = kp(f'{root}/Detail Artist 12/Detail Album 12/Detail FLAC.flac')
    p13 = kp(f'{root}/Detail Artist 13/Detail Album 13/Detail M4A.m4a')
    l11, l12, l13 = (lrc_of(p) for p in (p11, p12, p13))
    c11, c12, c13 = (p.rsplit('/', 1)[0] + '/cover.jpg' for p in (p11, p12, p13))
    want_paths = (p11, p12, p13, l11, l12, l13, c11, c12, c13)
    expect(all(p in m.fs for p in want_paths) and no_tmp(m),
           'audio, .lrc and cover.jpg are written for each song with no .m1tmp left')
    expect(m.fs.get(l11) == b'\xef\xbb\xbf[00:01.00]Gyric 11'
           and m.fs.get(l12) == b'\xef\xbb\xbf[00:02.00]Cached 12'
           and m.fs.get(l13) == b'\xef\xbb\xbf[00:03.00]Lyric 13'
           and m.fs.get(c11) == COVER and m.fs.get(c12) == COVER3 and m.fs.get(c13) == COVER2,
           'the .lrc files keep their UTF-8 BOM and covers use cached or fetched bytes')
    parsed = {t: _nt_parse(m.fs[p], t) for t, p in (('mp3', p11), ('flac', p12), ('m4a', p13)) if p in m.fs}
    want = {
        'mp3': ('Detail MP3 歌', 'Detail Artist 11', 'Detail Album 11', 'Album Artist 11', 1, 1, 2020, '[00:01.00]Gyric 11', COVER, b'\xff\xfb' + b'A' * 300),
        'flac': ('Detail FLAC', 'Detail Artist 12', 'Detail Album 12', 'Album Artist 12', 2, 1, 2021, '[00:02.00]Cached 12', COVER3, b'\xff\xf8' + b'F' * 300),
        'm4a': ('Detail M4A', 'Detail Artist 13', 'Detail Album 13', 'Album Artist 13', 3, 2, 2022, '[00:03.00]Lyric 13', COVER2, M4A_AUDIO)}
    for t, (ti, ar, al, aa, tr, di, yr, ly, cov, aud) in want.items():
        q = parsed.get(t)
        if q is None:
            expect(False, f'{t} output missing')
            continue
        expect((q['title'], q['artist'], q['album'], q['album_artist'], q['track'], q['disc'], q['year'], q['lyrics']) ==
               (ti, ar, al, aa, tr, di, yr, ly) and q['cover'] == cov and q['audio'] == aud,
               f'{t} tags, lyrics, cover and untouched audio payload are correct ({q.get("title")!r}, cover={q["cover"] == cov}, audio={q["audio"] == aud})')
    expect(all(cache_path(sid, typ) not in m.fs for sid, typ in (('11', 'mp3'), ('12', 'flac'), ('13', 'm4a')))
           and f'{NE.NE_AUDIO_DIR}/11.mp3' not in m.fs and m.call(PSYMS['ne_cache_total'], count=2_000_000) == 0
           and not any(k.startswith(NE.NE_AUDIO_DIR + '/') for k in m.fs if k != NE.NE_AUDIO_INDEX),
           'successful exports remove the cached audio files and drop the total to zero')
    idx = m.fs.get(NE.NE_AUDIO_INDEX, b'')
    expect(all(sid not in idx for sid in (b'11', b'12', b'13')),
           'the cache index has no entries for the moved songs')
    expect(len(reqs(m, '/api/v3/song/detail')) == 3
           and len([r for r in reqs(m, '/api/v1/album/') if r['url'].endswith('/211')]) == 1
           and len([r for r in reqs(m, '/api/v1/album/') if r['url'].endswith('/212')]) == 1
           and len([r for r in reqs(m, '/api/v1/album/') if r['url'].endswith('/213')]) == 1
           and len(reqs(m, '/api/song/lyric', id='11')) == 1
           and len(reqs(m, '/api/song/lyric', id='12')) == 0
           and len(reqs(m, '/api/song/lyric', id='13')) == 1
           and len([r for r in m.site.reqs if 'export-fetched-13.jpg' in r['url']]) == 1
           and any(r['url'] == 'https://p1.music.126.net/export-fetched-13.jpg?param=500y500' for r in m.site.reqs),
           'detail/album/lyric/cover requests happen exactly as needed (cached lyrics skip the lyric API)')
    expect(before_files and not any(k.startswith(root) for k in before_files),
           'fixture sanity: destination files did not exist before export')
    m.call(PSYMS['ne_export_close'], count=1_000_000)
    expect(m.call(PSYMS['ne_export_count'], count=1_000_000) == 0,
           'ne_export_close releases the finished rows')

    # 2. Detail 500 falls back to the cached fields and still moves the song.
    art21 = 'https://p1.music.126.net/export-21.jpg'
    m = make_m([{'id': '21', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Cache Fallback', 'artist': 'Cache Artist 21',
                 'album': 'Cache Album 21', 'art': art21}],
               details={'21': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art21: COVER}, cached_lyrics={'21': '[00:01.00]Cached 21'})
    arm(m, ['21']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'fallback session starts'); run(m, cb)
    p21 = f'{root}/Cache Artist 21/Cache Album 21/Cache Fallback.mp3'
    expect(f'{NE.NE_AUDIO_DIR}/21.mp3' not in m.fs and p21 in m.fs
           and row(m, 0)['state'] == 2 and s32(m.call(PSYMS['ne_export_warn_count'], count=1_000_000)) == 0
           and len(reqs(m, '/api/v3/song/detail')) == 1 and len(reqs(m, '/api/v1/album/')) == 0
           and len(reqs(m, '/api/song/lyric')) == 0,
           'song detail HTTP 500 keeps the cached title/artist/album and completes without warning')
    q = _nt_parse(m.fs[p21], 'mp3')
    expect(q['title'] == 'Cache Fallback' and q['artist'] == 'Cache Artist 21' and q['album'] == 'Cache Album 21'
           and q['lyrics'] == '[00:01.00]Cached 21' and q['cover'] == COVER,
           f'fallback tags carry the cached metadata, cached lyric and cover ({q})')

    # 3. Missing cover and empty lyrics: still Done, omit sidecars, warn 1.
    missing22 = 'https://p1.music.126.net/missing-22.jpg'
    m = make_m([{'id': '22', 'type': 'flac', 'data': FLAC_SRC, 'title': 'Warn Song', 'artist': 'Warn Artist',
                 'album': 'Warn Album', 'art': missing22}],
               details={'22': {'title': 'Warn Detail', 'artist': 'Warn Artist', 'album': 'Warn Album', 'album_id': '222',
                               'track': 1, 'year': 2020}},
               albums={'222': {'song_id': '22', 'album': 'Warn Album', 'album_artist': 'Warn Album Artist', 'track': 1, 'year': 2020}},
               lyrics={'22': ''})
    arm(m, ['22']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'warning session starts'); run(m, cb)
    p22 = f'{root}/Warn Artist/Warn Album/Warn Detail.flac'
    expect(f'{NE.NE_AUDIO_DIR}/22.flac' not in m.fs and p22 in m.fs
           and lrc_of(p22) not in m.fs and (p22.rsplit('/', 1)[0] + '/cover.jpg') not in m.fs
           and row(m, 0)['state'] == 2 and s32(m.call(PSYMS['ne_export_fail_count'], count=1_000_000)) == 0
           and s32(m.call(PSYMS['ne_export_warn_count'], count=1_000_000)) == 1
           and len(reqs(m, '/api/song/lyric', id='22')) == 1
           and [r['url'] for r in m.site.reqs if 'missing-22.jpg' in r['url']] == [missing22 + '?param=500y500']
           and no_tmp(m),
           'failed cover fetch and no lyrics still complete, omit .lrc/cover.jpg and count one warning')
    q = _nt_parse(m.fs[p22], 'flac')
    expect(q['title'] == 'Warn Detail' and q['lyrics'] == '' and not q['cover'],
           'the warned song omits USLT/lyrics and the picture block')

    # 4. Existing destination audio / .lrc: that song fails File exists untouched, the next completes.
    art31 = 'https://p1.music.126.net/export-31.jpg'
    art32 = 'https://p1.music.126.net/export-32.jpg'
    art33 = 'https://p1.music.126.net/export-33.jpg'
    m = make_m([
        {'id': '31', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Conflict Audio', 'artist': 'Conflict Artist',
         'album': 'Conflict Album', 'art': art31},
        {'id': '32', 'type': 'flac', 'data': FLAC_SRC, 'title': 'Conflict LRC', 'artist': 'Conflict Artist',
         'album': 'Conflict Album 2', 'art': art32},
        {'id': '33', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Free Song', 'artist': 'Conflict Artist',
         'album': 'Conflict Album 3', 'art': art33}],
        details={k: {'rc': 0, 'code': 500, 'body': b''} for k in ('31', '32', '33')},
        cached_covers={art31: COVER, art32: COVER2, art33: COVER3},
        cached_lyrics={'31': '[00:01.00]L31', '32': '[00:02.00]L32', '33': '[00:03.00]L33'})
    p31 = f'{root}/Conflict Artist/Conflict Album/Conflict Audio.mp3'
    p32 = f'{root}/Conflict Artist/Conflict Album 2/Conflict LRC.flac'
    p33 = f'{root}/Conflict Artist/Conflict Album 3/Free Song.mp3'
    l32 = lrc_of(p32)
    m.fs[p31] = b'OLD AUDIO BYTES'
    m.fs[l32] = b'OLD LRC BYTES'
    old_index = m.fs.get(NE.NE_AUDIO_INDEX)
    src31, src32 = m.fs.get(cache_path('31', 'mp3')), m.fs.get(cache_path('32', 'flac'))
    arm(m, ['31', '32', '33']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'conflict session starts'); run(m, cb)
    r31, r32, r33 = row(m, 0), row(m, 1), row(m, 2)
    expect(r31['state'] == 3 and r31['err'] == XE_EXISTS and err_key(m, r31['err']) == 'File exists'
           and r32['state'] == 3 and r32['err'] == XE_EXISTS and r33['state'] == 2
           and s32(m.call(PSYMS['ne_export_fail_count'], count=1_000_000)) == 2,
           f'existing audio and existing .lrc both fail File exists while the third song completes ({r31}, {r32}, {r33})')
    expect(m.fs.get(p31) == b'OLD AUDIO BYTES' and m.fs.get(l32) == b'OLD LRC BYTES'
           and lrc_of(p31) not in m.fs and p32 not in m.fs
           and (p31.rsplit('/', 1)[0] + '/cover.jpg') not in m.fs
           and (p32.rsplit('/', 1)[0] + '/cover.jpg') not in m.fs and p33 in m.fs and no_tmp(m),
           'the conflicting songs do not touch the old files, sidecars or cover and the third song writes normally')
    expect(old_index is not None and b'31\t' in m.fs.get(NE.NE_AUDIO_INDEX, b'')
           and b'32\t' in m.fs.get(NE.NE_AUDIO_INDEX, b'') and b'33\t' not in m.fs.get(NE.NE_AUDIO_INDEX, b''),
           'the cache index keeps the failed entries and drops the moved one')
    expect(m.fs.get(cache_path('31', 'mp3')) == src31 and m.fs.get(cache_path('32', 'flac')) == src32
           and cache_path('33', 'mp3') not in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('31'), a1=0, count=2_000_000) == 1
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('32'), a1=0, count=2_000_000) == 1
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('33'), a1=0, count=2_000_000) == 0,
           'failed songs keep their cache files and index entries; the completed song is removed')

    # 5. Source removed after arm: Try Again, other cache entries untouched.
    art41 = 'https://p1.music.126.net/export-41.jpg'
    art42 = 'https://p1.music.126.net/export-42.jpg'
    m = make_m([
        {'id': '41', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Missing Source', 'artist': 'Missing Artist', 'album': 'Missing Album', 'art': art41},
        {'id': '42', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Still Cached', 'artist': 'Missing Artist', 'album': 'Missing Album 2', 'art': art42}],
        details={k: {'rc': 0, 'code': 500, 'body': b''} for k in ('41', '42')},
        cached_covers={art41: COVER, art42: COVER2},
        cached_lyrics={'41': '[00:01.00]M41', '42': '[00:02.00]M42'})
    arm(m, ['41', '42'])
    expect(s32(m.call(PSYMS['ne_cache_remove'], a0=m.cstr('41'), count=3_000_000)) == 1,
           'removing a snapped source after arm works')
    ok, cb = begin(m)
    for _ in range(120):
        if not active(m) or row(m, 0)['state'] == 3:
            break
        tick(m, cb)
    r41 = row(m, 0)
    expect(r41['state'] == 3 and r41['err'] == XE_TRY and err_key(m, r41['err']) == 'Try Again'
           and cache_path('42', 'mp3') in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('42'), a1=0, count=2_000_000) == 1,
           'a source removed after arm fails Try Again and does not delete other cached songs')
    run(m, cb)
    expect(row(m, 1)['state'] == 2 and cache_path('42', 'mp3') not in m.fs
           and not any(k.startswith('/mnt/mmc/Music/Missing Artist/Missing Album/') for k in m.fs)
           and f'{root}/Missing Artist/Missing Album 2/Still Cached.mp3' in m.fs and no_tmp(m),
           'the remaining song still completes and the missing one writes nothing')

    # 6. Rename failure before the audio commit rolls back created sidecars and temps; retry succeeds.
    art51 = 'https://p1.music.126.net/export-51.jpg'
    m = make_m([{'id': '51', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Rename Fail', 'artist': 'Rename Artist',
                 'album': 'Rename Album', 'art': art51}],
               details={'51': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art51: COVER}, cached_lyrics={'51': '[00:01.00]Rename'})
    p51 = f'{root}/Rename Artist/Rename Album/Rename Fail.mp3'
    l51 = lrc_of(p51)
    c51 = p51.rsplit('/', 1)[0] + '/cover.jpg'
    m.fail.add(('rename', p51))
    arm(m, ['51']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'rename-retry session starts'); run(m, cb)
    expect(row(m, 0)['state'] == 3 and row(m, 0)['err'] == XE_IO
           and cache_path('51', 'mp3') in m.fs and p51 not in m.fs and l51 not in m.fs and c51 not in m.fs
           and no_tmp(m),
           'audio rename failure removes temps and rolls back the .lrc/cover it created, keeping the cache')
    m.call(PSYMS['ne_export_close'], count=1_000_000)
    m.fail.discard(('rename', p51))
    arm2 = arm(m, ['51']); ok, cb = begin(m)
    expect(arm2 == 1 and ok == 1 and cb is not None, 'rename retry session starts')
    if cb is not None:
        run(m, cb)
    expect(row(m, 0)['state'] == 2 and p51 in m.fs and l51 in m.fs and c51 in m.fs
           and cache_path('51', 'mp3') not in m.fs and no_tmp(m),
           'retrying after a rolled-back rename failure succeeds and writes the full song')

    # 7. Cancel mid-worker: completed first song stays moved, current second stays cached with no temps.
    art61 = 'https://p1.music.126.net/export-61.jpg'
    art62 = 'https://p1.music.126.net/export-62.jpg'
    m = make_m([
        {'id': '61', 'type': 'flac', 'data': FLAC_SRC, 'title': 'First Moved', 'artist': 'Cancel Artist', 'album': 'Album 61', 'art': art61},
        {'id': '62', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Second Kept', 'artist': 'Cancel Artist', 'album': 'Album 62', 'art': art62}],
        details={k: {'rc': 0, 'code': 500, 'body': b''} for k in ('61', '62')},
        cached_covers={art61: COVER, art62: COVER2},
        cached_lyrics={'61': '[00:01.00]C61', '62': '[00:02.00]C62'})
    p61 = f'{root}/Cancel Artist/Album 61/First Moved.flac'
    p62 = f'{root}/Cancel Artist/Album 62/Second Kept.mp3'
    l62 = lrc_of(p62)
    c62 = p62.rsplit('/', 1)[0] + '/cover.jpg'
    # Cancel from inside the first audio chunk write of the second song, so nt_write_step's step callback aborts.
    orig_hook = m._hook
    cancel_state = {'hit': False, 'writes': 0}
    audio62_tmp = p62 + '.m1tmp'

    def cancel_write_hook(u, address, size, _):
        if m.handlers.get(address) == 'write' and not cancel_state['hit']:
            fdinfo = m.fds.get(u.reg_read(UC_MIPS_REG_A0))
            if fdinfo and fdinfo[0] == audio62_tmp:
                cancel_state['writes'] += 1
                cancel_state['hit'] = True
                m.nested(PSYMS['ne_export_cancel'])
        return orig_hook(u, address, size, _)

    m._hook = cancel_write_hook
    arm(m, ['61', '62']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'cancel session starts'); run(m, cb)
    m._hook = orig_hook
    expect(cancel_state['hit'] and cancel_state['writes'] == 1
           and row(m, 0)['state'] == 2 and p61 in m.fs and cache_path('61', 'flac') not in m.fs
           and row(m, 1)['state'] == 0 and p62 not in m.fs and l62 not in m.fs and c62 not in m.fs
           and cache_path('62', 'mp3') in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('62'), a1=0, count=2_000_000) == 1
           and active(m) == 0 and no_tmp(m),
           f'cancel during the second audio copy keeps first removed and second cached, with no temps or sidecars ({row(m, 1)}, {cancel_state})')

    # 8. Export runs on its own timer; a page tick does not advance the session.
    art71 = 'https://p1.music.126.net/export-71.jpg'
    m = make_m([{'id': '71', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Timer Song', 'artist': 'Timer Artist',
                 'album': 'Timer Album', 'art': art71}],
               details={'71': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art71: COVER}, cached_lyrics={'71': '[00:01.00]Timer'})
    arm(m, ['71']); ok, cb = begin(m)
    expect(ok == 1 and cb is not None, 'export begins its own timer')
    p71 = f'{root}/Timer Artist/Timer Album/Timer Song.mp3'
    expect(active(m) == 1 and p71 not in m.fs and cache_path('71', 'mp3') in m.fs and row(m, 0)['state'] == 0,
           'the armed export waits for its own timer without moving anything')
    run(m, cb)
    expect(active(m) == 0 and p71 in m.fs and cache_path('71', 'mp3') not in m.fs and row(m, 0)['state'] == 2,
           'the export timer drives the session to completion')

    # 9. Kill switch and auth generation change both cancel and keep unfinished cache.
    for label, trigger in (
            ('kill switch', lambda mm: mm.present.add('/mnt/mmc/m1plus-off')),
            ('auth generation', lambda mm: (s32(mm.call(PSYMS['ne_api_logout'], a0=77, count=2_000_000)), drain(mm)))):
        m = make_m([
            {'id': '72', 'type': 'mp3', 'data': MP3_SRC, 'title': f'{label} One', 'artist': 'Halt Artist', 'album': 'Halt 1', 'art': art71},
            {'id': '73', 'type': 'mp3', 'data': MP3_SRC, 'title': f'{label} Two', 'artist': 'Halt Artist', 'album': 'Halt 2', 'art': art71}],
            details={k: {'rc': 0, 'code': 500, 'body': b''} for k in ('72', '73')},
            cached_covers={art71: COVER}, cached_lyrics={'72': '[00:01.00]H72', '73': '[00:02.00]H73'})
        arm(m, ['72', '73']); ok, cb = begin(m)
        m.call(cb, a0=0, count=80_000_000)
        drain(m)
        trigger(m)
        for _ in range(120):
            if not active(m):
                break
            tick(m, cb)
        expect(ok == 1 and active(m) == 0
               and cache_path('72', 'mp3') in m.fs and cache_path('73', 'mp3') in m.fs
               and not any(k.startswith('/mnt/mmc/Music/Halt Artist') for k in m.fs) and no_tmp(m)
               and all(row(m, i)['state'] != 2 for i in range(2)),
               f'{label} cancels the export and keeps both unfinished cached songs')
        m.present.discard('/mnt/mmc/m1plus-off')

    # 10. Clear All path: cancel exports first, then clear the remaining cache cleanly.
    m = make_m([
        {'id': '74', 'type': 'flac', 'data': FLAC_SRC, 'title': 'Clear One', 'artist': 'Clear Artist', 'album': 'Clear 1', 'art': art71},
        {'id': '75', 'type': 'flac', 'data': FLAC_SRC, 'title': 'Clear Two', 'artist': 'Clear Artist', 'album': 'Clear 2', 'art': art71}],
        details={k: {'rc': 0, 'code': 500, 'body': b''} for k in ('74', '75')},
        cached_covers={art71: COVER}, cached_lyrics={'74': '[00:01.00]C74', '75': '[00:02.00]C75'})
    arm(m, ['74', '75']); ok, cb = begin(m)
    for _ in range(120):
        if row(m, 0)['state'] == 2:
            break
        tick(m, cb)
    expect(row(m, 0)['state'] == 2 and active(m) == 1,
           'Clear All scenario starts with the first song moved and the second still running')
    m.call(PSYMS['ne_export_cancel'], count=2_000_000)
    for _ in range(120):
        if not active(m):
            break
        if m.thread is not None or active(m):
            tick(m, cb)
    expect(active(m) == 0 and no_tmp(m) and cache_path('75', 'flac') in m.fs,
           'cancelling before Clear All finishes cleanup and keeps the unfinished song for clearing')
    cleared = s32(m.call(PSYMS['ne_cache_clear'], count=20_000_000))
    expect(cleared == 1 and cache_path('75', 'flac') not in m.fs
           and m.call(PSYMS['ne_cache_total'], count=2_000_000) == 0 and no_tmp(m),
           f'after cancel the Clear All path removes the remaining cached song cleanly ({cleared})')

    # 11. Unsupported format keeps the cache; ENOSPC maps to Card is full.
    m = make_m([{'id': '76', 'type': 'ogg', 'data': b'oggbytes', 'title': 'Bad Type', 'artist': 'Bad Artist',
                 'album': 'Bad Album', 'art': ''}])
    arm(m, ['76']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'unsupported format session starts'); run(m, cb)
    expect(row(m, 0)['state'] == 3 and row(m, 0)['err'] == XE_FORMAT
           and err_key(m, row(m, 0)['err']) == 'Unsupported format'
           and cache_path('76', 'ogg') in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('76'), a1=0, count=2_000_000) == 1
           and not any(k.startswith('/mnt/mmc/Music/Bad Artist') for k in m.fs) and no_tmp(m),
           'an unknown audio type fails Unsupported format and keeps its cache')
    m = make_m([{'id': '77', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Full Card', 'artist': 'Full Artist',
                 'album': 'Full Album', 'art': art71}],
               details={'77': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art71: COVER}, cached_lyrics={'77': '[00:01.00]Full'})
    p77 = f'{root}/Full Artist/Full Album/Full Card.mp3'
    m.fail.add(('write', p77 + '.m1tmp'))
    m.fail_errno[('write', p77 + '.m1tmp')] = 28
    arm(m, ['77']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'ENOSPC session starts')
    run(m, cb)
    expect(row(m, 0)['state'] == 3 and row(m, 0)['err'] == XE_CARD
           and err_key(m, row(m, 0)['err']) == 'Card is full'
           and cache_path('77', 'mp3') in m.fs and p77 not in m.fs and no_tmp(m),
           'ENOSPC during the audio write maps to Card is full and keeps the cache')

    # 12. Playing and queued cached songs may move; removal follows ne_play_cache_dropped (needs a fresh URL).
    m = make_m([{'id': '81', 'type': 'flac', 'data': FLAC_SRC, 'title': 'Playing Cache', 'artist': 'Play Artist',
                 'album': 'Play Album', 'art': art71},
                {'id': '82', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Queued Cache', 'artist': 'Play Artist',
                 'album': 'Play Album', 'art': art71}],
               details={k: {'rc': 0, 'code': 500, 'body': b''} for k in ('81', '82')},
               cached_covers={art71: COVER}, cached_lyrics={'81': '[00:01.00]Play', '82': '[00:02.00]Queue'})
    rows = NE._rows_buf(m, NE._specs([81, 82], title='Playing Cache', sub='Play Artist', album='Play Album', art=art71))
    r = s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=2, a2=0, a3=0, count=20_000_000))
    for _ in range(30):
        if m.played is not None:
            break
        if m.call(PSYMS['ne_api_step'], count=200_000_000) == 0:
            m.call(PSYMS['ne_play_step'], a0=1000, count=80_000_000)
    expect(r == 0 and m.played is not None and m.played[1] == 0 and len(m.played[0]) == 2,
           'the cached songs start playing from their local cache paths')
    recs = m.played[0]
    m.play(recs, 0); m.play_status = 2
    expect(m.read_cstr(m.word(recs[0] + NE.O['REC_PATH'])) == cache_path('81', 'flac')
           and m.read_cstr(m.word(recs[1] + NE.O['REC_PATH'])) == cache_path('82', 'mp3'),
           'the playing and queued records point at the cached files before export')
    arm(m, ['81', '82']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'playing export starts'); run(m, cb)
    p81 = f'{root}/Play Artist/Play Album/Playing Cache.flac'
    p82 = f'{root}/Play Artist/Play Album/Queued Cache.mp3'
    expect(row(m, 0)['state'] == 2 and row(m, 1)['state'] == 2 and p81 in m.fs and p82 in m.fs
           and cache_path('81', 'flac') not in m.fs and cache_path('82', 'mp3') not in m.fs,
           'playing and queued cached songs are moved to the destination and removed from the cache')
    m.site.reqs.clear()
    for _ in range(5):
        m.call(PSYMS['ne_play_step'], a0=10000, count=80_000_000)
        drain(m)
    urls = [q for q in m.site.reqs if q['url'].endswith('/api/song/enhance/player/url/v1')]
    expect(urls and any('82' in NE.form_dict(q).get('ids', '') for q in urls),
           f'removing the moved queued cache clears its slot local/cache state and requests a fresh URL ({len(urls)})')

    # 13. Disarm/refusal basics and error-key edges.
    m = make_m([{'id': '91', 'type': 'flac', 'data': FLAC_SRC, 'title': 'Disarm', 'artist': 'A', 'album': 'B', 'art': ''}])
    expect(arm(m, ['91']) == 1, 'arm accepts one cached song')
    m.call(PSYMS['ne_export_disarm'], count=1_000_000)
    ok, cb = begin(m)
    expect(ok == 0 and cb is None and active(m) == 0, 'begin after disarm is refused without starting a timer')
    expect(arm(m, ['91']) == 1, 'a second arm accepts one cached song')
    m.call(PSYMS['ne_export_cancel'], count=1_000_000)
    expect(begin(m)[0] == 0, 'cancel before begin cancels the armed session')
    expect(arm(m, ['91']) == 1 and begin(m, '/tmp/out')[0] == 0,
           'begin refuses a target outside /mnt/mmc')
    m.timer_fail = True
    expect(begin(m)[0] == 0 and active(m) == 0, 'begin fails when its timer cannot be created')
    m.timer_fail = False
    expect(begin(m)[0] == 1 and begin(m)[0] == 0,
           'a second session cannot start while one is active')
    expect(m.call(PSYMS['ne_export_err_key'], a0=XE_OK, count=500_000) == 0
           and m.call(PSYMS['ne_export_err_key'], a0=XE_CANCEL, count=500_000) == 0,
           'ok and cancel have no error key')
    m.call(PSYMS['ne_export_cancel'], count=1_000_000)
    expect(active(m) == 0, 'cancel on an active session with no worker ends it at once')

    # 14. Final commits reserve destinations with O_EXCL: files created during export are never overwritten or rolled back.
    art91 = 'https://p1.music.126.net/export-91.jpg'
    m = make_m([{'id': '91', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Race Audio', 'artist': 'Race Artist',
                 'album': 'Race Album', 'art': art91}],
               details={'91': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art91: COVER}, cached_lyrics={'91': '[00:01.00]Race91'})
    p91 = f'{root}/Race Artist/Race Album/Race Audio.mp3'
    l91 = lrc_of(p91)
    c91 = p91.rsplit('/', 1)[0] + '/cover.jpg'
    seen = []

    def race_audio(p):
        if p == p91 + '.m1tmp' and not seen:
            m.fs[p91] = b'EXTERNAL AUDIO'
            seen.append(p)

    m.on_fsync = race_audio
    arm(m, ['91']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'audio-race session starts'); run(m, cb)
    m.on_fsync = None
    r91 = row(m, 0)
    expect(seen and r91['state'] == 3 and r91['err'] == XE_EXISTS and err_key(m, r91['err']) == 'File exists'
           and m.fs.get(p91) == b'EXTERNAL AUDIO' and l91 not in m.fs and c91 not in m.fs
           and cache_path('91', 'mp3') in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('91'), a1=0, count=2_000_000) == 1 and no_tmp(m),
           f'an audio file created during export fails File exists, is not overwritten and rolls back created sidecars ({r91})')

    art92 = 'https://p1.music.126.net/export-92.jpg'
    m = make_m([{'id': '92', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Race LRC', 'artist': 'Race Artist',
                 'album': 'Race Album 2', 'art': art92}],
               details={'92': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art92: COVER}, cached_lyrics={'92': '[00:01.00]Race92'})
    p92 = f'{root}/Race Artist/Race Album 2/Race LRC.mp3'
    l92 = lrc_of(p92)
    c92 = p92.rsplit('/', 1)[0] + '/cover.jpg'
    seen = []

    def race_lrc(p):
        if p == p92 + '.m1tmp' and not seen:
            m.fs[l92] = b'EXTERNAL LRC'
            seen.append(p)

    m.on_fsync = race_lrc
    arm(m, ['92']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'lrc-race session starts'); run(m, cb)
    m.on_fsync = None
    r92 = row(m, 0)
    expect(seen and r92['state'] == 3 and r92['err'] == XE_EXISTS and err_key(m, r92['err']) == 'File exists'
           and m.fs.get(l92) == b'EXTERNAL LRC' and p92 not in m.fs and c92 not in m.fs
           and cache_path('92', 'mp3') in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('92'), a1=0, count=2_000_000) == 1 and no_tmp(m),
           f'a .lrc file created during export fails File exists and is not overwritten ({r92})')

    art93 = 'https://p1.music.126.net/export-93.jpg'
    m = make_m([{'id': '93', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Race Cover', 'artist': 'Race Artist',
                 'album': 'Race Album 3', 'art': art93}],
               details={'93': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art93: COVER}, cached_lyrics={'93': '[00:01.00]Race93'})
    p93 = f'{root}/Race Artist/Race Album 3/Race Cover.mp3'
    l93 = lrc_of(p93)
    c93 = p93.rsplit('/', 1)[0] + '/cover.jpg'
    seen = []

    def race_cover(p):
        if p == p93 + '.m1tmp' and not seen:
            m.fs[c93] = b'EXTERNAL COVER'
            seen.append(p)

    m.on_fsync = race_cover
    arm(m, ['93']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'cover-race session starts'); run(m, cb)
    m.on_fsync = None
    r93 = row(m, 0)
    expect(seen and r93['state'] == 2 and r93['err'] == 0
           and m.fs.get(c93) == b'EXTERNAL COVER' and p93 in m.fs and l93 in m.fs
           and cache_path('93', 'mp3') not in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('93'), a1=0, count=2_000_000) == 0 and no_tmp(m),
           f'a cover.jpg created during export is kept, the cover temp is dropped and the song completes ({r93})')

    art94 = 'https://p1.music.126.net/export-94.jpg'
    m = make_m([{'id': '94', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Old Cover', 'artist': 'Race Artist',
                 'album': 'Race Album 4', 'art': art94}],
               details={'94': {'rc': 0, 'code': 500, 'body': b''}}, cached_covers={art94: COVER})
    p94 = f'{root}/Race Artist/Race Album 4/Old Cover.mp3'
    c94 = p94.rsplit('/', 1)[0] + '/cover.jpg'
    m.fs[c94] = b'OLD COVER'
    arm(m, ['94']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'old-cover session starts'); run(m, cb)
    expect(row(m, 0)['state'] == 2 and m.fs.get(c94) == b'OLD COVER' and p94 in m.fs
           and cache_path('94', 'mp3') not in m.fs and no_tmp(m),
           'an existing cover.jpg is still left untouched while the song completes')

    # 15. Arm refuses cleanly when its pointer array or cache protection allocation fails; normal arm protects.
    m = make_m([{'id': '95', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Arm Fail', 'artist': 'Arm Artist',
                 'album': 'Arm Album'}])
    m.calloc_fail_size = 4
    r_ptr = arm(m, ['95'])
    m.calloc_fail_size = 0
    ok95, cb95 = begin(m)
    expect(r_ptr == 0 and m.call(PSYMS['ne_export_count'], count=1_000_000) == 0
           and ok95 == 0 and cb95 is None and active(m) == 0,
           'arm returns 0 with no rows, timer or armed state when its pointer array allocation fails')
    m.calloc_fail_size = 32
    r_prot = arm(m, ['95'])
    m.calloc_fail_size = 0
    ok95, cb95 = begin(m)
    expect(r_prot == 0 and m.call(PSYMS['ne_export_count'], count=1_000_000) == 0
           and ok95 == 0 and cb95 is None and active(m) == 0,
           'arm returns 0 with no rows, timer or armed state when export protection allocation fails')
    full = 8 << 30
    size95 = len(MP3_SRC)
    m.call(PSYMS['ne_cache_set_reserved'], a0=(full - size95) & 0xffffffff, a1=(full - size95) >> 32,
           count=1_000_000)
    cap_addr = m.alloc(8)
    m.u.mem_write(cap_addr, bytes(8))
    rc = s32(m.call(PSYMS['ne_cache_download_cap'], a0=size95, a1=0, a2=cap_addr, count=5_000_000))
    expect(rc == 1 and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('95'), a1=0, count=2_000_000) == 0,
           f'a failed arm leaves no export protection (the rejected song can be evicted) ({rc})')
    m2 = make_m([{'id': '96', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Arm Works', 'artist': 'Arm Artist',
                  'album': 'Arm Album'}])
    r96 = arm(m2, ['96'])
    size96 = len(MP3_SRC)
    m2.call(PSYMS['ne_cache_set_reserved'], a0=(full - size96) & 0xffffffff, a1=(full - size96) >> 32,
            count=1_000_000)
    cap_addr2 = m2.alloc(8)
    m2.u.mem_write(cap_addr2, bytes(8))
    rc2 = s32(m2.call(PSYMS['ne_cache_download_cap'], a0=size96, a1=0, a2=cap_addr2, count=5_000_000))
    expect(r96 == 1 and m2.call(PSYMS['ne_export_count'], count=1_000_000) == 1
           and rc2 == 0 and m2.call(PSYMS['ne_cache_lookup'], a0=m2.cstr('96'), a1=0, count=2_000_000) == 1,
           f'normal arm still succeeds and installs export protection ({r96}, {rc2})')
    m2.call(PSYMS['ne_export_disarm'], count=1_000_000)

    # 16. Cache removal outcome: failed/unmounted removal is Cache kept (not Moved); already-absent entries are Done.
    art97 = 'https://p1.music.126.net/export-97.jpg'
    m = make_m([{'id': '97', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Keep Cache', 'artist': 'Keep Artist',
                 'album': 'Keep Album', 'art': art97}],
               details={'97': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art97: COVER}, cached_lyrics={'97': '[00:01.00]Keep97'})
    p97 = f'{root}/Keep Artist/Keep Album/Keep Cache.mp3'
    m.fail.add(('unlink', cache_path('97', 'mp3')))
    arm(m, ['97']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'cache-kept session starts')
    calls = run_calls(m, cb)
    toasts = [c[1] for c in calls if c[0] == 'toast']
    r97 = row(m, 0)
    expect(r97['state'] == 2 and r97['err'] == XE_KEPT and err_key(m, r97['err']) == 'Cache kept'
           and s32(m.call(PSYMS['ne_export_fail_count'], count=1_000_000)) == 0
           and s32(m.call(PSYMS['ne_export_warn_count'], count=1_000_000)) == 1
           and p97 in m.fs and cache_path('97', 'mp3') in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('97'), a1=0, count=2_000_000) == 1
           and any(t.startswith('Moved 1 song') and '1 warning' in t and 'failed' not in t for t in toasts) and no_tmp(m),
           f'a kept cache row is Moved with a warning, not a failure ({r97}, {toasts})')

    art98 = 'https://p1.music.126.net/export-98.jpg'
    m = make_m([{'id': '98', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Gone Cache', 'artist': 'Gone Artist',
                 'album': 'Gone Album', 'art': art98}],
               details={'98': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art98: COVER}, cached_lyrics={'98': '[00:01.00]Gone98'})
    p98 = f'{root}/Gone Artist/Gone Album/Gone Cache.mp3'
    sid98 = m.cstr('98')
    removed = []

    def drop_cached(p):
        if p == p98 + '.m1tmp' and not removed:
            removed.append(s32(m.nested(PSYMS['ne_cache_remove'], sid98)))

    m.on_fsync = drop_cached
    arm(m, ['98']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'already-absent session starts')
    calls = run_calls(m, cb)
    m.on_fsync = None
    toasts = [c[1] for c in calls if c[0] == 'toast']
    r98 = row(m, 0)
    expect(removed == [1] and r98['state'] == 2 and r98['err'] == 0
           and s32(m.call(PSYMS['ne_export_fail_count'], count=1_000_000)) == 0
           and p98 in m.fs and cache_path('98', 'mp3') not in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('98'), a1=0, count=2_000_000) == 0
           and any(t.startswith('Moved 1 song') for t in toasts) and no_tmp(m),
           f'an entry removed during export while the card is mounted completes Done ({r98}, {toasts})')

    m = make_m([{'id': '99', 'type': 'mp3', 'data': MP3_SRC, 'title': 'No Card', 'artist': 'Card Artist',
                 'album': 'Card Album'}],
               details={'99': {'rc': 0, 'code': 500, 'body': b''}})
    p99 = f'{root}/Card Artist/Card Album/No Card.mp3'

    def unmount_card(p):
        if p == p99 + '.m1tmp':
            m.card_mounted = False

    m.on_fsync = unmount_card
    arm(m, ['99']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'unmounted-card session starts'); run(m, cb)
    m.on_fsync = None
    r99 = row(m, 0)
    m.card_mounted = True
    expect(r99['state'] == 2 and r99['err'] == XE_KEPT and err_key(m, r99['err']) == 'Cache kept'
           and p99 in m.fs and cache_path('99', 'mp3') in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('99'), a1=0, count=2_000_000) == 1
           and s32(m.call(PSYMS['ne_export_fail_count'], count=1_000_000)) == 0
           and s32(m.call(PSYMS['ne_export_warn_count'], count=1_000_000)) == 1 and no_tmp(m),
           f'an unmounted card at removal keeps the cache as a warning, not a failure ({r99})')

    # 17. Durable commit: temp fsync, rename and destination-directory fsync precede cache removal; sync failures
    # roll back output and retain the cached source as a failed Try Again row.
    art101 = 'https://p1.music.126.net/export-101.jpg'
    m = make_m([{'id': '101', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Durable Song',
                 'artist': 'Durable Artist', 'album': 'Durable Album', 'art': art101}],
               details={'101': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art101: COVER}, cached_lyrics={'101': '[00:01.00]Durable'})
    p101 = f'{root}/Durable Artist/Durable Album/Durable Song.mp3'
    l101 = lrc_of(p101)
    c101 = p101.rsplit('/', 1)[0] + '/cover.jpg'
    out101 = p101.rsplit('/', 1)[0]
    arm(m, ['101']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'durable commit session starts')
    calls = run_log(m, cb)
    r101 = row(m, 0)
    renames = {path: [i for i, c in enumerate(calls) if c == ('rename', tmp, path)]
               for path, tmp in ((p101, p101 + '.m1tmp'), (l101, l101 + '.m1tmp'), (c101, c101 + '.m1tmp'))}
    synced_temp = {tmp: [i for i in range(len(calls) - 2)
                         if calls[i] == ('open', tmp, 2) and calls[i + 1] == ('fsync', tmp)
                         and calls[i + 2] == ('close', tmp)]
                   for tmp in (p101 + '.m1tmp', l101 + '.m1tmp', c101 + '.m1tmp')}
    dir_syncs = [i for i, c in enumerate(calls) if c == ('fsync', out101)]
    cache_unlink = [i for i, c in enumerate(calls) if c == ('unlink', cache_path('101', 'mp3'))]
    exp101 = (r101['state'] == 2 and r101['err'] == 0 and p101 in m.fs and l101 in m.fs and c101 in m.fs
              and cache_path('101', 'mp3') not in m.fs and no_tmp(m)
              and all(len(v) == 1 for v in renames.values()) and all(synced_temp.values())
              and len(dir_syncs) >= 3 and len(cache_unlink) == 1
              and all(any(renames[path][0] < i < cache_unlink[0] for i in dir_syncs)
                      for path in (p101, l101, c101))
              and any(renames[l101][0] < i < renames[c101][0] for i in dir_syncs)
              and any(renames[c101][0] < i < renames[p101][0] for i in dir_syncs)
              and any(renames[p101][0] < i < cache_unlink[0] for i in dir_syncs))
    expect(exp101,
           f'a successful commit syncs each temp and its destination folder after rename before cache removal '
           f'({r101}, renames={renames}, synced_temp={synced_temp}, dir_syncs={dir_syncs}, cache_unlink={cache_unlink})')

    art102 = 'https://p1.music.126.net/export-102.jpg'
    m = make_m([{'id': '102', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Unsynced Dir',
                 'artist': 'Unsynced Artist', 'album': 'Unsynced Album', 'art': art102}],
               details={'102': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art102: COVER}, cached_lyrics={'102': '[00:01.00]Unsynced'})
    p102 = f'{root}/Unsynced Artist/Unsynced Album/Unsynced Dir.mp3'
    l102 = lrc_of(p102)
    c102 = p102.rsplit('/', 1)[0] + '/cover.jpg'
    out102 = p102.rsplit('/', 1)[0]
    m.fail.add(('fsync', out102))
    arm(m, ['102']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'unsynced-dir session starts')
    run(m, cb)
    r102 = row(m, 0)
    expect(r102['state'] == 3 and r102['err'] == XE_IO and err_key(m, r102['err']) == 'Try Again'
           and s32(m.call(PSYMS['ne_export_fail_count'], count=1_000_000)) == 1
           and p102 not in m.fs and l102 not in m.fs and c102 not in m.fs and no_tmp(m)
           and cache_path('102', 'mp3') in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('102'), a1=0, count=2_000_000) == 1,
           f'a destination folder fsync failure rolls back output and keeps the cached source ({r102})')

    art103 = 'https://p1.music.126.net/export-103.jpg'
    m = make_m([{'id': '103', 'type': 'mp3', 'data': MP3_SRC, 'title': 'Unsynced Temp',
                 'artist': 'Unsynced Artist', 'album': 'Unsynced Album 2', 'art': art103}],
               details={'103': {'rc': 0, 'code': 500, 'body': b''}},
               cached_covers={art103: COVER}, cached_lyrics={'103': '[00:01.00]Unsynced Temp'})
    p103 = f'{root}/Unsynced Artist/Unsynced Album 2/Unsynced Temp.mp3'
    l103 = lrc_of(p103)
    c103 = p103.rsplit('/', 1)[0] + '/cover.jpg'
    audio_tmp103 = p103 + '.m1tmp'
    temp_hits = []

    def fail_commit_temp_sync(p):
        if p == audio_tmp103:
            temp_hits.append(p)
            if len(temp_hits) == 2:
                m.fail.add(('fsync', p))

    m.on_fsync = fail_commit_temp_sync
    arm(m, ['103']); ok, cb = begin(m); expect(ok == 1 and cb is not None, 'unsynced-temp session starts')
    run(m, cb)
    m.on_fsync = None
    m.fail.discard(('fsync', audio_tmp103))
    r103 = row(m, 0)
    expect(len(temp_hits) == 2 and r103['state'] == 3 and r103['err'] == XE_IO
           and err_key(m, r103['err']) == 'Try Again'
           and s32(m.call(PSYMS['ne_export_fail_count'], count=1_000_000)) == 1
           and p103 not in m.fs and l103 not in m.fs and c103 not in m.fs and no_tmp(m)
           and cache_path('103', 'mp3') in m.fs
           and m.call(PSYMS['ne_cache_lookup'], a0=m.cstr('103'), a1=0, count=2_000_000) == 1,
           f'a commit temp fsync failure rolls back committed sidecars and keeps the cached source ({r103}, hits={len(temp_hits)})')




def ui_flow_tests(ctx):
    """LVGL export UI flow: cached selection arms Move to Folder, Moving Songs progress, completion and Back."""
    expect = ctx.expect
    NE = sibling('netease')
    LVNE = sibling('lvne')
    MP3_SRC = b'ID3\x03\x00\x00\x00\x00\x00\x00OLD' + b'\xff\xfb' + b'A' * 120
    root = '/mnt/mmc/Music'
    m = LVNE.LVNeMachine(answers=LVNE.route({'detail_answer': {'rc': 0, 'code': 500, 'body': b''}}), logged=False)
    NE._cache_file(m, '4101', 'mp3', MP3_SRC)
    NE._cache_index(m, [{'id': '4101', 'title': 'Move Song', 'sub': 'Move Artist', 'album': 'Move Album',
                         'art': '', 'level': 'lossless', 'type': 'mp3', 'size': len(MP3_SRC), 'dur': 1000,
                         'last': 1, 'saved': 1}], next_seq=300)
    assert m.open() == 0; m.settle()
    m.tap_text('Cached Songs'); m.settle()
    m.tap_text('Move Artist'); m.settle()
    m.tap_text('Move Album'); m.settle()
    LVNE.open_menu(m); LVNE.pick_word(m, 'Select'); m.settle()
    m.tap_at(280, 25); m.settle()
    picks = []
    m.stub('lvlupick_open_destination', lambda *a: picks.append('picker') or 0)
    m.tap_at(160, 418); m.settle()
    expect(picks == ['picker'] and m.call(PSYMS['ne_export_count'], count=1_000_000) == 1,
           'Move to Folder arms the cached selection and opens the move picker')
    before = len(m.timers)
    expect(NE.s32(m.call(PSYMS['ne_export_begin'], a0=m.cstr(root), count=20_000_000)) == 1,
           'ne_export_begin starts the armed session')
    ecb = m.timers[before:][0][0]
    m.tick(2); m.settle(); m.pump(2)
    mo = m.model()
    expect(mo['title'] == 'Moving Songs' and mo['count'] == 1 and mo['line'] == root
           and m.modal() and m.modal()['title'] == 'Moving Songs' and m.modal()['banner'] == 1,
           f'the active export pushes the Moving Songs progress frame ({mo}, {m.modal()})')
    # A page tick before the export timer does not advance the export.
    m.tick(3)
    expect(m.call(PSYMS['ne_export_active'], count=1_000_000) == 1
           and m.export_row(0)['state'] == 0,
           'page ticks alone do not advance the export session')
    calls = LVNE.finish_export(m, ecb)
    m.tick(2); m.settle(); m.pump(2)
    expect(m.call(PSYMS['ne_export_active'], count=1_000_000) == 0
           and m.item(0)['sub'] == 'Done' and m.model()['modal'] == 0
           and f'{root}/Move Artist/Move Album/Move Song.mp3' in m.fs
           and any('Moved 1 song' in t for t in LVNE.toasts_of(calls)),
           f'the export timer completes the move and shows Done ({m.model()}, {LVNE.toasts_of(calls)})')
    m.tap_at(25, 25); m.settle(); m.tick(2)
    expect(m.model()['title'] == 'Move Album' and m.call(PSYMS['ne_export_count'], count=1_000_000) == 0,
           f'Back closes the finished progress page and returns to the cached album ({m.model()})')
    m.destroy()



def storage_tests(ctx):
    """Storage safety: corrupt cache index preservation and recovery, stream tap guard ordering,
    adoption cleanup on an unreadable index, download part budget returns and card-full mapping."""
    expect = ctx.expect
    NE = sibling('netease')

    # corrupt indexes must not orphan-clean audio, overwrite the original index, or let the stream tap enable; retry recovers once repaired
    valid_line = b'1\t1\t4\t1000\t1001\tKept\tArtist\tAlbum\thttps://p1.music.126.net/a\tlossless\tflac\t0\n'
    corrupt_cases = [
        ('bad header', b'M1NA9 1\n' + valid_line),
        ('bad line', b'M1NA2 1\n' + valid_line + b'1\t1\t4\t0\t1002\tBroken\n'),
        ('oversized', b'M1NA2 1\n' + valid_line + b'x' * ((2 << 20) + 16)),
        ('zero size entry', b'M1NA2 1\n' + valid_line + b'1\t1\t0\t0\t1002\tZero\tA\tB\thttps://a\tlossless\tflac\t0\n'),
    ]
    for label, raw in corrupt_cases:
        m = NE._stream_m()
        p1 = NE._cache_file(m, '1001', 'flac', b'fLaC')
        p2 = NE._cache_file(m, '1002', 'mp3', b'ID3')
        p3 = NE._cache_file(m, '999', 'flac', b'orph')
        part = f'{NE.NE_AUDIO_DIR}/1001.flac.part'
        m.fs[part] = b'partial'; m.present.add(part)
        m.listing[NE.NE_AUDIO_DIR] = [('1001.flac', 8), ('1002.mp3', 8), ('999.flac', 8),
                                      ('1001.flac.part', 8), ('index', 8)]
        m.fs[NE.NE_AUDIO_INDEX] = raw; m.present.add(NE.NE_AUDIO_INDEX)
        r_enable = s32(m.call(PSYMS['ne_stream_enable'], count=5_000_000))
        expect(r_enable == 0 and NE.NE_STREAM_CTL not in m.fs,
               f'{label}: stream tap enable is refused for a corrupt cache index')
        rows = m.alloc(NE.ROWS_SIZE); m.u.mem_write(rows, bytes(NE.ROWS_SIZE))
        n = s32(m.call(PSYMS['ne_cache_rows'], a0=rows, count=5_000_000))
        expect(n == 0 and p1 in m.fs and p2 in m.fs and p3 in m.fs and part in m.fs
               and m.fs.get(NE.NE_AUDIO_INDEX) == raw
               and s32(m.call(PSYMS['ne_cache_index_unreadable'], count=1_000_000)) == 1,
               f'{label}: corrupt index preserves every audio file and the original index bytes ({n})')
        NE._cache_index(m, [{'id': '1001', 'title': 'Recovered', 'size': 4, 'last': 1, 'saved': 1}], next_seq=2)
        m.clock += 6000
        m.u.mem_write(rows, bytes(NE.ROWS_SIZE))
        n = s32(m.call(PSYMS['ne_cache_rows'], a0=rows, count=5_000_000))
        expect(n == 1, f'{label}: the retry path recovers once the index is valid ({n})')
        m.call(PSYMS['ne_rows_free'], a0=rows, count=1_000_000)

    # an unreadable index during stream adoption still cleans the part and done marker
    m = NE._stream_m()
    url = 'https://m7.music.126.net/stream/82001.flac'
    data = b'fLaC' + bytes(range(60))
    part, done_path = NE._stream_paths(url, 7)
    NE._stream_put(m, part, data); NE._stream_put(m, done_path, b'done')
    raw = b'broken index\n'
    m.fs[NE.NE_AUDIO_INDEX] = raw; m.present.add(NE.NE_AUDIO_INDEX)
    done = NE._stream_done(m, url, 7, len(data))
    meta = NE._cache_ent(m, '82001', 'Unreadable', 'Artist', 'Album', '', 'lossless', 'flac', len(data), 1000)
    expect(NE._adopt_stream(m, meta, url, done, part, done_path) == 0
           and part not in m.fs and done_path not in m.fs and m.fs.get(NE.NE_AUDIO_INDEX) == raw
           and f'{NE.NE_AUDIO_DIR}/82001.flac' not in m.fs,
           'adoption with an unreadable cache index removes part and done without touching the index')

    def dl_machine(st):
        m = NE._stream_m()
        m.free_mb = 1024
        m.site = NE.ApiSite(m, [NE._dl_site(m, st)])
        m.curl_site = m.site
        return m

    def enable_tap(m):
        expect(s32(m.call(PSYMS['ne_stream_enable'], count=5_000_000)) == 1, 'test setup enables the stream tap')
        return NE._stream_ctl(m)[3]

    def dl_start(m, sid, now=1000):
        rows = NE._rows_buf(m, NE._specs([sid], art='https://p1.music.126.net/dl'))
        expect(s32(m.call(PSYMS['ne_dl_add'], a0=rows, a1=1, count=10_000_000)) == 1,
               f'download {sid} queues')
        m.call(PSYMS['ne_dl_step'], a0=now, count=80_000_000)
        m.call(PSYMS['ne_api_step'], count=200_000_000)
        m.call(PSYMS['ne_dl_step'], a0=now + 1, count=80_000_000)
        expect(m.thread is not None, f'download {sid} starts its worker')

    def dl_pause_at(m, st, sid, chunk=64, now=1100):
        sidp = m.cstr(sid)
        st['xfer'] = lambda u, sent, total: m.nested(PSYMS['ne_dl_pause'], sidp) if sent >= chunk else None
        NE._dl_worker(m)
        m.call(PSYMS['ne_dl_step'], a0=now, count=80_000_000)
        st.pop('xfer', None)

    def ctl_total(m):
        return NE._stream_ctl(m)[3]

    def reserved(m):
        return m.call(PSYMS['ne_cache_reserved'], count=1_000_000)

    audio = b'fLaC' + bytes(range(200))  # 204 bytes

    # cancel of a paused part returns its stream budget and cache reservation
    st = {'audio': audio, 'extra': {'8101': {'size': len(audio)}}, 'chunk': 64}
    m = dl_machine(st)
    base = enable_tap(m)
    dl_start(m, '8101')
    part = f'{NE.NE_DL_DIR}/8101.part'
    dl_pause_at(m, st, '8101')
    expect(s32(m.call(PSYMS['ne_dl_state'], a0=m.cstr('8101'), count=1_000_000)) == NE.NE_DL_PAUSED
           and m.fs.get(part) == audio[:64] and ctl_total(m) == base - 64 and reserved(m) == 64,
           f'a paused download keeps 64 part bytes reserved ({ctl_total(m)}/{base}, {reserved(m)})')
    expect(s32(m.call(PSYMS['ne_dl_cancel'], a0=m.cstr('8101'), count=1_000_000)) == 1
           and part not in m.fs and ctl_total(m) == base and reserved(m) == 0,
           f'cancelling a paused download returns its stream budget ({ctl_total(m)}/{base}, {reserved(m)})')

    # a changed expected size unlinks the old part and returns its budget before the new reservation
    st = {'audio': audio, 'extra': {'8102': {'size': len(audio)}}, 'chunk': 64}
    m = dl_machine(st)
    base = enable_tap(m)
    dl_start(m, '8102')
    dl_pause_at(m, st, '8102')
    part = f'{NE.NE_DL_DIR}/8102.part'
    new_size = len(audio) + 40
    st['extra']['8102']['size'] = new_size
    expect(s32(m.call(PSYMS['ne_dl_resume'], a0=m.cstr('8102'), count=1_000_000)) == 1, 'paused download resumes')
    m.call(PSYMS['ne_dl_step'], a0=1200, count=80_000_000)
    m.call(PSYMS['ne_api_step'], count=200_000_000)
    m.call(PSYMS['ne_dl_step'], a0=1201, count=80_000_000)
    expect(m.call(PSYMS['ne_dl_state'], a0=m.cstr('8102'), count=1_000_000) == NE.NE_DL_ACTIVE
           and part not in m.fs and ctl_total(m) == base - new_size and reserved(m) == new_size,
           f'a changed download size returns the old part budget before reserving the new size ({ctl_total(m)}/{base}, {reserved(m)})')
    expect(s32(m.call(PSYMS['ne_dl_cancel'], a0=m.cstr('8102'), count=1_000_000)) == 1, 'active download cancels')
    NE._dl_worker(m)
    m.call(PSYMS['ne_dl_step'], a0=1300, count=80_000_000)
    expect(ctl_total(m) == base and reserved(m) == 0,
           f'cancelling an active download returns the new reservation ({ctl_total(m)}/{base}, {reserved(m)})')

    # a server ignoring Range truncates the part; old bytes return budget and only the kept bytes stay held
    st = {'audio': audio, 'extra': {'8103': {'size': len(audio)}}, 'chunk': 64}
    m = dl_machine(st)
    base = enable_tap(m)
    dl_start(m, '8103')
    dl_pause_at(m, st, '8103')
    st['honour'] = False
    st['partial_fail'] = 20
    expect(s32(m.call(PSYMS['ne_dl_resume'], a0=m.cstr('8103'), count=1_000_000)) == 1, 'paused download resumes')
    m.call(PSYMS['ne_dl_step'], a0=1200, count=80_000_000)
    m.call(PSYMS['ne_api_step'], count=200_000_000)
    m.call(PSYMS['ne_dl_step'], a0=1201, count=80_000_000)
    NE._dl_worker(m)
    m.call(PSYMS['ne_dl_step'], a0=1300, count=80_000_000)
    part = f'{NE.NE_DL_DIR}/8103.part'
    expect(s32(m.call(PSYMS['ne_dl_state'], a0=m.cstr('8103'), count=1_000_000)) == NE.NE_DL_FAILED
           and m.fs.get(part) == audio[:20] and ctl_total(m) == base - 20 and reserved(m) == 20,
           f'a truncated restart returns the removed bytes and keeps only the new part budget ({ctl_total(m)}/{base}, {reserved(m)})')
    expect(s32(m.call(PSYMS['ne_dl_cancel'], a0=m.cstr('8103'), count=1_000_000)) == 1
           and part not in m.fs and ctl_total(m) == base and reserved(m) == 0,
           f'cancelling the failed truncated download restores the stream budget ({ctl_total(m)}/{base}, {reserved(m)})')

    # a card write failing with ENOSPC or EDQUOT maps to Card is full and keeps the partial bytes
    for code, label, sid in ((28, 'ENOSPC', '8104'), (1133, 'EDQUOT', '8105')):
        st = {'audio': audio, 'extra': {sid: {'size': len(audio)}}, 'chunk': 64}
        m = dl_machine(st)
        base = enable_tap(m)
        dl_start(m, sid)
        part = f'{NE.NE_DL_DIR}/{sid}.part'
        def inject(u, sent, total, _m=m, _st=st, _part=part, _code=code):
            if sent >= 64 and not _st.get('injected'):
                _st['injected'] = True
                _m.fail.add(('write', _part))
                _m.set_errno(_code)
        st['xfer'] = inject
        NE._dl_worker(m)
        m.call(PSYMS['ne_dl_step'], a0=1100, count=80_000_000)
        expect(s32(m.call(PSYMS['ne_dl_state'], a0=m.cstr(sid), count=1_000_000)) == NE.NE_DL_FAILED
               and s32(m.call(PSYMS['ne_dl_error'], a0=m.cstr(sid), count=1_000_000)) == 100
               and m.fs.get(part) == audio[:64] and ctl_total(m) == base - 64,
               f'{label} on a card write maps to Card is full and keeps the partial bytes')
        expect(s32(m.call(PSYMS['ne_dl_cancel'], a0=m.cstr(sid), count=1_000_000)) == 1
               and part not in m.fs and ctl_total(m) == base and reserved(m) == 0,
               f'{label}: cancelling the failed download returns its part budget')

SECTIONS = [tag_tests, protect_tests, api_export_tests, move_picker_tests, path_tests, flow_tests, ui_flow_tests, storage_tests]
