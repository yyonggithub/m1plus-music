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


K_LYRIC, K_DETAIL, K_ALBUM_META, K_XLYRIC = 12, 18, 19, 20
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
            'track': num(META_OFF + 928), 'disc': num(META_OFF + 932), 'year': num(META_OFF + 936)}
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
                  'track': 0, 'disc': 0, 'year': 0}

    def body(x):
        return {'rc': 0, 'code': 200, 'body': json.dumps(x, ensure_ascii=False).encode()}

    def work(m):
        expect(m.thread is not None, 'queueing the job starts the worker')
        m.call(m.thread[0], a0=m.thread[1], count=1 << 30)

    # /api/v3/song/detail: one-id c form, matching songs[] entry parsed into ne_meta_t
    songs = [{'id': 77, 'name': '歌', 'ar': [{'name': 'A'}, {'name': 'B'}],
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
                               'track': 4, 'disc': 0, 'year': 2020},
           f'song detail meta carries title/artists/album/album id/cover/track/year ({res})')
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


def move_picker_tests(ctx):
    """Single-folder move destination mode of the folder picker (lupick_open_move): no selection UI, row taps only
    enter folders, Move Here starts the export with the current full path, Back/disarm cancel without starting it."""
    expect = ctx.expect
    import pod_i18n
    LU = sibling('libupdate')

    class MovePM(LU.PM):
        """The picker's machine with PageMachine-style traps for ne_export_begin/ne_export_disarm."""
        def __init__(self):
            super().__init__()
            self.traps, self.trap_log = {}, []

        def _hook(self, u, address, size, _):
            if address in self.traps:
                a0 = u.reg_read(UC_MIPS_REG_A0)
                self.trap_log.append((self.traps[address], a0) + tuple(u.reg_read(r) for r in (UC_MIPS_REG_A1, UC_MIPS_REG_A2, UC_MIPS_REG_A3)))
                self.calls.append((self.traps[address], a0))
                u.reg_write(UC_MIPS_REG_V0, 0)
                u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA))
                return
            return super()._hook(u, address, size, _)

    def move_picker(card=None):
        m = MovePM()
        m.mtimes, m.statx_paths, m.copy_queue = {}, [], True
        m.window, m.load_image = 0x20001000, 0
        m.layer, m.path, m.offs, m.shown = 0, '', [], []
        m.listing = {k: list(v) for k, v in (card or LU.CARD).items()}
        for w in LU.LP_WIDGETS:
            Machine.widget(m, w)
        m.canvas = m.alloc(0x80)
        m.oy_canvas = m.canvas
        m.images = {'unselect': (26, 26, struct.pack('<I', 0xff111111) * 676),
                    'selected': (26, 26, struct.pack('<I', 0xff2222ee) * 676)}
        win, lv, sv, view = m.alloc(0x80), m.alloc(0x80), m.alloc(0x180), m.widgets['view_grid']
        m.u.mem_write(sv, bytes(0x180))
        for w, y, h, parent in ((win, 30, 450, 0), (lv, 50, LU.VIEW_H, win), (sv, 0, LU.VIEW_H, lv)):
            for off, v in ((4, y), (8, 320), (0xc, h), (0x44, parent)):
                m.setword(w + off, v)
        m.setword(sv + 8, 310)
        m.widgets['lupick_scrollview'] = sv
        for off, v in ((4, 0), (8, 320), (0xc, LU.VIEW_H), (0x44, sv)):
            m.setword(view + off, v)
        m.setword(m.widgets['label_title'] + 8, 156)
        m.mem_geometry, m.live_scroll = True, frozenset({sv})
        m.sv, m.view = sv, view
        m.traps[PSYMS['ne_export_begin']] = 'begin'
        m.traps[PSYMS['ne_export_disarm']] = 'disarm'
        m.handlers[PSYMS['ne_export_begin']] = 'begin'
        m.handlers[PSYMS['ne_export_disarm']] = 'disarm'
        m.call(PSYMS['lupick_open_move'], count=900000000)
        return m

    def traps(m, name):
        return [c for c in m.trap_log if c[0] == name]

    def destroy(m):
        m.calls.clear()
        m.fire(O['EVT_DESTROY'])

    expect('Move Here' in pod_i18n.TEXT and all(pod_i18n.TEXT['Move Here'][loc] for loc in pod_i18n.LOCALES),
           'Move Here is translated in all 13 languages')

    # opening move mode: the same picker window/listing, Select All hidden and inert, Move Here always live, no marks/covered styles
    m = move_picker()
    expect(('window_open', 'm1plus_lupick') in m.calls, 'lupick_open_move opens the same m1plus_lupick window')
    expect(m.wtext.get(m.widgets['label_title']) == 'Choose Folders', 'the root title stays Choose Folders in move mode')
    rows, chev = LU.lp_sweep(m, len(LU.ROOT_ORDER))
    expect(rows == LU.ROOT_ORDER and chev == [LU.ROOT_ORDER.index(n) for n in ('Albums', 'Android', 'Classical', 'Hi-Res', 'Linked', 'Weird')],
           f'the move picker lists the root folders in the same order with the same chevrons ({rows})')
    expect(vis(m, 'btn_selall') == (0, 0), f'Select All is hidden and insensitive in move mode ({vis(m, "btn_selall")})')
    expect(LU.pill(m) == ('Move Here', 1) and m.props.get((m.widgets['lp_scan'], 'enable'), 1) == 1,
           f'the pill reads Move Here and is enabled ({LU.pill(m)})')
    blits, texts, fills = LU.lp_paint(m)
    styles = [s for (_t, _r), s in texts]
    expect('label_row_title' in styles and 'label_row_dim' not in styles and 'label_cap' in styles
           and not any(isinstance(b[2], (tuple, list)) and (b[2][2], b[2][3]) == (26, 26) for b in blits),
           f'move mode paints title-styled rows, no dimmed rows and no select circles ({styles})')
    LU.lp_click(m, 'btn_selall')
    expect(m.wtext.get(m.widgets['label_title']) == 'Choose Folders' and LU.pill(m) == ('Move Here', 1) and not traps(m, 'begin'),
           'Select All does nothing in move mode')

    # row taps: a folder with subfolders enters (even in the old circle zone); a folder with none does nothing
    ix = LU.ROOT_ORDER.index
    m.trap_log.clear()
    LU.lp_tap(m, ix('Downloads'), 150)
    expect(m.wtext.get(m.widgets['label_title']) == 'Choose Folders' and not traps(m, 'begin') and not traps(m, 'disarm'),
           'a tap on a folder without subfolders does nothing in move mode')
    LU.lp_tap(m, ix('Hi-Res'), 150)
    expect(m.wtext.get(m.widgets['label_title']) == 'Hi-Res'
           and LU.lp_sweep(m, 4)[0] == ['DSD', 'FLAC 24-96', 'FLAC 24-192', 'MQA'] and not traps(m, 'begin'),
           'a tap on a folder with subfolders enters it in move mode')
    LU.lp_back(m)
    LU.lp_tap(m, ix('Albums'), 30)
    expect(m.wtext.get(m.widgets['label_title']) == 'Albums' and LU.lp_sweep(m, 2)[0] == ['Pop', 'Rock'],
           'in move mode the old select-circle zone also enters the folder rather than toggling')
    LU.lp_back(m)
    expect(m.wtext.get(m.widgets['label_title']) == 'Choose Folders' and 'navigator_back' not in m.names(),
           'Back in a subfolder returns to the root without closing the picker')

    # Move Here: ne_export_begin gets the current full path, then navigator_back; destroy after choosing does not disarm
    m.trap_log.clear()
    LU.lp_tap(m, ix('Hi-Res'), 150)
    m.calls.clear()
    m.trap_log.clear()
    LU.lp_click(m, 'lp_scan')
    names = m.names()
    beg = traps(m, 'begin')
    expect([m.read_cstr(c[1]) for c in beg] == ['/mnt/mmc/Hi-Res']
           and 'navigator_back' in names and names.index('begin') < names.index('navigator_back')
           and not traps(m, 'disarm'),
           f'Move Here calls ne_export_begin with the full current path then navigator_back ({[m.read_cstr(c[1]) for c in beg]}, {names})')
    destroy(m)
    expect(not traps(m, 'disarm') and 'disarm' not in m.names(), 'destroying the move picker after Move Here does not disarm')

    # root Back: navigator_back directly, no begin; destroy calls ne_export_disarm once
    m = move_picker()
    LU.lp_sweep(m, len(LU.ROOT_ORDER))
    m.trap_log.clear()
    LU.lp_back(m)
    expect('navigator_back' in m.names() and not traps(m, 'begin'), 'Back at the root closes the move picker without starting the export')
    destroy(m)
    expect([c[0] for c in m.trap_log] == ['disarm'], f'destroying the unchosen move picker calls ne_export_disarm once ({m.trap_log})')

    # closing without Back (hardware Back closes the window) disarms as well
    m = move_picker({'/mnt/mmc': []})
    expect(m.wtext.get(m.widgets['label_status']) == 'No folders' and LU.pill(m) == ('Move Here', 1),
           'an empty root shows No folders while Move Here stays enabled in move mode')
    destroy(m)
    expect(traps(m, 'disarm') and not traps(m, 'begin'), 'closing an empty move picker without choosing disarms')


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
    expect(paths('/mnt/mmc', 'A', 'B', 'C', 'mp3', cap=16)[0] == 0,
           'outputs that do not fit cap are refused')
    expect(paths('/mnt/mmc/' + 'a' * 510, 'A', 'B', 'C', 'mp3')[0] == 0,
           'a path of 512 bytes or more is refused')


SECTIONS = [tag_tests, protect_tests, api_export_tests, move_picker_tests, path_tests]
