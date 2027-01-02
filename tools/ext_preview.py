"""Fork-owned manual screenshot entries for the NetEase Cloud Music root page."""


def build(g):
    F, live = g['F'], g['live']

    def netease_root(h):
        """Signed in on the NetEase Cloud Music root page."""
        N = h.sibling('lvne')
        m = F.machine(N.LVNeMachine, answers=N.route({'account_answer': N.profile(nick='Miles Davis', vip=11)}), logged=True)
        assert m.open() == 0
        m.settle()
        N.wait_for(m, lambda: m.model()['line'].startswith('Miles Davis'))
        m.pump(2)
        return F.rest(m)

    @live
    def netease(h): return netease_root(h)

    return {'netease': netease, 'netease-light': F.lit(netease)}
