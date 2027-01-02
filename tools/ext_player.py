"""Fork-owned hciplayer manifest for the read-only stream cache tap (patch/streamtap_player.c)."""
import re, struct

SOURCES = ['streamtap_player.c']

STREAM_READ = 0x4a6014   # stock stream_read_internal
PINS = (
    (0x4a6014, 0x27bdffc0, 'stream_read_internal prologue'),
    (0x4a6058, 0x8e020018, 'stream_read_internal: lw type +0x18'),
    (0x4a6090, 0x8e110048, 'stream_read_internal: lw eof +0x48'),
    (0x4a6170, 0xae030048, 'stream_read_internal: sw eof +0x48'),
    (0x4a6228, 0xae030048, 'stream_read_internal: sw eof +0x48'),
    (0x4a622c, 0x8e030030, 'stream_read_internal: lw pos lo +0x30'),
    (0x4a6234, 0x8e050034, 'stream_read_internal: lw pos hi +0x34'),
    (0x4a626c, 0xae060030, 'stream_read_internal: sw pos lo +0x30'),
    (0x4a6270, 0xae030034, 'stream_read_internal: sw pos hi +0x34'),
    (0x4a6274, 0xae000048, 'stream_read_internal: sw zero eof +0x48'),
    (0x4a5b10, 0xae82005c, 'stream_open: sw url +0x5c'),
    (0x4a68c4, 0x8e04005c, 'stream_close: lw url +0x5c'),
    (0x4a68d8, 0x8e04005c, 'stream_close: lw url +0x5c'),
)
CALL_EDITS = (
    (0x4a6308, 0x0c129805, 'streamtap_read'),
    (0x4a6348, 0x0c129805, 'streamtap_read'),
    (0x4aac34, 0x0c129805, 'streamtap_read'),
    (0x4aada4, 0x0c129805, 'streamtap_read'),
    (0x4ccce4, 0x0c129805, 'streamtap_read'),
    (0x4ccf68, 0x0c129805, 'streamtap_read'),
)
LIBC = {
    'mkdir': ('int', 'const char *, int', 'mkdir'),
    'unlink': ('int', 'const char *', 'unlink'),
    'pthread_mutex_lock': ('int', 'void *', 'pthread_mutex_lock'),
    'pthread_mutex_unlock': ('int', 'void *', 'pthread_mutex_unlock'),
}
KEEP = ['streamtap_read']


def _word(raw, addr, pod):
    return struct.unpack_from('<I', raw, pod.fileoff(raw, addr))[0]


def check_stock(raw, pod):
    for addr, old, what in PINS:
        pod.check(_word(raw, addr, pod) == old, f'{addr:#x} ({what}): {_word(raw, addr, pod):#010x} != pinned {old:#010x}')
    for addr, old, name in CALL_EDITS:
        pod.check(_word(raw, addr, pod) == old, f'{addr:#x} ({name}): {_word(raw, addr, pod):#010x} != {old:#010x}')


def patch(image, syms, pod, payload_len):
    from mod_player import PLAYER_BASE
    for addr, _, name in CALL_EDITS:
        target = syms[name]
        pod.check(PLAYER_BASE <= target < PLAYER_BASE + payload_len, f'{name} outside the payload')
        struct.pack_into('<I', image, pod.fileoff(image, addr), 0x0c000000 | target >> 2)


def include_manifest_symbol(name):
    return re.fullmatch(r'streamtap_\w+', name) is not None


def manifest(syms):
    return {
        'stream_read_calls': [
            {'addr': addr, 'stock': old, 'target': syms[name], 'name': name}
            for addr, old, name in CALL_EDITS
        ],
    }
