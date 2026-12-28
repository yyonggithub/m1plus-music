"""NetEase cache export (patch/neexport.c, patch/netag.c; docs/modules/neexport.md): container tag writing,
sanitized paths, background move worker, selection UI and API detail/lyric fetching."""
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

    m = Machine()
    m.fs[NT_SRC] = _mp4_fixture(True)[0]
    m.fail.add(('write', NT_DST))
    job = _nt_job(m, NT_SRC, NT_DST, 'm4a', title='Song')
    r = s32(m.call(PSYMS['nt_write'], a0=job, count=2_000_000))
    expect(r == -2 and NT_DST not in m.fs, 'a failed M4A write removes dst and returns NT_EIO')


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


SECTIONS = [tag_tests, protect_tests]
