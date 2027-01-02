"""Power and performance checks (patch/net.c, necover.c, lvp/neplay, timers, cache/list I/O): curl easy-handle reuse, cover poll caching, adaptive timers, cached cache-mode, queue/likes scan avoidance, low-risk I/O."""
import importlib.util, os, struct
from harness import *  # noqa: F401,F403
import pod
from unicorn import mips_const as MC

HERE = os.path.dirname(os.path.abspath(__file__))
_CACHE = {}


def sibling(name):
    """Another feature's test module (helpers/machines) loaded once; the literal calls below also declare test dependencies."""
    if name not in _CACHE:
        spec = importlib.util.spec_from_file_location(f'nepower_{name}', os.path.join(HERE, name + '.py'))
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        _CACHE[name] = mod
    return _CACHE[name]


def NE():
    """The NetEase feature test module (machines and row/index/site helpers)."""
    return sibling('netease')


def LV():
    """The LVGL feature test module (Now Playing/Queue machines)."""
    return sibling('lvgl')


def LNE():
    """The LVGL NetEase feature test module (browse page machine)."""
    return sibling('lvne')


def _iso(m):
    """Replacement for payload functions after machine construction."""
    iso = type('Iso', (), {})()
    iso.m, iso.old, iso.stubs = m, m._hook, {}

    def add(sym, fn):
        if sym in PSYMS:
            addr = PSYMS[sym]
            m.handlers[addr] = sym
            iso.stubs[addr] = (sym, fn)

    def hook(u, address, size, ud):
        st = iso.stubs.get(address)
        if not st:
            return iso.old(u, address, size, ud)
        sym, fn = st
        a0, a1, a2, a3 = (u.reg_read(r) for r in (UC_MIPS_REG_A0, UC_MIPS_REG_A1, UC_MIPS_REG_A2, UC_MIPS_REG_A3))
        ret = fn(iso.m, a0, a1, a2, a3)
        u.reg_write(UC_MIPS_REG_V0, (ret or 0) & 0xffffffff)
        u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA))

    m._hook = hook
    iso.add = add
    return iso


def curl_tests(ctx):
    """NetEase requests keep one easy handle per worker until its queue ends; failures drop the handle."""
    expect = ctx.expect
    NE_ = NE()
    prof = {'rc': 0, 'code': 200, 'body': b'{"code":200,"profile":{"userId":"42","nickname":"Nick","vipType":3},"account":{"id":42}}'}
    # Two queued API jobs in one worker run reuse a single easy handle and drop it only at worker exit.
    m = NE_.api_m([prof, prof])
    expect(NE_.s32(m.call(PSYMS['ne_api_account'], a0=1, count=2_000_000)) == NE_.NE_OK
           and NE_.s32(m.call(PSYMS['ne_api_account'], a0=2, count=2_000_000)) == NE_.NE_OK,
           'two NetEase API jobs queue')
    m.calls = []
    m.call(m.thread[0], a0=m.thread[1], count=1 << 30)
    work = list(m.calls)
    inits = [c for c in work if c[0] == 'curl_easy_init']
    cleans = [c for c in work if c[0] == 'curl_easy_cleanup']
    expect(len(m.site.reqs) == 2, 'the worker sends both NetEase API requests')
    expect(len(inits) == 1 and len(cleans) == 1 and not m.curl,
           f'two NetEase requests reuse one easy handle and clean it up at worker exit ({len(inits)}, {len(cleans)}, {len(m.curl)})')
    r1, r2 = NE_.api_take(m), NE_.api_take(m)
    expect(r1 is not None and r2 is not None and r1['code'] == NE_.NE_OK and r2['code'] == NE_.NE_OK,
           'both results remain available after worker exit')

    # A successful cover GET after an API POST on the same handle carries no stale POST body or header callback.
    m = NE_.api_m([prof])
    expect(NE_.s32(m.call(PSYMS['ne_api_account'], a0=1, count=2_000_000)) == NE_.NE_OK
           and m.call(PSYMS['ne_api_step'], count=50_000_000) == 1, 'a POST runs first')
    m.site.answers = [{'rc': 0, 'code': 200, 'body': b'\xff\xd8\xff\xe0' + b'x' * 32, 'ctype': 'image/jpeg',
                       'head': ['X-Test: 1']}]
    path = m.alloc(128)
    expect(NE_.s32(m.call(PSYMS['ne_cover_get'], a0=m.cstr('https://p1.music.126.net/reuse.jpg'), a1=0, a2=path, a3=128,
                          count=2_000_000)) == 0, 'the cover queues after the API POST')
    m.calls = []
    m.call(m.thread[0], a0=m.thread[1], count=1 << 30)
    cover_calls = list(m.calls)
    req = m.site.reqs[-1]
    expect(not [c for c in cover_calls if c[0] == 'curl_easy_init'],
           'a cover GET after an API POST reuses the pooled easy handle')
    expect(req['url'] == 'https://p1.music.126.net/reuse.jpg?param=250y250'
           and req['body'] is None and not any(h.lower().startswith(('cookie:', 'content-type:')) for h in req['headers']),
           f'a reused handle sends a clean cover GET with no stale body, Cookie or Content-Type ({req})')
    expect(m.read_cstr(path) in m.fs, f'the reused cover GET is stored on the card ({m.read_cstr(path)!r}, {list(m.fs)[:4]})')
    expect(any(c[0] == 'curl_easy_cleanup' for c in cover_calls) and not m.curl,
           'the cover worker drops the handle when its queue drains')

    # A failed perform drops its handle instead of pooling it; the next request starts fresh.
    m = NE_.api_m([{'rc': 6, 'code': 0}, prof])
    m.call(PSYMS['ne_api_account'], a0=1, count=2_000_000)
    m.calls = []
    expect(m.call(PSYMS['ne_api_step'], count=50_000_000) == 1 and len(m.site.reqs) == 1, 'a failed request runs')
    failed = list(m.calls)
    expect(any(c[0] == 'curl_easy_cleanup' for c in failed) and not m.curl,
           f'a failed NetEase request drops its easy handle ({failed[:6]})')
    failed_res = NE_.api_take(m)
    expect(failed_res is not None and failed_res['code'] == NE_.NE_ERR, 'the failed result is returned')
    m.call(PSYMS['ne_api_account'], a0=2, count=2_000_000)
    m.calls = []
    ran = m.call(PSYMS['ne_api_step'], count=50_000_000)
    did_init = any(c[0] == 'curl_easy_init' for c in m.calls)
    expect(ran == 1 and did_init, 'the next request after a failure starts a fresh easy handle')
    res = NE_.api_take(m)
    expect(res is not None and res['code'] == NE_.NE_OK, 'the retry succeeds')


def curl_owner_tests(ctx):
    """Pooled curl handles are dropped only by their owner; borrowing a handle transfers ownership on return."""
    expect = ctx.expect
    m = Machine()
    m.curl_site = lambda url, o: {'rc': 0, 'code': 200, 'body': b''}
    req = m.alloc(128)
    url = m.cstr('https://interface.music.163.com/api/nuser/account/get')

    def perform(owner):
        m.thread_id = owner
        m.u.mem_write(req, bytes(128))
        m.setword(req + 4, url)
        m.setword(req + 8, 0)
        m.setword(req + 96, 256)   # NET_KEEP
        m.calls = []
        rc = m.call(PSYMS['net_perform'], a0=req, count=20_000_000)
        return rc, list(m.calls)

    def drop(owner):
        m.thread_id = owner
        m.calls = []
        m.call(PSYMS['net_keep_drop'], count=2_000_000)
        return [c for c in m.calls if c[0] == 'curl_easy_cleanup']

    rc, calls = perform(10)
    handle = next(iter(m.curl), None)
    expect(rc == 0 and handle is not None and any(c[0] == 'curl_easy_init' for c in calls) and len(m.curl) == 1,
           f'owner 10 leaves a successful NET_KEEP handle pooled ({calls[:6]})')
    expect(not drop(20) and handle in m.curl,
           'owner 20 net_keep_drop leaves owner 10\'s idle handle pooled')
    rc, calls = perform(30)
    expect(rc == 0 and not any(c[0] == 'curl_easy_init' for c in calls) and any(c[0] == 'curl_perform' for c in calls) and handle in m.curl,
           f'owner 30 reuses the pooled handle without curl_easy_init ({calls[:6]})')
    expect(not drop(10) and handle in m.curl,
           'owner 10 net_keep_drop does not clean the handle returned to owner 30')
    rc, calls = perform(10)
    expect(rc == 0 and not any(c[0] == 'curl_easy_init' for c in calls) and handle in m.curl,
           'owner 10 borrows the returned handle without curl_easy_init')
    expect(not drop(30) and handle in m.curl,
           'owner 30 net_keep_drop does not clean the handle returned to owner 10')
    expect(drop(10) == [('curl_easy_cleanup', handle)] and not m.curl,
           'owner 10 exit finally drops the handle it owns')


def cover_gen_tests(ctx):
    """necover exposes a change version bumped by stored/removed covers for poll avoidance."""
    expect = ctx.expect
    NE_ = NE()
    expect('ne_cover_gen' in PSYMS, 'necover exports ne_cover_gen()')
    if 'ne_cover_gen' not in PSYMS:
        return
    m = NE_.api_m([{'rc': 0, 'code': 200, 'body': b'\xff\xd8\xff\xe0' + b'x' * 32, 'ctype': 'image/jpeg'}])
    g0 = m.call(PSYMS['ne_cover_gen'], count=1_000_000)
    path = m.alloc(128)
    u = 'https://p1.music.126.net/gen.jpg'
    expect(NE_.s32(m.call(PSYMS['ne_cover_get'], a0=m.cstr(u), a1=0, a2=path, a3=128, count=2_000_000)) == 0,
           'a cover queues')
    g1 = m.call(PSYMS['ne_cover_gen'], count=1_000_000)
    m.call(m.thread[0], a0=m.thread[1], count=1 << 30)
    g2 = m.call(PSYMS['ne_cover_gen'], count=1_000_000)
    expect(g2 != g1 and g2 != g0, f'storing a cover bumps the cover version ({g0}, {g1}, {g2})')
    cs = m.alloc(128)
    expect(NE_.s32(m.call(PSYMS['ne_cached_cover_get'], a0=m.cstr(u), a1=cs, a2=128, count=2_000_000)) == 0,
           'a cached cover queues')
    m.call(m.thread[0], a0=m.thread[1], count=1 << 30)
    g3 = m.call(PSYMS['ne_cover_gen'], count=1_000_000)
    m.call(PSYMS['ne_cached_cover_remove'], a0=m.cstr(u), count=2_000_000)
    g4 = m.call(PSYMS['ne_cover_gen'], count=1_000_000)
    expect(g3 != g2 and g4 != g3, f'cached cover store and removal bump the cover version ({g2}, {g3}, {g4})')


def cover_lock_tests(ctx):
    """The cover worker releases ne_cov_mu before card I/O: cancellation during temp fsync takes the queue lock without re-entry and the worker settles."""
    expect = ctx.expect
    NE_ = NE()
    jpeg = {'rc': 0, 'code': 200, 'body': b'\xff\xd8\xff\xe0' + b'l' * 96, 'ctype': 'image/jpeg'}
    m = NE_.api_m([jpeg])
    m.mutex_reentry = True
    ua, ub, uc = ('https://p1.music.126.net/lock-a.jpg', 'https://p1.music.126.net/lock-b.jpg',
                  'https://p1.music.126.net/lock-c.jpg')
    pa, pb, pc = m.alloc(128), m.alloc(128), m.alloc(128)
    ha = m.call(PSYMS['ne_cover_hash'], a0=m.cstr(ua), count=2_000_000)
    hb = m.call(PSYMS['ne_cover_hash'], a0=m.cstr(ub), count=2_000_000)
    ta = f'/mnt/mmc/.m1plus/ne-art/{ha:08x}-250.jpg'
    tb = f'/mnt/mmc/.m1plus/ne-art/{hb:08x}-250.jpg'
    expect(NE_.s32(m.call(PSYMS['ne_cover_get'], a0=m.cstr(ua), a1=0, a2=pa, a3=128, count=2_000_000)) == 0
           and NE_.s32(m.call(PSYMS['ne_cover_get'], a0=m.cstr(ub), a1=0, a2=pb, a3=128, count=2_000_000)) == 0
           and m.thread is not None, 'a normal cover and the one behind it queue for the card I/O lock test')
    fired = []

    def cancel_during_fsync(p):
        if p == ta + '.tmp' and not fired:
            fired.append(p)
            m.nested(PSYMS['ne_cover_cancel_queued'])

    m.on_fsync = cancel_during_fsync
    worker = m.thread
    done = m.call(worker[0], a0=worker[1], count=1 << 30)
    m.on_fsync = None
    hits = list(m.mutex_reentries)
    expect(fired == [ta + '.tmp'], f'ne_cover_cancel_queued runs during the cover temp fsync ({fired})')
    expect(not hits, f'cancel during temp fsync does not re-enter the held queue mutex ({[hex(a) for a in hits]})')
    expect(done == 0 and m.fs.get(ta) == jpeg['body'] and tb not in m.fs and len(m.site.reqs) == 1,
           f'the in-flight cover commits atomically, queued work is canceled, and the worker returns ({done}, {len(m.site.reqs)})')
    m.calls = []
    expect(NE_.s32(m.call(PSYMS['ne_cover_get'], a0=m.cstr(uc), a1=0, a2=pc, a3=128, count=2_000_000)) == 0
           and ('pthread_create',) in m.calls and m.thread is not None,
           'the canceled worker settles and the next cover starts a fresh worker')
    worker = m.thread
    m.call(worker[0], a0=worker[1], count=1 << 30)
    expect(m.read_cstr(pc) in m.fs and len(m.site.reqs) == 2, 'the cover after the canceled worker stores normally')

    # cached removal arriving while the worker is storing must still unlink the committed cached cover
    jpeg = {'rc': 0, 'code': 200, 'body': b'\xff\xd8\xff\xe0' + b'r' * 96, 'ctype': 'image/jpeg'}
    m = NE_.api_m([jpeg])
    m.mutex_reentry = True
    uc = 'https://p1.music.126.net/lock-cached-remove.jpg'
    pc = m.alloc(128)
    hc = m.call(PSYMS['ne_cover_hash'], a0=m.cstr(uc), count=2_000_000)
    tc = f'/mnt/mmc/.m1plus/ne-cache-art/{hc:08x}.jpg'
    url_arg = m.cstr(uc)
    g0 = m.call(PSYMS['ne_cover_gen'], count=1_000_000)
    expect(NE_.s32(m.call(PSYMS['ne_cached_cover_get'], a0=m.cstr(uc), a1=pc, a2=128, count=2_000_000)) == 0
           and m.thread is not None, 'a cached cover queues for the removal interleaving test')
    removed = []

    def remove_after_unlock():
        if removed or not m.site.reqs or m._mutex_held:
            return
        removed.append(m.nested(PSYMS['ne_cover_gen']))
        m.nested(PSYMS['ne_cached_cover_remove'], url_arg)

    m.on_unlock = remove_after_unlock
    worker = m.thread
    done = m.call(worker[0], a0=worker[1], count=1 << 30)
    m.on_unlock = None
    g1 = m.call(PSYMS['ne_cover_gen'], count=1_000_000)
    expect(len(removed) == 1 and done == 0 and tc not in m.fs and len(m.site.reqs) == 1 and not m.mutex_reentries
           and removed[0] != g0 and g1 != removed[0],
           f'cached removal racing with store cancels and unlinks the committed cover without deadlock or backoff '
           f'(removed={removed}, g0={g0}, g1={g1}, file={tc in m.fs}, reentries={m.mutex_reentries})')

    # cached removal releases the queue mutex before the card unlink
    m.fs[tc] = b'old'
    m.calls = []
    m.call(PSYMS['ne_cached_cover_remove'], a0=url_arg, count=2_000_000)
    seq = [c[0] for c in m.calls if c[0] in ('lock', 'unlock', 'unlink')]
    expect(seq == ['lock', 'unlock', 'lock', 'unlink', 'unlock'],
           f'cached removal releases the queue mutex before the card unlink ({seq})')

    # cancellation during a failed store does not leave failure backoff behind
    m = NE_.api_m([jpeg])
    uf = 'https://p1.music.126.net/lock-failed-store.jpg'
    pf = m.alloc(128)
    hf = m.call(PSYMS['ne_cover_hash'], a0=m.cstr(uf), count=2_000_000)
    tf = f'/mnt/mmc/.m1plus/ne-art/{hf:08x}-250.jpg'
    expect(NE_.s32(m.call(PSYMS['ne_cover_get'], a0=m.cstr(uf), a1=0, a2=pf, a3=128, count=2_000_000)) == 0
           and m.thread is not None, 'a normal cover queues for the failed-store cancellation test')
    failed = []

    def cancel_failed_fsync(p):
        if p == tf + '.tmp' and not failed:
            failed.append(p)
            m.fail.add(('fsync', p))
            m.nested(PSYMS['ne_cover_cancel_queued'])

    m.on_fsync = cancel_failed_fsync
    worker = m.thread
    done = m.call(worker[0], a0=worker[1], count=1 << 30)
    m.on_fsync = None
    expect(failed == [tf + '.tmp'] and done == 0 and tf not in m.fs
           and NE_.s32(m.call(PSYMS['ne_cover_get'], a0=m.cstr(uf), a1=0, a2=pf, a3=128, count=2_000_000)) == 0,
           'cancellation during a failed store does not enter failure backoff')
    m.fail.discard(('fsync', tf + '.tmp'))
    worker = m.thread
    m.call(worker[0], a0=worker[1], count=1 << 30)
    expect(tf in m.fs, 'the canceled failed cover can be fetched again')


def cover_poll_tests(ctx):
    """LVGL Now Playing polls a NetEase cover only when missing or its version/token changes."""
    expect = ctx.expect
    L = LV()
    m = L.LVN()
    m.install_libcstl()
    m.album()
    m.tap_at(120, L.NP_ROW)
    m.settle()
    m.reports(1)
    m.tick(80)
    m.settle()
    rec = m.deques[m.word(pod.DATA['PLAY_QUEUE'][0])][m.play_pos]
    m.setword(rec + O['REC_ID'], 0x60000440)
    state = {'gen': 1, 'ver': 7, 'path_addr': 0, 'mb': 0, 'now_calls': 0, 'ver_calls': 0}
    cvp = '/mnt/mmc/.m1plus/ne-cache-art/abc00440.jpg'
    img = (L.W // 2, L.W // 2, bytes((200, 30, 30, 255)) * ((L.W // 2) ** 2))
    iso = _iso(m)
    iso.add('ne_rec_ours', lambda mm, a0, a1, a2, a3: int(bool(a0) and mm.word(a0 + O['REC_ID']) == 0x60000440))
    iso.add('ne_rec_cover', lambda mm, a0, a1, a2, a3: -1)
    iso.add('ne_rec_thumb', lambda mm, a0, a1, a2, a3: -1)
    iso.add('ne_likes_ready', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ne_likes_sync', lambda mm, a0, a1, a2, a3: 1 if state['mb'] else 0)
    iso.add('ne_likes_gen', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ne_rec_liked', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_rec_size', lambda mm, a0, a1, a2, a3: 1000)
    iso.add('ne_rec_song_id', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_rec_level', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_cover_gen', lambda mm, a0, a1, a2, a3: state['gen'])
    iso.add('ne_rec_cover_ver', lambda mm, a0, a1, a2, a3: (state.__setitem__('ver_calls', state['ver_calls'] + 1), state['ver'])[1])

    def now_cover(mm, a0, a1, a2, a3):
        state['now_calls'] += 1
        return state['path_addr']

    iso.add('ne_now_cover', now_cover)
    # The cover begins missing; a few looks keep checking it while it is not ready.
    for _ in range(4):
        m.tick(1, us=250000)
    m.settle()
    expect(state['now_calls'] > 0 and m.px(160, 200) != 0xff141e28,
           f'a missing NetEase cover is polled until it lands ({state["now_calls"]})')
    # It lands: one look resolves the path/signature, then resting looks skip the poll and file stat/open.
    m.fs[cvp] = b'\xff\xd8\xff\xe0' + b'c' * 64
    m.present.add(cvp)
    m.images['file://' + cvp] = img
    state['path_addr'] = m.cstr(cvp)
    state['gen'] += 1
    calls0 = state['now_calls']
    m.tick(1, us=250000)
    m.settle()
    expect(state['now_calls'] == calls0 + 1,
           f'a landed cover is resolved once ({state["now_calls"] - calls0})')
    # A decode of the cover colour proves the image went through; allow the fade to settle.
    for _ in range(10):
        m.tick(1, us=100000)
    m.settle()
    state['now_calls'] = 0
    m.calls = []
    for _ in range(8):
        m.tick(1, us=250000)
    m.settle()
    file_ops = [c for c in m.calls if c[0] in ('access', 'fopen', '__xstat') and len(c) > 1 and c[1] == cvp]
    expect(state['now_calls'] == 0 and not file_ops,
           f'steady cover looks do not poll ne_now_cover or stat/open the cover ({state["now_calls"]}, {file_ops[:3]})')
    # A cover/queue generation change rechecks once.
    state['gen'] += 1
    m.tick(1, us=250000)
    expect(state['now_calls'] == 1, f'a cover generation change rechecks the cover ({state["now_calls"]})')
    # A path/token change (for example a slot becoming cached) rechecks and updates.
    cvp2 = '/mnt/mmc/.m1plus/ne-cache-art/def00440.jpg'
    m.fs[cvp2] = b'\xff\xd8\xff\xe0' + b'd' * 64
    m.present.add(cvp2)
    m.images['file://' + cvp2] = (L.W // 2, L.W // 2, bytes((30, 200, 30, 255)) * ((L.W // 2) ** 2))
    state['path_addr'] = m.cstr(cvp2)
    state['ver'] += 1
    m.tick(1, us=250000)
    expect(state['now_calls'] == 2, f'a record cover token change rechecks the cover ({state["now_calls"]})')
    # Changing track resets the cache and rechecks even with the same generation/token.
    m.setword(rec + O['REC_PATH'], m.cstr('https://m7.music.126.net/neww.json'))
    m.play([rec], 0)
    m.settle()
    expect(state['now_calls'] == 3, f'a track change rechecks the cover ({state["now_calls"]})')
    m.destroy()


def timer_tests(ctx):
    """Export/download/browse/login/LVGL timers slow when hidden/dark and resync on foreground."""
    expect = ctx.expect
    NE_ = NE()
    L = LV()
    LNE_ = LNE()

    # LVGL idle dark timer is 4 s rather than 250 ms; foreground restores the fast tick.
    m = L.LVM(); assert m.open() == 0
    m.settle()
    m.screen(False); m.tick()
    expect(m.timers[-1][1] == 4000, f'LVGL idle dark timer slows to 4 s ({m.timers[-1][1]})')
    m.screen(True); m.top_main = L.WIN
    m.tick()
    expect(m.timers[-1][1] in (8, 20), f'LVGL lit tick restores the fast timer ({m.timers[-1][1]})')
    m.destroy()

    # Export: 50 ms while its LVGL page is visible/lit; 1 s dark/hidden; wake steps and retimes immediately.
    m = LNE_.LVNeMachine(answers=LNE_.route({}), logged=False)
    NE_._cache_file(m, '9001', 'flac', b'fLaC' + b'a' * 40)
    NE_._cache_index(m, [{'id': '9001', 'title': 'Export Timer', 'sub': 'A', 'album': 'B', 'size': 44, 'dur': 1000,
                          'last': 1, 'saved': 1, 'type': 'flac'}])
    assert m.open() == 0; m.settle()
    ptrs = m.alloc(8); m.setword(ptrs, m.cstr('9001'))
    expect(NE_.s32(m.call(PSYMS['ne_export_arm'], a0=ptrs, a1=1, count=20_000_000)) == 1, 'export arms')
    before = len(m.timers)
    m.calls = []
    expect(NE_.s32(m.call(PSYMS['ne_export_begin'], a0=m.cstr('/mnt/mmc/Music'), count=20_000_000)) == 1,
           'export begins')
    new = m.timers[before:]
    expect(new and new[0][1] == 50, f'export starts at 50 ms while the LVGL page is visible and lit ({new[:1]})')
    ecb = new[0][0]
    m.screen(0); m.calls = []
    m.call(ecb, a0=0, count=120_000_000)
    expect(any((c[0] == 'timer_modify' and c[2] == 1000) or (c[0] == 'timer_add' and c[2] == 1000) for c in m.calls),
           'a dark export tick slows the export timer to 1 s')
    m.call(PSYMS['lvh_on_dark'], count=L.BIG)
    m.screen(1); m.calls = []
    m.call(PSYMS['lvh_on_wake'], count=L.BIG); m.tick(); expect_calls = list(m.calls)
    expect(any(c[0] == 'timer_modify' and c[2] == 50 for c in expect_calls),
           f'waking the LVGL page steps the export and restores 50 ms ({[c for c in expect_calls if c[0].startswith("timer")]})')
    m.calls = []
    m.top_main = 0x20001000
    m.call(ecb, a0=0, count=120_000_000)
    expect(any(c[0] in ('timer_modify', 'timer_add') and c[2] == 1000 for c in m.calls),
           f'hiding the NetEase page slows an active export to 1 s ({[c for c in m.calls if c[0].startswith("timer")]})')
    m.top_main = L.WIN; m.call(PSYMS['lvh_on_dark'], count=L.BIG); m.calls = []
    m.call(PSYMS['lvh_on_wake'], count=L.BIG); m.tick()
    expect(any(c[0] in ('timer_modify', 'timer_add') and c[2] == 50 for c in m.calls),
           f'foregrounding the NetEase page restores the 50 ms export timer ({[c for c in m.calls if c[0].startswith("timer")]})')
    m.call(PSYMS['ne_export_cancel'], count=2_000_000)
    if m.call(PSYMS['ne_export_active'], count=1_000_000):
        m.call(PSYMS['ne_export_close'], count=2_000_000)
    m.destroy()

    # Download: 250 ms while the LVGL page is visible/lit; 1 s hidden/dark; waking retimes.
    m = LNE_.LVNeMachine(answers=LNE_.route({}), logged=False)
    NE_._cache_index(m, [])
    m.free_mb = 1024
    assert m.open() == 0; m.settle()
    rows = NE_._rows_buf(m, NE_._specs([9002]))
    before = len(m.timers)
    m.calls = []
    expect(NE_.s32(m.call(PSYMS['ne_dl_add'], a0=rows, a1=1, count=10_000_000)) == 1, 'a download queues')
    new = m.timers[before:]
    expect(new and new[0][1] == 250, f'download timer is 250 ms while the LVGL page is visible and lit ({new[:1]})')
    m.screen(0); m.calls = []
    m.call(PSYMS['ne_dl_step'], a0=1000, count=80_000_000)
    expect(any(c[0] == 'timer_modify' and c[2] == 1000 for c in m.calls),
           'a dark download step slows the timer to 1 s')
    m.call(PSYMS['lvh_on_dark'], count=L.BIG)
    m.screen(1); m.calls = []
    m.call(PSYMS['lvh_on_wake'], count=L.BIG); m.tick()
    expect(any(c[0] in ('timer_modify', 'timer_add') and c[2] == 250 for c in m.calls),
           f'waking to the NetEase page retimes the download timer to 250 ms ({[c for c in m.calls if c[0].startswith("timer")]})')
    m.call(PSYMS['ne_dl_clear'], count=10_000_000)
    m.destroy()

    # The LVGL sign-in page slows its host timer on the dark screen and restores it on wake.
    m = LNE_.LVLoginMachine(answers=LNE_.login_route({}), logged=False)
    expect(m.login_open() == 0, 'LVGL sign-in page opens for the timer check')
    m.settle()
    m.screen(0); m.calls = []
    m.tick()
    expect(any(c[0] == 'timer_modify' and c[2] == 1000 for c in m.calls), 'dark sign-in timer is 1 s')
    m.screen(1); m.calls = []
    m.call(PSYMS['lvh_on_wake'], count=L.BIG)
    expect(any(c[0] in ('timer_modify', 'timer_add') and c[2] in (8, 20) for c in m.calls),
           'waking the sign-in page restores the fast LVGL timer immediately')
    m.destroy()

    # An active NetEase playback timer slowed by the dark screen returns to its 500 ms cadence on wake,
    # from the LVGL NetEase page wake and the sign-in page foreground.
    m = LNE_.LVNeMachine(answers=LNE_.route({}), logged=False)
    NE_._cache_file(m, '9101', 'flac', b'fLaC' + b'p' * 40)
    NE_._cache_index(m, [{'id': '9101', 'title': 'Wake Timer', 'sub': 'A', 'album': 'B', 'size': 44, 'dur': 1000,
                          'last': 1, 'saved': 1, 'type': 'flac'}])
    m.wifi = -1
    assert m.open() == 0; m.settle()
    rows = NE_._rows_buf(m, NE_._specs([9101]))
    expect(NE_.s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=1, a2=0, a3=0, count=20_000_000)) == 0
           and m.played is not None, 'cached playback starts on the LVGL NetEase page')
    m.play(m.played[0], 0); m.play_status = 2
    now0 = m.us // 1000 - L.UI_START
    m.call(PSYMS['ne_play_step'], a0=now0, count=80_000_000)
    m.screen(0); m.calls = []
    m.call(PSYMS['ne_play_step'], a0=now0 + 100, count=80_000_000)
    expect(any(c[0] == 'timer_modify' and c[2] == 5000 for c in m.calls),
           'dark screen slows the active playback timer to 5 s')
    m.call(PSYMS['lvh_on_dark'], count=L.BIG)
    m.screen(1); m.calls = []
    m.call(PSYMS['lvh_on_wake'], count=L.BIG)
    expect(any(c[0] == 'timer_modify' and c[2] == 500 for c in m.calls),
           'waking the LVGL NetEase page restores the 500 ms playback timer immediately')
    m.screen(0); m.calls = []
    m.call(PSYMS['ne_play_step'], a0=now0 + 200, count=80_000_000)
    expect(any(c[0] == 'timer_modify' and c[2] == 5000 for c in m.calls),
           f'dark screen slows the playback timer again before the foreground check ({[c for c in m.calls if c[0].startswith("timer")]})')
    m.call(PSYMS['lvh_on_dark'], count=L.BIG)
    m.screen(1); m.calls = []
    m.call(PSYMS['lvh_on_wake'], count=L.BIG); seen = list(m.calls); m.tick(); seen += list(m.calls)
    expect(any(c[0] in ('timer_modify', 'timer_add') and c[2] == 500 for c in seen),
           f'foregrounding the LVGL NetEase page restores the 500 ms playback timer immediately ({[c for c in seen if c[0].startswith("timer")]})')
    m.call(PSYMS['ne_play_stop'], count=2_000_000)
    m.destroy()

    lm = LNE_.LVLoginMachine(answers=LNE_.login_route({}), logged=False)
    NE_._cache_file(lm, '9102', 'flac', b'fLaC' + b'q' * 40)
    NE_._cache_index(lm, [{'id': '9102', 'title': 'Wake Login', 'sub': 'A', 'album': 'B', 'size': 44, 'dur': 1000,
                           'last': 1, 'saved': 1, 'type': 'flac'}])
    lm.wifi = -1
    rows = NE_._rows_buf(lm, NE_._specs([9102]))
    expect(NE_.s32(lm.call(PSYMS['ne_play_start'], a0=rows, a1=1, a2=0, a3=0, count=20_000_000)) == 0
           and lm.played is not None, 'cached playback starts behind the sign-in page')
    lm.play(lm.played[0], 0); lm.play_status = 2
    expect(lm.login_open() == 0, 'LVGL sign-in page opens for the playback wake check')
    lm.settle()
    lm.call(PSYMS['ne_play_step'], a0=1000, count=80_000_000)
    lm.screen(0); lm.calls = []
    lm.call(PSYMS['ne_play_step'], a0=1100, count=80_000_000)
    expect(any(c[0] == 'timer_modify' and c[2] == 5000 for c in lm.calls),
           'dark screen slows the sign-in playback timer to 5 s')
    lm.call(PSYMS['lvh_on_dark'], count=L.BIG)
    lm.screen(1); lm.calls = []
    lm.call(PSYMS['lvh_on_wake'], count=L.BIG)
    seen = list(lm.calls); lm.tick(); seen += list(lm.calls)
    expect(any(c[0] in ('timer_modify', 'timer_add') and c[2] == 500 for c in seen),
           f'waking the sign-in page restores the 500 ms playback timer immediately ({[c for c in seen if c[0].startswith("timer")]})')
    lm.screen(0); lm.calls = []
    lm.call(PSYMS['ne_play_step'], a0=1200, count=80_000_000)
    expect(any(c[0] == 'timer_modify' and c[2] == 5000 for c in lm.calls),
           'dark screen slows the sign-in playback timer again before the wake check')
    lm.call(PSYMS['lvh_on_dark'], count=L.BIG)
    lm.screen(1); lm.calls = []
    lm.call(PSYMS['lvh_on_wake'], count=L.BIG)
    seen = list(lm.calls); lm.tick(); seen += list(lm.calls)
    expect(any(c[0] in ('timer_modify', 'timer_add') and c[2] == 500 for c in seen),
           'LVGL wake on the sign-in page restores the 500 ms playback timer')
    lm.call(PSYMS['ne_play_stop'], count=2_000_000)
    lm.destroy()

    class LVWake(L.LVM, NE_.PlayMachine):
        info = dict(br=912000, rate=44100, fmt='FLAC', bits=16)

        def _hook(self, u, address, size, _):
            if address == pod.FUNCTIONS['mclGetInfo'][2]:
                a0 = u.reg_read(MC.UC_MIPS_REG_A0)
                i = self.info
                self.u.mem_write(a0, struct.pack('<iiii32si', i['br'], i['rate'], 0, 0, i['fmt'].encode(), i['bits']))
                u.reg_write(MC.UC_MIPS_REG_V0, 1); u.reg_write(MC.UC_MIPS_REG_PC, u.reg_read(MC.UC_MIPS_REG_RA)); return
            return super()._hook(u, address, size, _)
    m = LVWake()
    m.install_libcstl()
    m.site = NE_.ApiSite(m, [])
    m.curl_site = m.site
    if 'ne_lyric_step' in PSYMS: m.handlers[PSYMS['ne_lyric_step']] = 'ne_lyric_step'
    if 'ne_api_scrobble' in PSYMS: m.handlers[PSYMS['ne_api_scrobble']] = 'ne_api_scrobble'
    NE_._cache_file(m, '9103', 'flac', b'fLaC' + b'r' * 40)
    NE_._cache_index(m, [{'id': '9103', 'title': 'Wake LVGL', 'sub': 'A', 'album': 'B', 'size': 44, 'dur': 1000,
                          'last': 1, 'saved': 1, 'type': 'flac'}])
    m.wifi = -1
    expect(m.open() == 0, 'LVGL page opens for the playback wake check')
    m.settle()
    rows = NE_._rows_buf(m, NE_._specs([9103]))
    expect(NE_.s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=1, a2=0, a3=0, count=20_000_000)) == 0
           and m.played is not None, 'cached playback starts behind LVGL')
    m.play(m.played[0], 0); m.play_status = 2
    now = m.us // 1000 - L.UI_START
    m.call(PSYMS['ne_play_step'], a0=now, count=80_000_000)
    m.screen(0); m.calls = []
    m.call(PSYMS['ne_play_step'], a0=now + 100, count=80_000_000)
    expect(any(c[0] == 'timer_modify' and c[2] == 5000 for c in m.calls),
           'dark screen slows the LVGL playback timer to 5 s')
    m.tick()
    m.screen(1); m.calls = []
    m.call(PSYMS['lvh_on_wake'], count=L.BIG)
    expect(any(c[0] == 'timer_modify' and c[2] == 500 for c in m.calls),
           'LVGL wake restores the 500 ms playback timer immediately')
    # bp_light_on calls the wake snap before backlight_status is lit: the next lit tick still retimes playback.
    m.screen(0); m.calls = []
    m.call(PSYMS['ne_play_step'], a0=now + 200, count=80_000_000)
    expect(any(c[0] == 'timer_modify' and c[2] == 5000 for c in m.calls),
           'dark screen slows the LVGL playback timer before the early wake check')
    m.tick(); m.calls = []
    m.call(PSYMS['lvh_on_wake'], count=L.BIG)
    m.screen(1); m.calls = []
    m.tick()
    expect(any(c[0] == 'timer_modify' and c[2] == 500 for c in m.calls),
           'the first lit LVGL tick retimes playback after an early wake snap')

    # A failed lvh_retime keeps the real period so the next tick retries 4 s.
    m = L.LVM(); assert m.open() == 0
    m.settle()
    m.timer_modify_fail = True
    m.screen(False); m.calls = []
    m.tick()
    expect(any(c[0] == 'timer_modify' and c[2] == 4000 for c in m.calls),
           'dark LVGL idle tick attempts to slow the timer to 4 s')
    m.timer_modify_fail = False; m.calls = []
    m.tick()
    expect(any(c[0] == 'timer_modify' and c[2] == 4000 for c in m.calls),
           'a failed LVGL timer_modify is retried on the next tick')
    m.destroy()


def cache_mode_tests(ctx):
    """ne_cache_mode() caches the setting file in memory; ne_cache_set updates it only on success."""
    expect = ctx.expect
    NE_ = NE()
    m = NE_._ne_cache_m()
    m.calls = []
    expect(NE_.s32(m.call(PSYMS['ne_cache_mode'], count=1_000_000)) == 1, 'default cache mode is While Playing')
    opens = [c for c in m.calls if c[0] == 'open' and len(c) > 1 and c[1] == NE_.NE_CACHE_SET]
    expect(len(opens) <= 1, f'the first read opens the cache setting at most once ({opens})')
    m.calls = []
    for _ in range(5):
        expect(NE_.s32(m.call(PSYMS['ne_cache_mode'], count=1_000_000)) == 1, 'repeated mode reads stay While Playing')
    expect(not [c for c in m.calls if c[0] in ('open', 'access') and len(c) > 1 and c[1] == NE_.NE_CACHE_SET],
           'repeated ne_cache_mode calls do not reopen the setting file')
    m.fs[NE_.NE_CACHE_SET] = b'0\n'
    expect(NE_.s32(m.call(PSYMS['ne_cache_mode'], count=1_000_000)) == 1,
           'the cached value ignores an external file edit until the setting is saved again')
    expect(NE_.s32(m.call(PSYMS['ne_cache_set'], a0=0, count=2_000_000)) == 0, 'switching cache Off saves')
    m.calls = []
    expect(NE_.s32(m.call(PSYMS['ne_cache_mode'], count=1_000_000)) == 0
           and not [c for c in m.calls if c[0] in ('open', 'access') and len(c) > 1 and c[1] == NE_.NE_CACHE_SET],
           'a successful save updates the memory cache without rereading the file')
    m.fail.add(('write', NE_.NE_CACHE_SET + '.tmp'))
    expect(NE_.s32(m.call(PSYMS['ne_cache_set'], a0=1, count=2_000_000)) == -1
           and NE_.s32(m.call(PSYMS['ne_cache_mode'], count=1_000_000)) == 0,
           'a failed save keeps the previous cached mode')
    m.fail.discard(('write', NE_.NE_CACHE_SET + '.tmp'))
    m2 = NE_._ne_cache_m()
    m2.fs[NE_.NE_CACHE_SET] = b'0\n'
    expect(NE_.s32(m2.call(PSYMS['ne_cache_mode'], count=1_000_000)) == 0, 'a fresh start reads the saved Off mode')
    m3 = NE_._ne_cache_m()
    m3.fs[NE_.NE_CACHE_SET] = b'2\n'
    expect(NE_.s32(m3.call(PSYMS['ne_cache_mode'], count=1_000_000)) == 1, 'a fresh start reads legacy mode 2 as While Playing')


def queue_likes_tests(ctx):
    """Queue live-index scans skip unchanged ticks; loaded likes reads avoid page-tick locks/time."""
    expect = ctx.expect
    NE_ = NE()
    sheets = NE_._specs([1000, 1001, 1002, 1003, 1004, 1005, 1006, 1007])
    m = NE_.play_m([NE_._url_answer([str(1000 + i) for i in range(8)])])
    rows = NE_._rows_buf(m, sheets)
    expect(NE_.s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=8, a2=0, a3=0, count=20_000_000)) == 0
           and NE_._prep_run(m, 1000) and m.played is not None, 'an 8-song session starts')
    recs = m.played[0]
    m.play(recs, 0); m.play_status = 2
    q = m.word(pod.DATA['PLAY_QUEUE'][0])
    m.call(PSYMS['ne_play_step'], a0=1000, count=80_000_000)
    first = m.deque_reads.get(q, 0)
    m.deque_reads[q] = 0
    m.call(PSYMS['ne_play_step'], a0=1100, count=80_000_000)
    delta = m.deque_reads.get(q, 0)
    expect(first - delta >= len(recs),
           f'an unchanged queue tick does not rescan all slots ({first}, {delta})')
    m.play_pos = 1
    m.deque_reads[q] = 0
    m.call(PSYMS['ne_play_step'], a0=1200, count=80_000_000)
    expect(m.deque_reads.get(q, 0) >= delta + len(recs) - 1,
           f'a play-position change rebuilds the live-index map ({m.deque_reads.get(q, 0)} vs {delta})')
    # Length change (append a record) also rebuilds.
    m.deques[q].append(recs[0])
    m.play_pos = 0
    m.deque_reads[q] = 0
    m.call(PSYMS['ne_play_step'], a0=1300, count=80_000_000)
    expect(m.deque_reads.get(q, 0) >= delta + len(recs) + 1,
           f'a queue length change rebuilds the live-index map ({m.deque_reads.get(q, 0)} vs {delta})')

    # Loaded likes set: repeated UI-thread need calls take no mutex or time read.
    JAR = 'MUSIC_U=token; __csrf=csrf'
    m = NE_.api_m([NE_._body({'code': 200, 'ids': [1001]})], jar=JAR)
    m.call(PSYMS['ne_likes_need'], a0=m.cstr('42'), count=5_000_000)
    m.call(PSYMS['ne_api_step'], count=100_000_000)
    m.call(PSYMS['ne_play_step'], a0=1000, count=80_000_000)
    expect(m.call(PSYMS['ne_likes_ready'], count=1_000_000) == 1, 'likes are loaded')
    m.calls = []
    reads0 = getattr(m, 'time_reads', 0)
    for _ in range(6):
        m.call(PSYMS['ne_likes_need'], a0=m.cstr('42'), count=5_000_000)
    expect(not [c for c in m.calls if c[0] in ('lock', 'unlock')],
           f'loaded likes need calls take no payload mutex ({[c for c in m.calls if c[0] in ("lock", "unlock")][:2]})')
    expect(getattr(m, 'time_reads', 0) == reads0,
           f'loaded likes need calls read no clock ({getattr(m, "time_reads", 0) - reads0})')
    expect('ne_likes_need_at' in PSYMS, 'neplay exports ne_likes_need_at for page ticks with an existing clock')
    if 'ne_likes_need_at' in PSYMS:
        m.calls = []
        reads0 = getattr(m, 'time_reads', 0)
        for _ in range(6):
            m.call(PSYMS['ne_likes_need_at'], a0=m.cstr('42'), a1=1000, count=5_000_000)
        expect(not [c for c in m.calls if c[0] in ('lock', 'unlock')]
               and getattr(m, 'time_reads', 0) == reads0,
               'ne_likes_need_at takes no mutex and reads no clock on a loaded set')


def io_tests(ctx):
    """Cover reuse copies in small chunks; cache/list index debounce saves less often."""
    expect = ctx.expect
    NE_ = NE()
    # Cover reuse: a small existing general cover seeds the cached cover without a 2 MiB read buffer.
    m = NE_.api_m([])
    u = 'https://p1.music.126.net/stream-reuse.jpg'
    h = m.call(PSYMS['ne_cover_hash'], a0=m.cstr(u), count=2_000_000)
    src = f'/mnt/mmc/.m1plus/ne-art/{h:08x}-500.jpg'
    dst = f'/mnt/mmc/.m1plus/ne-cache-art/{h:08x}.jpg'
    data = b'\xff\xd8\xff\xe0' + bytes(range(256)) * 512
    m.fs[src] = data; m.present.add(src)
    m.calls = []
    p = m.alloc(128)
    expect(NE_.s32(m.call(PSYMS['ne_cached_cover_get'], a0=m.cstr(u), a1=p, a2=128, count=5_000_000)) == 1
           and m.read_cstr(p) == dst and m.fs.get(dst) == data and m.fs.get(src) == data,
           'an existing general 500 px cover seeds the cached cover')
    big = [c for c in m.calls if c[0] == 'calloc' and c[1] >= (1 << 20)]
    expect(not big, f'cover reuse does not allocate a 2 MiB read buffer ({big[:2]})')


def run(ctx):
    curl_tests(ctx)
    curl_owner_tests(ctx)
    cover_gen_tests(ctx)
    cover_lock_tests(ctx)
    cover_poll_tests(ctx)
    timer_tests(ctx)
    cache_mode_tests(ctx)
    queue_likes_tests(ctx)
    io_tests(ctx)


SECTIONS = [curl_tests, curl_owner_tests, cover_gen_tests, cover_lock_tests, cover_poll_tests, timer_tests, cache_mode_tests, queue_likes_tests, io_tests]
