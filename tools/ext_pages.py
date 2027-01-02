"""Fork-owned page registry additions: actions, menu items, Extras group membership and setting files."""
import sys


MENU_ID_MAX = 64
SETTING_FILE_MAX = 16   # mirrors EXT_SETTING_FILE_MAX in patch/ext.h / patch/setfiles.c


class Row:
    """A menu row (label, action, arg, stable id, saved character) as pod_pages.Row expects."""

    def __init__(self, label, action, arg=0, id=None, char=None):
        self.label, self.action, self.arg = label, action, arg
        self.id, self.char = id, char


ACTIONS = {
    'ACT_NEMUSIC': 236,   # link row (main menu / Extras): opens the LVGL NetEase Cloud Music page (patch/lvne.c)
}

ITEMS = [
    # NetEase Cloud Music (docs/modules/netease.md): the independent direct-streaming service; listed on Extras in Streaming.
    Row('NetEase Cloud Music', ACTIONS['ACT_NEMUSIC'], id=63, char='q'),
]

EXTRAS_ADDITIONS = {
    'Streaming': ('NetEase Cloud Music',),
}

SETTING_FILES = ('netease-quality', 'netease-cache')
assert len(SETTING_FILES) <= SETTING_FILE_MAX and len(set(SETTING_FILES)) == len(SETTING_FILES)
assert all(name and '/' not in name for name in SETTING_FILES)

# Extra INFO ids the extension reserves beyond the setting files it contributes (counted from SETTING_FILES).
INFO_COUNTS = {}


def check(upstream=None):
    """Refuse duplicate extension action ids, menu labels/ids/characters or collisions with upstream."""
    ids = {}
    for name, value in ACTIONS.items():
        assert value not in ids, f'extension actions share id {value}: {ids[value]} and {name}'
        ids[value] = name
    pod_pages = sys.modules.get('pod_pages')
    if upstream is None:
        if pod_pages is not None:
            upstream = getattr(pod_pages, 'UPSTREAM_ACTIONS', None)
            if upstream is None:
                upstream = {k: v for k, v in vars(pod_pages).items()
                            if k.startswith('ACT_') and isinstance(v, int) and k not in ACTIONS}
        else:
            upstream = {}
    for name, value in ACTIONS.items():
        assert name not in upstream, f'extension action {name} collides with an upstream action name'
        assert value not in upstream.values(), f'extension action {name} id {value} collides with an upstream action'
    labels = [r.label for r in ITEMS]
    assert len(labels) == len(set(labels)), 'extension menu items repeat a label'
    assert all(r.action in ACTIONS.values() for r in ITEMS), 'extension menu item uses an unregistered action id'
    upstream_labels = set(getattr(pod_pages, 'UPSTREAM_MENU_LABELS', ())) if pod_pages is not None else set()
    upstream_ids = set(getattr(pod_pages, 'UPSTREAM_MENU_IDS', ())) if pod_pages is not None else set()
    upstream_chars = set(getattr(pod_pages, 'UPSTREAM_MENU_CHARS', ())) if pod_pages is not None else set()
    seen_ids, seen_chars = set(), set()
    for r in ITEMS:
        iid, ch = getattr(r, 'id', None), getattr(r, 'char', None)
        assert r.label not in upstream_labels, f'extension menu item {r.label!r} label collides with an upstream item'
        assert isinstance(iid, int) and 0 <= iid < MENU_ID_MAX, f'extension menu item {r.label!r} id {iid!r} is not in 0..{MENU_ID_MAX - 1}'
        assert iid not in upstream_ids, f'extension menu item {r.label!r} id {iid} collides with an upstream item'
        assert iid not in seen_ids, f'extension menu items share id {iid}'
        seen_ids.add(iid)
        assert isinstance(ch, str) and len(ch) == 1 and 33 <= ord(ch) <= 126 and ch != '-', f'extension menu item {r.label!r} has invalid saved character {ch!r}'
        assert ch not in upstream_chars, f'extension menu item {r.label!r} character {ch!r} is used by upstream'
        assert ch not in seen_chars, f'extension menu items share saved character {ch!r}'
        seen_chars.add(ch)
    assert len(SETTING_FILES) <= SETTING_FILE_MAX and len(set(SETTING_FILES)) == len(SETTING_FILES)
