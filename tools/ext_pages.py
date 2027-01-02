"""Fork-owned page registry additions: actions, menu items, Extras group membership and setting files."""
import sys


class Row:
    """A menu row (label, action, arg) as pod_pages.Row expects."""

    def __init__(self, label, action, arg=0):
        self.label, self.action, self.arg = label, action, arg


ACTIONS = {
    'ACT_NEMUSIC': 236,   # link row (main menu / Extras): opens the LVGL NetEase Cloud Music page (patch/lvne.c)
}

ITEMS = [
    # NetEase Cloud Music (docs/modules/netease.md): the independent direct-streaming service; listed on Extras in Streaming.
    Row('NetEase Cloud Music', ACTIONS['ACT_NEMUSIC']),
]

EXTRAS_ADDITIONS = {
    'Streaming': ('NetEase Cloud Music',),
}

SETTING_FILES = ('netease-quality', 'netease-cache')

# Extra INFO ids the extension reserves beyond the setting files it contributes (counted from SETTING_FILES).
INFO_COUNTS = {}


def check(upstream=None):
    """Refuse duplicate extension action ids or collisions with upstream's ACT_* globals."""
    ids = {}
    for name, value in ACTIONS.items():
        assert value not in ids, f'extension actions share id {value}: {ids[value]} and {name}'
        ids[value] = name
    if upstream is None:
        pod_pages = sys.modules.get('pod_pages')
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
