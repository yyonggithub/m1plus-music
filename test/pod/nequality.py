"""Small NetEase boundaries (patch/netag.c): short/missing lyric BOM prefixes and write errno mapping."""
import struct
from harness import *   # noqa: F401,F403  (test/patch.py initialises the harness before loading a module)

NT_OK, NT_EFORMAT, NT_EIO, NT_ENOSPC, NT_ECANCEL = 0, -1, -2, -3, -4
SRC, DST = '/mnt/mmc/ne-audio/9001.bin', '/mnt/mmc/Music/9001.bin.m1tmp'
TYPES = ('mp3', 'flac', 'm4a')


def s32(v): return v - (1 << 32) if v & 0x80000000 else v


def raw(m, data):
    a = m.alloc(len(data) + 1)
    m.u.mem_write(a, data + b'\0')
    return a


def job(m, typ, lyrics=0):
    t = {'mp3': 1, 'flac': 2, 'm4a': 3}[typ]
    j = m.alloc(48)
    m.u.mem_write(j, struct.pack('<12I', m.cstr(SRC), m.cstr(DST), t, m.cstr('Song'), 0, 0, 0, lyrics, 0, 0, 0, 0))
    return j


def box(t, payload):
    return struct.pack('>I', 8 + len(payload)) + t + payload


def source(typ):
    if typ == 'mp3':
        return b'\xff\xfb' + b'A' * 64
    if typ == 'flac':
        return b'fLaC' + bytes([0x80, 0, 0, 0x22]) + b'\0' * 34 + b'\xff\xf8' + b'F' * 16
    return box(b'ftyp', b'M4A \0\0\0\0mp42') + box(b'moov', b'') + box(b'mdat', b'AUDIO' * 4)


def has_lyrics(data, typ, want):
    if typ == 'mp3':
        return (want is None and b'USLT' not in data) or (want is not None and b'USLT' in data and want in data)
    if typ == 'flac':
        return (want is None and b'LYRICS=' not in data) or (want is not None and b'LYRICS=' + want in data)
    return (want is None and b'\xa9lyr' not in data) or (want is not None and b'\xa9lyr' in data and want in data)


def bom_tests(ctx):
    """A lyric BOM is stripped only when the string is at least 3 bytes and actually begins with EF BB BF."""
    expect = ctx.expect
    for typ in TYPES:
        for data, want in ((b'', None), (b'\xef', b'\xef'), (b'\xef\xbb', b'\xef\xbb'),
                           (b'\xef\xbbA', b'\xef\xbbA'), (b'\xef\xbb\xbf', None),
                           (b'\xef\xbb\xbfhello', b'hello')):
            m = Machine()
            m.fs[SRC] = source(typ)
            r = s32(m.call(PSYMS['nt_write'], a0=job(m, typ, raw(m, data)), count=2_000_000))
            out = bytes(m.fs.get(DST, b''))
            label = data.hex() or 'empty'
            expect(r == NT_OK and out and has_lyrics(out, typ, want),
                   f'{typ} lyrics {label} are written safely (stripped only for a real 3-byte BOM)')
        m = Machine()
        m.fs[SRC] = source(typ)
        r = s32(m.call(PSYMS['nt_write'], a0=job(m, typ, 0), count=2_000_000))
        out = bytes(m.fs.get(DST, b''))
        expect(r == NT_OK and has_lyrics(out, typ, None), f'{typ} with NULL lyrics writes no lyric field')


def errno_tests(ctx):
    """Write and fsync failures map ENOSPC/EDQUOT to NT_ENOSPC (Card is full) and other errno to NT_EIO."""
    expect = ctx.expect
    cases = (
        ('write', 28, NT_ENOSPC, 'ENOSPC'),
        ('write', 1133, NT_ENOSPC, 'EDQUOT'),
        ('write', 5, NT_EIO, 'EIO'),
        ('fsync', 1133, NT_ENOSPC, 'EDQUOT on fsync'),
        ('fsync', 28, NT_ENOSPC, 'ENOSPC on fsync'),
    )
    for how, errno, want, label in cases:
        for typ in TYPES:
            m = Machine()
            m.fs[SRC] = source(typ)
            m.fail.add((how, DST))
            m.set_errno(errno)
            r = s32(m.call(PSYMS['nt_write'], a0=job(m, typ), count=2_000_000))
            expect(r == want and DST not in m.fs,
                   f'{typ} {how} failure with {label} returns {want} and removes dst')


SECTIONS = [bom_tests, errno_tests]
