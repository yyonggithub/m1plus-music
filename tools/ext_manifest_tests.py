"""Tests of the fork-owned extension manifests and the loader seams of the upstream tools."""
import os, re, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, 'tools')
if TOOLS not in sys.path: sys.path.insert(0, TOOLS)


def tests():
    def expect(name, cond):
        if not cond: raise AssertionError(name)

    import ext_pages, ext_pod, ext_i18n, pod, pod_pages, pod_i18n

    saved = dict(ext_pages.ACTIONS)
    try:
        ext_pages.ACTIONS['ACT_TEST_DUP'] = next(iter(saved.values()))
        try:
            ext_pages.check(); rejected = False
        except Exception:
            rejected = True
    finally:
        ext_pages.ACTIONS.clear(); ext_pages.ACTIONS.update(saved)
    expect('ext_pages.check rejects a duplicate action id', rejected)

    saved = dict(ext_pages.ACTIONS)
    try:
        ext_pages.ACTIONS['ACT_TEST_UPSTREAM'] = pod_pages.ACT_HOME
        try:
            ext_pages.check(); rejected = False
        except Exception:
            rejected = True
    finally:
        ext_pages.ACTIONS.clear(); ext_pages.ACTIONS.update(saved)
    expect('ext_pages.check rejects an upstream action id collision', rejected)

    saved = dict(ext_pages.ACTIONS)
    try:
        ext_pages.ACTIONS['ACT_HOME'] = 999
        try:
            ext_pages.check(); rejected = False
        except Exception:
            rejected = True
    finally:
        ext_pages.ACTIONS.clear(); ext_pages.ACTIONS.update(saved)
    expect('ext_pages.check rejects an upstream action name collision', rejected)

    expect('ext_pod registers hook 51 for ne_start_playqueue',
           any(h['target'] == 'ne_start_playqueue' and h['addr'] == 0x4e4c00 for h in ext_pod.HOOKS))
    expect('shared libc imports stay in pod.LIBC, not ext_pod.LIBC',
           'pthread_self' in pod.LIBC and 'pthread_self' not in ext_pod.LIBC)

    import ext_player
    from mod_player import PLAYER_BASE

    class _Pod:
        @staticmethod
        def fileoff(image, addr): return 0
        @staticmethod
        def check(cond, msg):
            if not cond: raise ValueError(msg)

    target = PLAYER_BASE + 4
    try:
        ext_player.patch(bytearray(4), {'streamtap_read': target}, _Pod, 4)
        refused = False
    except ValueError:
        refused = True
    expect('ext_player.patch rejects a streamtap target outside the actual payload length', refused)
    img = bytearray(4)
    ext_player.patch(img, {'streamtap_read': target}, _Pod, 8)
    expect('ext_player.patch writes the jal for a target inside the actual payload length',
           int.from_bytes(img, 'little') == (0x0c000000 | target >> 2))
    expect('ext_pod lists all NetEase sources and the extension boundary',
           {'ext.c', 'nequal.c', 'necode.c', 'neparse.c', 'nelist.c', 'neapi.c', 'nelogin.c', 'necover.c', 'neaudio.c',
            'netag.c', 'neexport.c', 'nedl.c', 'nestream.c', 'neplay.c', 'nelyric.c', 'lvne.c', 'lvnelogin.c', 'lvneset.c'}
           <= set(ext_pod.SOURCES))
    expect('ext_pod keeps the neutral extension API symbols for tests',
           {'ext_rec_owned', 'ext_rec_liked', 'ext_boot_early', 'ext_open_row', 'ext_setting_file_path'} <= set(ext_pod.KEEP))
    ext_h = open(os.path.join(ROOT, 'patch', 'ext.h'), encoding='utf-8').read()
    cap_match = re.search(r'#define\s+EXT_SETTING_FILE_MAX\s+(\d+)', ext_h)
    cap = int(cap_match.group(1)) if cap_match else None
    expect('extension setting files fit EXT_SETTING_FILE_MAX in patch/ext.h',
           cap == ext_pages.SETTING_FILE_MAX and len(ext_pages.SETTING_FILES) <= cap)

    upstream = subprocess.check_output(['git', '-C', ROOT, 'show', '1.15.0:tools/pod_pins.py'])
    expect('tools/pod_pins.py byte-equals upstream 1.15.0',
           open(os.path.join(TOOLS, 'pod_pins.py'), 'rb').read() == upstream)

    expect('pod_pages merges extension menu items',
           all(any(r.label == e.label and r.action == e.action and r.arg == e.arg for r in pod_pages.ITEMS) for e in ext_pages.ITEMS)
           and any(r.label == 'NetEase Cloud Music' and r.action == pod_pages.ACT_NEMUSIC for r in pod_pages.ITEMS)
           and len({r.label for r in pod_pages.ITEMS}) == len(pod_pages.ITEMS)
           and pod_pages.MENU_ID_MAX == ext_pages.MENU_ID_MAX)
    expect('ext_pages.check accepts its own actions and upstream action ids are preserved',
           getattr(pod_pages, 'ACT_NEMUSIC', None) in ext_pages.ACTIONS.values())

    ne = next(r for r in ext_pages.ITEMS if r.label == 'NetEase Cloud Music')
    expect('NetEase menu item has stable id 63 and saved character q',
           ne.id == 63 and ne.char == 'q')
    for label, item in (('duplicate menu id', ext_pages.Row('Dup Id', ne.action, 0, 63, 'r')),
                        ('upstream menu id', ext_pages.Row('Upstream Id', ne.action, 0, 0, 'r')),
                        ('duplicate menu character', ext_pages.Row('Dup Char', ne.action, 0, 62, 'q')),
                        ('upstream menu character', ext_pages.Row('Upstream Char', ne.action, 0, 62, 'p')),
                        ('duplicate menu label', ext_pages.Row(ne.label, ne.action, 0, 62, 'r')),
                        ('upstream menu label', ext_pages.Row('Albums', ne.action, 0, 62, 'r')),
                        ('control menu character', ext_pages.Row('Control Char', ne.action, 0, 62, '\x01')),
                        ('newline menu character', ext_pages.Row('Newline Char', ne.action, 0, 62, '\n')),
                        ('space menu character', ext_pages.Row('Space Char', ne.action, 0, 62, ' '))):
        saved_items = list(ext_pages.ITEMS)
        try:
            ext_pages.ITEMS.append(item)
            try:
                ext_pages.check(); rejected = False
            except Exception:
                rejected = True
        finally:
            ext_pages.ITEMS[:] = saved_items
        expect('ext_pages.check rejects a ' + label, rejected)

    expect('menu parser maps saved q to NetEase id 63',
           pod_pages.parse_menu_full(b'q\n') == ([63], [])
           and pod_pages.format_menu([63]) == 'q\n'
           and pod_pages.parse_menu(b'012345678abcdefghijklmnopq\n') == list(range(25)) + [63])
    expect('generated menu id/char tables keep gaps unused and preserve q',
           pod_pages.POD_MENU_ID_CHARS[25] == 0 and pod_pages.POD_MENU_CHAR_IDS[ord('q')] == 63
           and pod_pages.MENU_ID_MAX == ext_pages.MENU_ID_MAX == 64 and pod_pages.ITEM_BY_ID[63].label == 'NetEase Cloud Music')

    migrated = dict(ext_i18n.specs(pod_i18n._t))
    expect('pod_i18n.TEXT keeps every migrated extension key',
           migrated and all(k in pod_i18n.TEXT and pod_i18n.TEXT[k] == v for k, v in migrated.items()))
    expect('upstream NetEase online-art translation stays in pod_i18n', 'NetEase' in pod_i18n.TEXT)
