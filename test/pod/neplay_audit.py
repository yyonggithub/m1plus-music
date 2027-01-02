"""Second-batch NetEase audit fixes for playback, queue, lyrics, likes and shared playback UI:
prefetch windows/timing, current-row URL replacement, offline Hook 51 feedback, error mapping,
lyric state/timeout/retry UI, stream-tap sync/backoff, playback likes loading and Queue lookup."""
import json
import struct
import urllib.parse
from harness import *   # noqa: F401,F403  (test/patch.py initialises the harness before loading a module)
import pod

CA = '/etc/m1plus-cacert.pem'
NE_COOKIE = '/mnt/mmc/.m1plus/netease-cookie'
NE_OWNER = '/mnt/mmc/.m1plus/ne-lists/owner'
NE_AUDIO_DIR = '/mnt/mmc/.m1plus/ne-audio'
NE_AUDIO_INDEX = NE_AUDIO_DIR + '/index'
NE_CACHE_SET = '/mnt/data/m1plus/netease-cache'
NE_STREAM_CTL = '/tmp/m1plus-stream-cache'
NE_STREAM_DIR = '/mnt/mmc/.m1plus/ne-stream'
RES_SIZE = 284 + 1100 + 668
ROW_SIZE, URL_SIZE, MINFO_SIZE = 692, 588, 284


def s32(v):
    return v - (1 << 32) if v & 0x80000000 else v


class ApiSite:
    def __init__(self, m, answers=None):
        self.m, self.reqs = m, []
        self.answers = list(answers) if answers is not None else None

    def __call__(self, url, o):
        m = self.m
        body = bytes(m.u.mem_read(o[10015], o[60])) if o.get(10015) else None
        heads, p = [], o.get(10023, 0)
        while p:
            heads.append(m.read_cstr(m.word(p))); p = m.word(p + 4)
        form = urllib.parse.parse_qsl(body.decode('ascii'), keep_blank_values=True, strict_parsing=True) if body is not None and 'Content-Type: application/x-www-form-urlencoded' in heads else None
        req = {'url': url, 'o': dict(o), 'body': body, 'headers': heads, 'form': form}
        self.reqs.append(req)
        if self.answers is None: return {'rc': 0, 'code': 200, 'body': b'{"code":200}'}
        if len(self.answers) == 1: ans = self.answers[0]
        else: ans = self.answers.pop(0)
        return ans(req) if callable(ans) else ans


def api_m(answers=None, jar=None, cls=Machine):
    m = cls()
    m.wall = 1800000000
    m.present.add(CA)
    m.fs['/dev/urandom'] = bytes(range(128))
    if jar is not None: m.fs[NE_COOKIE] = jar.encode() if isinstance(jar, str) else jar
    m.site = ApiSite(m, answers); m.curl_site = m.site
    return m


class PlayMachine(ListMachine):
    lyrics = False
    ptype = 0

    def _hook(self, u, address, size, _):
        name = self.handlers.get(address, '')
        if name == 'ne_lyric_step' and not self.lyrics:
            u.reg_write(UC_MIPS_REG_V0, 0); u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA)); return
        if name == 'ne_api_scrobble':
            u.reg_write(UC_MIPS_REG_V0, 2); u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA)); return
        if name == 'rd_running':
            self.calls.append(('rd_running',))
            u.reg_write(UC_MIPS_REG_V0, getattr(self, 'radio', 0) & 0xffffffff); u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA)); return
        if name == 'mclGetPlayType':
            self.calls.append(('mclGetPlayType',))
            u.reg_write(UC_MIPS_REG_V0, getattr(self, 'ptype', 0) & 0xffffffff); u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA)); return
        if name == '_deque_push_back':
            a0, a1 = u.reg_read(UC_MIPS_REG_A0), u.reg_read(UC_MIPS_REG_A1)
            rec = bytearray(bytes(u.mem_read(a1, 0x58)))
            for off in range(4, 0x30, 4):
                p = struct.unpack_from('<I', rec, off)[0]
                if p:
                    s = self.read_cstr(p).encode('latin-1'); a = self.malloc(len(s) + 1)
                    u.mem_write(a, s + b'\0'); struct.pack_into('<I', rec, off, a)
            c = self.malloc(0x58); u.mem_write(c, bytes(rec))
            self.deques.setdefault(a0, []).append(c); self.calls.append(('_deque_push_back', a0, c))
            u.reg_write(UC_MIPS_REG_V0, 0); u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA)); return
        if name == 'deque_destroy':
            a0 = u.reg_read(UC_MIPS_REG_A0)
            for rec in self.deques.pop(a0, []):
                for off in range(4, 0x30, 4):
                    p = self.word(rec + off)
                    if p: self.calls.append(('free', p))
            self.calls.append(('deque_destroy', a0))
            u.reg_write(UC_MIPS_REG_V0, 0); u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA)); return
        if name == 'navigator_to_with_context' and self.read_cstr(u.reg_read(UC_MIPS_REG_A0)) == 'playing_page':
            a1 = u.reg_read(UC_MIPS_REG_A1)
            recs = []
            for r in self.deques.get(self.word(a1), []):
                rec = bytearray(bytes(self.u.mem_read(r, 0x58)))
                for off in range(4, 0x30, 4):
                    p = struct.unpack_from('<I', rec, off)[0]
                    if p:
                        s = self.read_cstr(p).encode('latin-1'); a = self.malloc(len(s) + 1)
                        self.u.mem_write(a, s + b'\0'); struct.pack_into('<I', rec, off, a)
                c = self.malloc(0x58); self.u.mem_write(c, bytes(rec)); recs.append(c)
            self.calls.append(('navigator_to_with_context', 'playing_page', self.word(a1 + 4), self.word(a1 + 8), self.word(a1 + 12)))
            self.played = (recs, self.word(a1 + 4))
            u.reg_write(UC_MIPS_REG_V0, 0); u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA)); return
        return super()._hook(u, address, size, _)


class LyricMachine(PlayMachine):
    lyrics = True

    def _hook(self, u, address, size, _):
        name = self.handlers.get(address, '')
        if name in ('mclLoadExLyric', 'ly_reload'):
            self.calls.append((name,))
            u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA)); return
        return super()._hook(u, address, size, _)


def play_m(answers=None, jar=None, cls=PlayMachine):
    m = api_m(answers, jar=jar, cls=cls)
    m.install_libcstl()
    if 'rd_running' in PSYMS: m.handlers[PSYMS['rd_running']] = 'rd_running'
    if not getattr(m, 'lyrics', False): m.handlers[PSYMS['ne_lyric_step']] = 'ne_lyric_step'
    if 'ne_api_scrobble' in PSYMS: m.handlers[PSYMS['ne_api_scrobble']] = 'ne_api_scrobble'
    return m


def _body(x): return {'rc': 0, 'code': 200, 'body': json.dumps(x, ensure_ascii=False).encode()}


def _url_answer(ids, urls=None, extra=None, host='m7.music.126.net'):
    if urls is None: urls = list(ids)
    data = []
    for i, sid in enumerate(urls):
        sid = str(sid)
        u = {'id': sid, 'code': 200, 'url': f'https://{host}/{sid}.flac', 'level': 'lossless', 'type': 'flac',
             'br': 999000, 'sr': 44100, 'size': 500 + (int(sid) % 500 if sid.isdigit() else i), 'expi': 600}
        if extra and sid in extra: u.update(extra[sid])
        data.append(u)
    return {'rc': 0, 'code': 200, 'body': json.dumps({'code': 200, 'data': data}).encode()}


def _url_ids(req):
    return [str(x) for x in json.loads(dict(req['form'] or [])['ids'])]


def _specs(ids, **kw):
    return [{'id': str(i), 'title': kw.get('title', f'Song {i}'), 'sub': kw.get('sub', 'Artist'),
             'album': kw.get('album', 'Album'), 'art': kw.get('art') or f'https://p1.music.126.net/{i}.jpg', 'dur': kw.get('dur', 1000)} for i in ids]


def _rows_buf(m, specs):
    base = m.alloc(len(specs) * ROW_SIZE)
    O_KIND, O_ID, O_TITLE, O_SUB, O_ALBUM, O_ART, O_DUR = 0, 2, 34, 162, 290, 418, 676
    for i, s in enumerate(specs):
        m.u.mem_write(base + i * ROW_SIZE, bytes(ROW_SIZE))
        m.u.mem_write(base + i * ROW_SIZE + O_KIND, bytes([1]))
        for off, cap, val in ((O_ID, 32, s['id']), (O_TITLE, 128, s.get('title', '')), (O_SUB, 128, s.get('sub', '')),
                              (O_ALBUM, 128, s.get('album', '')), (O_ART, 256, s.get('art', ''))):
            b = val.encode()[:cap - 1]
            m.u.mem_write(base + i * ROW_SIZE + off, b + b'\0' * (cap - len(b)))
        m.setword(base + i * ROW_SIZE + O_DUR, s.get('dur', 0))
    return base


def _prep_run(m, now=1000, limit=40):
    for _ in range(limit):
        if m.call(PSYMS['ne_api_step'], count=200_000_000) == 0: return m.played is not None
        m.call(PSYMS['ne_play_step'], a0=now, count=80_000_000)
        if m.played is not None: return True
    return False


def _session(ids=None, extra=None, now=1000):
    ids = ids or [1000, 1001, 1002]
    m = play_m([_url_answer([str(i) for i in ids], extra=extra)])
    rows = _rows_buf(m, _specs(ids))
    assert s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=len(ids), a2=0, a3=0, count=20_000_000)) == 0
    assert _prep_run(m, now)
    recs, _ = m.played
    m.play(recs, 0)
    m.play_status = 2
    return m, recs


def _toasts(m): return [c[1] for c in m.calls if c[0] == 'toast']


def _rec_path(m, rec): return m.read_cstr(m.word(rec + O['REC_PATH']))


def prefetch_tests(ctx):
    """prep_finish starts the first window immediately; dark prefetch is 4; paused refreshes at a lower rate and resume is immediate."""
    expect = ctx.expect
    # prep_finish leaves last_refresh=0: the next tick, 500 ms after prep, asks for the first placeholder window row.
    ids = list(range(1600, 1610))
    m = play_m([_url_answer([str(i) for i in ids])])
    rows = _rows_buf(m, _specs(ids))
    expect(s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=len(ids), a2=0, a3=0, count=20_000_000)) == 0
           and _prep_run(m, 1000) and m.played is not None, 'prefetch prep session starts')
    recs, _ = m.played
    m.play(recs, 0); m.play_status = 2; m.site.reqs.clear(); m.site.answers = [lambda req: _url_answer(_url_ids(req), host='early.music.126.net')]
    m.call(PSYMS['ne_play_step'], a0=1100, count=80_000_000)
    expect(m.call(PSYMS['ne_api_step'], count=200_000_000) == 1 and len(m.site.reqs) == 1 and _url_ids(m.site.reqs[0]) == [str(ids[8])],
           f'first tick after preparation refreshes the first placeholder immediately ({m.site.reqs and _url_ids(m.site.reqs[0])})')

    # Shuffle start: the flag is set before the load and the first window still starts refreshing on the first tick.
    ms = play_m([_url_answer([str(i) for i in ids])])
    rows = _rows_buf(ms, _specs(ids))
    expect(s32(ms.call(PSYMS['ne_play_start'], a0=rows, a1=len(ids), a2=0, a3=1, count=20_000_000)) == 0
           and _prep_run(ms, 1000) and ms.played is not None and ms.fs.get('/mnt/data/m1plus/playback-shuffle') == b'1\n',
           'Shuffle preparation sets the flag and starts')
    recs, _ = ms.played
    ms.play(recs, 0); ms.play_status = 2; ms.site.reqs.clear(); ms.site.answers = [lambda req: _url_answer(_url_ids(req), host='shuf.music.126.net')]
    ms.call(PSYMS['ne_play_step'], a0=1100, count=80_000_000)
    expect(ms.call(PSYMS['ne_api_step'], count=200_000_000) == 1 and len(ms.site.reqs) == 1,
           'Shuffle start refreshes the target queue window on the first tick')

    # dark playback prefetches the next 4 queue rows
    md, _ = _session([1205, 1206, 1207, 1208, 1209], now=1000)
    md.screen(0); md.clock = 700000
    md.site.reqs.clear(); md.site.answers = [lambda req: _url_answer(_url_ids(req), host='fresh.music.126.net')]
    md.call(PSYMS['ne_play_step'], a0=700000, count=80_000_000)
    md.call(PSYMS['ne_api_step'], count=200_000_000)
    expect(len(md.site.reqs) == 1 and _url_ids(md.site.reqs[0]) == ['1206', '1207', '1208', '1209'],
           f'dark playback prefetches four future rows ({md.site.reqs and _url_ids(md.site.reqs[0])})')

    # paused: future rows refresh at the lower paused rate; resuming playback refreshes immediately
    mp, _ = _session([1300, 1301, 1302], extra={'1300': {'expi': 60}, '1301': {'expi': 60}, '1302': {'expi': 60}}, now=1000)
    mp.play_status = 3; mp.clock = 31000
    mp.site.reqs.clear(); mp.site.answers = [lambda req: _url_answer(_url_ids(req), extra={str(1300): {'expi': 1}, str(1301): {'expi': 1}, str(1302): {'expi': 1}}, host='paused.music.126.net')]
    mp.call(PSYMS['ne_play_step'], a0=31000, count=80_000_000)
    expect(mp.call(PSYMS['ne_api_step'], count=200_000_000) == 1 and len(mp.site.reqs) == 1
           and _url_ids(mp.site.reqs[0]) == ['1301', '1302'],
           f'paused playback refreshes the next two to eight future rows ({mp.site.reqs and _url_ids(mp.site.reqs[0])})')
    mp.call(PSYMS['ne_play_step'], a0=31000, count=80_000_000)
    expect(all('paused.music.126.net' in _rec_path(mp, r) for r in mp.played[0][1:3]), 'paused refresh applies to the future rows')
    mp.site.reqs.clear()
    mp.call(PSYMS['ne_play_step'], a0=31500, count=80_000_000)
    expect(mp.call(PSYMS['ne_api_step'], count=20_000_000) == 0 and not mp.site.reqs,
           'paused playback does not refresh again at the playing cadence')
    mp.clock = 41000
    mp.call(PSYMS['ne_play_step'], a0=41000, count=80_000_000)
    expect(mp.call(PSYMS['ne_api_step'], count=200_000_000) == 1 and len(mp.site.reqs) == 1,
           'paused playback retries at the lower paused cadence')
    mp.call(PSYMS['ne_play_step'], a0=41000, count=80_000_000)
    mp.site.reqs.clear(); mp.play_status = 2
    mp.call(PSYMS['ne_play_step'], a0=41501, count=80_000_000)
    expect(mp.call(PSYMS['ne_api_step'], count=200_000_000) == 1 and len(mp.site.reqs) == 1,
           'resuming playback refreshes stale future URLs immediately')


def queue_replace_tests(ctx):
    """Current/queued URL refresh: replacing by REC_ID updates the current row safely; Hook 51 current-row refresh lands on that row."""
    expect = ctx.expect
    mq, recs = _session([2100, 2101, 2102], now=1000)
    mq.play(recs, 0); mq.play_status = 2
    rid = lambda i: mq.word(recs[i])
    mq.setword(pod.DATA['MCL_PRELOAD'][0], 1); mq.setword(pod.DATA['MCL_PRELOAD_NEXT'][0], 0)
    mq.calls = []
    expect(s32(mq.call(PSYMS['pod_queue_replace_netease'], a0=rid(0), a1=mq.cstr('https://new.example/2100.flac'), a2=mq.cstr('Song 2100.flac'), count=5_000_000)) == 0
           and _rec_path(mq, recs[0]) == 'https://new.example/2100.flac'
           and mq.play_pos == 0 and not [c for c in mq.calls if c[0] in ('mclSetPlayPos', 'start_playqueue', 'navigator_to_with_context')]
           and mq.word(pod.DATA['MCL_PRELOAD'][0]) == 1 and mq.word(pod.DATA['MCL_PRELOAD_NEXT'][0]) == 0,
           f'replacing the current row by REC_ID updates it without restarting playback or cancelling the next preload ({mq.calls})')
    mq.setword(pod.DATA['MCL_PRELOAD'][0], 1); mq.setword(pod.DATA['MCL_PRELOAD_NEXT'][0], 1)
    expect(s32(mq.call(PSYMS['pod_queue_replace_path'], a0=rid(1), a1=mq.cstr('https://new.example/2101.flac'), count=5_000_000)) == 0
           and mq.word(pod.DATA['MCL_PRELOAD'][0]) == 0xffffffff and mq.word(pod.DATA['MCL_PRELOAD_NEXT'][0]) == 0xffffffff,
           'replacing pos+1 still cancels the gapless preload and clears the target')

    # Hook 51 on the playing row: stale URL refresh lands on the current row and then jumps there
    m, recs = _session([2110, 2111, 2112], extra={'2110': {'expi': 60}}, now=1000)
    m.play(recs, 0); m.play_status = 2; m.clock = 40000
    m.site.reqs.clear(); m.site.answers = [lambda req: _url_answer(_url_ids(req), host='fresh.music.126.net')]
    expect(s32(m.call(PSYMS['ne_start_playqueue'], a0=0, count=5_000_000)) == 1 and 'start_playqueue' not in m.names(),
           'Hook 51 on a stale current row defers for a fresh URL')
    m.call(PSYMS['ne_play_step'], a0=40000, count=80_000_000)
    expect(m.call(PSYMS['ne_api_step'], count=200_000_000) == 1 and len(m.site.reqs) == 1 and _url_ids(m.site.reqs[0])[0] == '2110',
           'the current-row refresh requests the target song first')
    m.calls = []
    m.call(PSYMS['ne_play_step'], a0=40000, count=80_000_000)
    expect(_rec_path(m, recs[0]) == 'https://fresh.music.126.net/2110.flac' and m.play_pos == 0
           and ('start_playqueue', 0) in m.calls and len(m.deques[m.word(pod.DATA['PLAY_QUEUE'][0])]) == 3,
           f'the refreshed URL lands on the current row and Hook 51 jumps to it ({_rec_path(m, recs[0])}, {m.calls})')

    # invalid refresh of a Hook 51 current row must not remove the playing row; the wait is cleaned
    m2, recs2 = _session([2120, 2121], extra={'2120': {'expi': 60}}, now=1000)
    m2.play(recs2, 0); m2.play_status = 2; m2.clock = 40000
    m2.site.reqs.clear(); m2.site.answers = [lambda req: _url_answer(_url_ids(req), extra={'2120': {'url': 'https://m7.music.126.net/bad|flac'}}, host='fresh.music.126.net')]
    expect(s32(m2.call(PSYMS['ne_start_playqueue'], a0=0, count=5_000_000)) == 1, 'invalid current Hook 51 target waits')
    m2.call(PSYMS['ne_play_step'], a0=40000, count=80_000_000); m2.call(PSYMS['ne_api_step'], count=200_000_000)
    m2.call(PSYMS['ne_play_step'], a0=40000, count=80_000_000)
    expect(len(m2.deques[m2.word(pod.DATA['PLAY_QUEUE'][0])]) == 2 and m2.play_pos == 0
           and not any(c[0] == 'start_playqueue' for c in m2.calls),
           'an invalid current Hook 51 target is refused without removing the playing row')
    m2.calls = []
    m2.call(PSYMS['ne_play_step'], a0=45000, count=80_000_000)
    expect('Try Again' not in _toasts(m2), 'the rejected current Hook 51 wait is cleared, not timed out later')


def offline_hook_tests(ctx):
    """Hook 51 with no Wi-Fi on a target that needs a URL: no 5 s wait, toast on the next UI tick."""
    expect = ctx.expect
    m, recs = _session([2200, 2201], extra={'2200': {'expi': 60}}, now=1000)
    m.play(recs, 0); m.play_status = 3; m.clock = 40000; m.wifi = -1; m.calls = []
    expect(s32(m.call(PSYMS['ne_start_playqueue'], a0=0, count=5_000_000)) == 1 and 'start_playqueue' not in m.names()
           and _toasts(m) == [],
           f'offline Hook 51 returns without starting or toasting on the hook thread ({m.calls})')
    m.call(PSYMS['ne_play_step'], a0=40000, count=80_000_000)
    expect(_toasts(m) == ['Connect to Wi-Fi first'] and 'start_playqueue' not in m.names(),
           f'the next UI tick shows Connect to Wi-Fi first ({_toasts(m)})')
    m.calls = []; m.call(PSYMS['ne_play_step'], a0=40001, count=80_000_000)
    expect(_toasts(m) == [] and 'start_playqueue' not in m.names(), 'the offline toast is shown once')
    m.call(PSYMS['ne_play_step'], a0=45000, count=80_000_000)
    expect(_toasts(m) == [] and 'start_playqueue' not in m.names(), 'the offline refusal does not time out into a 5 s Try Again')


def error_map_tests(ctx):
    """Playback preparation and queue failures map certificate and blocked verification errors."""
    expect = ctx.expect
    for rc, want in ((60, 'Certificate problem'), (77, 'Certificates missing')):
        m = play_m([{'rc': rc, 'code': 0, 'body': b''}])
        rows = _rows_buf(m, _specs([2300 + rc]))
        expect(s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=1, a2=0, a3=0, count=20_000_000)) == 0
               and m.call(PSYMS['ne_api_step'], count=200_000_000) == 1, f'curl {rc} failure job runs')
        m.call(PSYMS['ne_play_step'], a0=1000, count=80_000_000)
        expect(m.played is None and _toasts(m) == [want],
               f'curl {rc} preparation failure says {want} ({_toasts(m)})')
    for rc, want in ((60, -15), (77, -11)):
        m, _ = _session([2310 + rc], now=1000)
        m.site.answers = [{'rc': rc, 'code': 0, 'body': b''}]
        rows = _rows_buf(m, _specs([2350 + rc]))
        expect(s32(m.call(PSYMS['ne_queue_add'], a0=rows, a1=1, a2=0, count=120_000_000)) == 3,
               f'curl {rc} queue add waits for its URL request')
        expect(m.call(PSYMS['ne_api_step'], count=200_000_000) == 1, f'curl {rc} queue URL job runs')
        m.call(PSYMS['ne_play_step'], a0=1000, count=80_000_000)
        expect(s32(m.call(PSYMS['ne_queue_take_result'], a0=0, count=2_000_000)) == want,
               f'curl {rc} queue result is {want}')
    m = play_m([_body({'code': -462})])
    rows = _rows_buf(m, _specs([2301]))
    expect(s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=1, a2=0, a3=0, count=20_000_000)) == 0
           and m.call(PSYMS['ne_api_step'], count=200_000_000) == 1, 'blocked verification job runs')
    m.call(PSYMS['ne_play_step'], a0=1000, count=80_000_000)
    expect(m.played is None and _toasts(m) == ['NetEase requested verification. Import a cookie file.'],
           f'a verification block says to import a cookie file ({_toasts(m)})')


def lyric_state_tests(ctx):
    """Lyric state query, 30 s waiting deadline into retry, and manual retry."""
    expect = ctx.expect
    m = play_m([_url_answer(['2400'])], cls=LyricMachine)
    m.handlers[pod.FUNCTIONS['mclLoadExLyric'][2]] = 'mclLoadExLyric'
    m.handlers[PSYMS['ly_reload']] = 'ly_reload'
    rows = _rows_buf(m, _specs([2400]))
    expect(s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=1, a2=0, a3=0, count=20_000_000)) == 0
           and _prep_run(m, 1000) and m.played is not None, 'lyric state session starts')
    rec = m.played[0][0]; m.play([rec], 0); m.play_status = 2; m.clock = 1000
    m.site.reqs.clear(); m.site.answers = [_body({'code': 200, 'lrc': {'version': 1, 'lyric': '[00:00.00] Line\n'}})]
    m.call(PSYMS['ne_lyric_request_current'], count=5_000_000)
    m.call(PSYMS['ne_play_step'], a0=1500, count=80_000_000)
    expect(m.call(PSYMS['ne_lyric_state'], count=1_000_000) == 1 and len(m.site.reqs) == 0,
           'a queued lyric request reports Loading (state 1)')
    # Do not run the worker: after 30 s the wait times out, drops the queued job and enters retry (state 3).
    m.call(PSYMS['ne_play_step'], a0=31500, count=80_000_000)
    expect(m.call(PSYMS['ne_lyric_state'], count=1_000_000) == 3 and m.call(PSYMS['ne_api_step'], count=20_000_000) == 0,
           'the 30 s lyric wait deadline drops the job and enters failed/retry')
    m.call(PSYMS['ne_play_step'], a0=36499, count=80_000_000)
    expect(m.call(PSYMS['ne_api_step'], count=20_000_000) == 0, 'the timed-out lyric waits for its retry backoff')
    m.call(PSYMS['ne_play_step'], a0=36500, count=80_000_000)
    expect(m.call(PSYMS['ne_api_step'], count=200_000_000) == 1 and len(m.site.reqs) == 1,
           'the timed-out lyric retries after its backoff')
    m.call(PSYMS['ne_play_step'], a0=37000, count=80_000_000)
    expect(m.call(PSYMS['ne_lyric_state'], count=1_000_000) == 2, 'the retried lyric result reaches done (state 2)')
    # manual retry from failed starts immediately
    m2 = play_m([_url_answer(['2401'])], cls=LyricMachine)
    m2.handlers[pod.FUNCTIONS['mclLoadExLyric'][2]] = 'mclLoadExLyric'; m2.handlers[PSYMS['ly_reload']] = 'ly_reload'
    rows = _rows_buf(m2, _specs([2401]))
    expect(s32(m2.call(PSYMS['ne_play_start'], a0=rows, a1=1, a2=0, a3=0, count=20_000_000)) == 0
           and _prep_run(m2, 1000) and m2.played is not None, 'manual lyric retry session starts')
    rec = m2.played[0][0]; m2.play([rec], 0); m2.play_status = 2; m2.clock = 1000
    m2.site.reqs.clear(); m2.site.answers = [{'rc': 0, 'code': 500, 'body': b''}, _body({'code': 200, 'lrc': {'version': 1, 'lyric': '[00:00.00] Ok\n'}})]
    m2.call(PSYMS['ne_lyric_request_current'], count=5_000_000)
    m2.call(PSYMS['ne_play_step'], a0=1500, count=80_000_000); m2.call(PSYMS['ne_api_step'], count=120_000_000)
    m2.call(PSYMS['ne_play_step'], a0=2000, count=80_000_000)
    expect(m2.call(PSYMS['ne_lyric_state'], count=1_000_000) == 3, 'a failed lyric is state 3')
    m2.site.reqs.clear()
    expect(m2.call(PSYMS['ne_lyric_retry'], count=5_000_000) == 1 and m2.call(PSYMS['ne_lyric_state'], count=1_000_000) == 1,
           'manual retry immediately queues a fresh lyric request')
    expect(m2.call(PSYMS['ne_api_step'], count=200_000_000) == 1 and len(m2.site.reqs) == 1,
           'manual retry runs the worker without waiting for the backoff')


def _iso(m):
    """Replacement for methods on a machine, for stubbing payload functions after construction."""
    iso = type('Iso', (), {})()
    iso.m, iso.old, iso.stubs = m, m._hook, {}
    def add(sym, fn):
        if sym in PSYMS:
            addr = PSYMS[sym]
            m.handlers[addr] = sym; iso.stubs[addr] = (sym, fn)
    def add_addr(addr, sym, fn):
        m.handlers[addr] = sym; iso.stubs[addr] = (sym, fn)
    def hook(u, address, size, ud):
        st = iso.stubs.get(address)
        if not st: return iso.old(u, address, size, ud)
        sym, fn = st
        a0, a1, a2, a3 = (u.reg_read(r) for r in (UC_MIPS_REG_A0, UC_MIPS_REG_A1, UC_MIPS_REG_A2, UC_MIPS_REG_A3))
        ret = fn(iso.m, a0, a1, a2, a3)
        u.reg_write(UC_MIPS_REG_V0, (ret or 0) & 0xffffffff); u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA))
    m._hook = hook
    iso.add = add
    iso.add_addr = add_addr
    return iso


def lyric_ui_tests(ctx):
    """LVGL lyrics side distinguishes Loading/Failed/No lyrics for NetEase and taps retry on failure."""
    expect = ctx.expect
    L = sibling('lvgl')
    m = L.LVN(); m.install_libcstl()
    m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
    rec = m.deques[m.word(pod.DATA['PLAY_QUEUE'][0])][m.play_pos]
    m.setword(rec + O['REC_ID'], 0x60000123); m.setword(rec + O['REC_PATH'], m.cstr('https://m7.music.126.net/5000.flac'))
    iso = _iso(m); state = {'lyric': 0, 'retry': 0, 'saved_onlineart': 0}
    def ours(mm, a0, a1, a2, a3):
        return int(bool(a0) and mm.word(a0 + O['REC_ID']) == 0x60000123)
    def sid(mm, a0, a1, a2, a3):
        b = b'5000'[:max(0, a2 - 1)] + b'\0'; mm.u.mem_write(a1, b); return 1
    iso.add('ne_rec_ours', ours); iso.add('ne_rec_song_id', sid)
    iso.add('ne_rec_liked', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_rec_thumb', lambda mm, a0, a1, a2, a3: -1)
    iso.add('ne_rec_cover', lambda mm, a0, a1, a2, a3: -1)
    iso.add('ne_likes_gen', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ne_likes_ready', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_likes_sync', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_lyric_request_current', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_lyric_state', lambda mm, a0, a1, a2, a3: state['lyric'])
    def retry(mm, a0, a1, a2, a3):
        state['retry'] += 1; state['lyric'] = 1; return 1
    iso.add('ne_lyric_retry', retry)
    state['lyric'] = 1
    m.tick(40); m.settle(); m.swipe(250, 90, 6, y=200); m.settle()
    loading = m.frame()
    state['lyric'] = 3
    m.tick(40); m.settle()
    failed = m.frame()
    expect(failed != loading, 'the lyrics side redraws from Loading to Failed')
    ink = lambda f, y0, y1: sum(f[(y * 320 + x) * 4] > 120 for y in range(y0, y1) for x in range(60, 260))
    expect(ink(failed, 168, 196) and ink(failed, 200, 228), 'Failed shows its message and retry link')
    m.tap_at(160, O['LY_FIND_Y'] + 18); m.tick(3)
    expect(state['retry'] == 1 and 'onlineart_open_lyrics' not in m.names(),
           f'tapping the Failed link retries NetEase lyrics, not Cover & Lyrics ({state}, {m.names()})')
    state['lyric'] = 2
    m.tick(40); m.settle(); done = m.frame()
    expect(done != failed and ink(done, 168, 196) and not ink(done, 200, 228),
           'No lyrics is distinct from Failed and has no retry link')
    m.tap_at(160, O['LY_FIND_Y'] + 18); m.tick(3)
    expect(state['retry'] == 1 and 'onlineart_open_lyrics' not in m.names(),
           'a track with no lyrics has no retry link')
    m.destroy()


def _stream_m(answers=None):
    m = play_m(answers, cls=PlayMachine)
    m.free_mb = 1024
    m.clock = 1000
    return m


def stream_tap_sync_tests(ctx):
    """Stream tap: first-enable failure backs off 5 s without per-tick control writes, queue append and Cache mode switch enable it."""
    expect = ctx.expect
    answers = [lambda req: _url_answer(_url_ids(req)) if req['url'].endswith('/api/song/enhance/player/url/v1') else _body({'code': 200})]
    m = _stream_m(answers); m.free_mb = 32
    rows = _rows_buf(m, _specs([2500, 2501]))
    expect(s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=2, a2=0, a3=0, count=20_000_000)) == 0
           and m.call(PSYMS['ne_api_step'], count=200_000_000) == 1, 'stream tap sync prep queues the URL job')
    m.thread = None
    m.call(PSYMS['ne_play_step'], a0=1000, count=80_000_000)
    expect(m.played is not None and NE_STREAM_CTL not in m.fs and m.call(PSYMS['ne_stream_gen'], count=1_000_000) == 0,
           'first enable failure writes no control file')
    recs, _ = m.played
    m.play(recs, 0); m.play_status = 2; m.free_mb = 1024
    m.calls = []
    for t in (1100, 2100, 3100, 4100, 5100):
        m.call(PSYMS['ne_play_step'], a0=t, count=80_000_000)
    expect(NE_STREAM_CTL not in m.fs and not [c for c in m.calls if NE_STREAM_CTL in c],
           'a failed enable does not touch the control file on every tick during the 5 s backoff')
    m.call(PSYMS['ne_play_step'], a0=6000, count=80_000_000)
    expect(NE_STREAM_CTL in m.fs and m.call(PSYMS['ne_stream_gen'], count=1_000_000) != 0,
           'the stream tap is retried after the 5 s backoff')
    m.destroy() if hasattr(m, 'destroy') else None

    # queue append: with the tap disabled (gen 0) adding an uncached row enables it
    m2 = _stream_m(answers)
    rows = _rows_buf(m2, _specs([2510]))
    expect(s32(m2.call(PSYMS['ne_play_start'], a0=rows, a1=1, a2=0, a3=0, count=20_000_000)) == 0
           and _prep_run(m2, 1000) and m2.played is not None, 'queue append session starts')
    recs, _ = m2.played
    m2.play(recs, 0); m2.play_status = 2; m2.clock = 1000
    m2.call(PSYMS['ne_play_step'], a0=1000, count=80_000_000)
    expect(NE_STREAM_CTL in m2.fs, 'normal While Playing session enabled the tap')
    m2.call(PSYMS['ne_stream_disable'], count=5_000_000)
    m2.ptype = 0; m2.site.answers = [lambda req: _url_answer(_url_ids(req)) if req['url'].endswith('/api/song/enhance/player/url/v1') else _body({'code': 200})]
    qrows = _rows_buf(m2, _specs([2511]))
    expect(s32(m2.call(PSYMS['ne_queue_add'], a0=qrows, a1=1, a2=1, count=20_000_000)) in (3, 4),
           'an uncached Play After row queues its URL request')
    m2.call(PSYMS['ne_api_step'], count=200_000_000)
    m2.call(PSYMS['ne_play_step'], a0=1000, count=80_000_000)
    expect(NE_STREAM_CTL in m2.fs and m2.call(PSYMS['ne_stream_gen'], count=1_000_000) != 0,
           'appending an uncached row re-enables the stream tap')

    # cache mode switch Off -> While Playing during playback enables the tap
    m3 = _stream_m(answers); m3.fs[NE_CACHE_SET] = b'0\n'
    rows = _rows_buf(m3, _specs([2520]))
    expect(s32(m3.call(PSYMS['ne_play_start'], a0=rows, a1=1, a2=0, a3=0, count=20_000_000)) == 0
           and _prep_run(m3, 1000) and m3.played is not None, 'cache Off session starts')
    recs, _ = m3.played
    m3.play(recs, 0); m3.play_status = 2; m3.clock = 1000
    m3.call(PSYMS['ne_play_step'], a0=1000, count=80_000_000)
    expect(NE_STREAM_CTL not in m3.fs and m3.call(PSYMS['ne_stream_gen'], count=1_000_000) == 0,
           'cache Off plays with no tap control')
    expect(s32(m3.call(PSYMS['ne_cache_set'], a0=1, count=2_000_000)) == 1, 'cache mode switches to While Playing')
    m3.call(PSYMS['ne_play_step'], a0=1500, count=80_000_000)
    expect(NE_STREAM_CTL in m3.fs and m3.call(PSYMS['ne_stream_gen'], count=1_000_000) != 0,
           'switching Cache mode to While Playing enables the stream tap')


def likes_playback_tests(ctx):
    """UID helper + Now Playing/Queue trigger likes loading; unready Now Playing star is neutral and read-only taps hint."""
    expect = ctx.expect
    JAR = 'MUSIC_U=token; __csrf=csrf'
    # ne_api_uid reads an account uid and a persisted owner uid
    m = api_m([_body({'code': 200, 'profile': {'userId': '42', 'nickname': 'Nick', 'vipType': 3}, 'account': {'id': 42}})], jar=JAR)
    buf = m.alloc(64)
    expect(m.call(PSYMS['ne_api_uid'], a0=buf, a1=64, count=2_000_000) == 0, 'no uid before the account response')
    m.call(PSYMS['ne_api_account'], a0=1, count=2_000_000); m.call(PSYMS['ne_api_step'], count=200_000_000)
    expect(m.call(PSYMS['ne_api_uid'], a0=buf, a1=64, count=2_000_000) == 1 and m.read_cstr(buf) == '42',
           'the account response makes the uid readable')
    m2 = api_m([], jar=JAR); m2.fs[NE_OWNER] = b'77\n'; m2.present.add(NE_OWNER); buf2 = m2.alloc(64)
    expect(m2.call(PSYMS['ne_api_uid'], a0=buf2, a1=64, count=2_000_000) == 1 and m2.read_cstr(buf2) == '77',
           'a persisted list owner uid is the offline fallback')

    # Playing a NetEase song triggers a likes fetch without the browse page; the star is neutral until it loads
    route_answers = [_url_answer(['2600']), _body({'code': 200, 'ids': [2600]})]
    m = play_m(route_answers, jar=JAR)
    m.fs[NE_OWNER] = b'42\n'; m.present.add(NE_OWNER)
    rows = _rows_buf(m, _specs([2600]))
    expect(s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=1, a2=0, a3=0, count=20_000_000)) == 0
           and _prep_run(m, 1000) and m.played is not None, 'likes playback session starts')
    rec = m.played[0][0]; m.play([rec], 0); m.play_status = 2; m.clock = 1000
    m.site.reqs.clear()
    expect(s32(m.call(PSYMS['ne_likes_sync'], count=5_000_000)) == 0, 'likes sync queues the fetch and is not ready yet')
    expect(m.call(PSYMS['ne_api_step'], count=200_000_000) == 1
           and any(q['url'].endswith('/api/song/like/get') and dict(q['form'] or []).get('uid') == '42' for q in m.site.reqs),
           f'likes sync fetches the account likes from the playback layer ({m.site.reqs and [x["url"] for x in m.site.reqs]})')
    expect(s32(m.call(PSYMS['lvp_fav'], a0=rec, count=2_000_000)) == -1,
           'an unready NetEase Now Playing star is neutral (-1)')
    m.call(PSYMS['ne_play_step'], a0=1500, count=80_000_000)
    expect(m.call(PSYMS['ne_likes_ready'], count=1_000_000) == 1
           and s32(m.call(PSYMS['lvp_fav'], a0=rec, count=2_000_000)) == 1,
           'the star shows the loaded liked state')
    m.site.reqs.clear()
    expect(s32(m.call(PSYMS['ne_likes_sync'], count=5_000_000)) == 1 and not m.site.reqs,
           'a ready likes set sends no extra fetch')

    # Now Playing left star tap on unready NetEase hints read-only, never writes local favourites
    L = sibling('lvgl')
    m = L.LVN(); m.install_libcstl(); m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
    rec = m.deques[m.word(pod.DATA['PLAY_QUEUE'][0])][m.play_pos]
    m.setword(rec + O['REC_ID'], 0x60000260); m.setword(rec + O['REC_PATH'], m.cstr('https://m7.music.126.net/2600.flac'))
    iso = _iso(m)
    iso.add('ne_rec_ours', lambda mm, a0, a1, a2, a3: int(bool(a0) and mm.word(a0 + O['REC_ID']) == 0x60000260))
    iso.add('ne_rec_cover', lambda mm, a0, a1, a2, a3: -1); iso.add('ne_rec_thumb', lambda mm, a0, a1, a2, a3: -1)
    iso.add('ne_rec_liked', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ne_likes_ready', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ne_likes_sync', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_likes_gen', lambda mm, a0, a1, a2, a3: 1)
    m.tick(60); m.settle(); m.calls = []; m.fav_rows = []
    m.tap_at(232, 328); m.tick(10)
    expect(not m.fav_rows and not [c for c in m.calls if c[0] in ('addMyFav', 'deleteMusicFromFav', 'checkFavExist')]
           and m.read_cstr(PSYMS['lvh_tst']) != '',
           f'a read-only NetEase star tap shows a light hint and writes no local favourite ({m.read_cstr(PSYMS["lvh_tst"])!r})')
    m.destroy()

    # Queue display triggers likes sync for a NetEase row
    m = L.LVN(); m.install_libcstl(); m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
    pq = m.word(pod.DATA['PLAY_QUEUE'][0]); rec = m.deques[pq][m.play_pos]
    m.setword(rec + O['REC_ID'], 0x60000261); m.setword(rec + O['REC_PATH'], m.cstr('https://m7.music.126.net/2601.flac'))
    iso = _iso(m); calls = {'sync': 0}
    idset = {0x60000261}
    iso.add('ne_rec_ours', lambda mm, a0, a1, a2, a3: int(bool(a0) and mm.word(a0 + O['REC_ID']) in idset))
    iso.add('ne_rec_cover', lambda mm, a0, a1, a2, a3: -1); iso.add('ne_rec_thumb', lambda mm, a0, a1, a2, a3: -1)
    iso.add('ne_rec_liked', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_likes_ready', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_likes_gen', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ne_likes_sync', lambda mm, a0, a1, a2, a3: (calls.__setitem__('sync', calls['sync'] + 1), 0)[1])
    m.tap_at(288, 420); m.settle(); m.tick(60)
    expect(calls['sync'] > 0, f'opening the Queue on a NetEase track triggers likes sync ({calls["sync"]})')
    m.destroy()


def shared_ui_isolation_tests(ctx):
    """Cache paths are read-only/server fallbacks in Now Playing, Queue, Control Center and Online Art."""
    expect = ctx.expect
    cachep = f'{NE_AUDIO_DIR}/4242.flac'
    m = PlayMachine(); rec = m.record(path=cachep, rid=0x60000082, album='NE Album', artist='NE Artist', title='NE Cached')
    m.play([rec], 0)
    for fn in ('ne_rec_ours', 'ne_rec_liked', 'ne_rec_cover', 'ne_rec_thumb', 'sba_rec_track',
               'ext_rec_owned', 'ext_path_owned', 'ext_rec_server'):
        if fn in PSYMS: m.handlers[PSYMS[fn]] = fn + '_stub'
    old = m._hook
    def hook(u, address, size, ud):
        name = m.handlers.get(address, '')
        if name in ('ne_rec_ours_stub', 'ne_rec_liked_stub', 'ne_rec_cover_stub', 'ne_rec_thumb_stub', 'sba_rec_track_stub',
                    'ext_rec_owned_stub', 'ext_path_owned_stub', 'ext_rec_server_stub'):
            if name == 'sba_rec_track_stub': ret = m.cstr('')
            elif name in ('ext_path_owned_stub', 'ext_rec_server_stub'): ret = 1
            elif name in ('ne_rec_ours_stub', 'ext_rec_owned_stub'): ret = 0
            else: ret = -1 if 'cover' in name or 'thumb' in name else 0
            u.reg_write(UC_MIPS_REG_V0, ret & 0xffffffff); u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA)); return
        return old(u, address, size, ud)
    m._hook = hook
    expect(s32(m.call(PSYMS['lvp_fav'], a0=rec, count=2_000_000)) == -1,
           'lvp_fav treats a NetEase cache path as read-only unknown (-1)')
    expect(m.call(PSYMS['onlineart_can'], count=2_000_000) == 0,
           'Online Art refuses a NetEase cache path')

    # Control Center marker: cache path is a server track, so its star is hidden and no myfav write happens
    ccmod = sibling('lvcc')
    m = ccmod.LVCC(playing=True)
    pq = m.word(pod.DATA['PLAY_QUEUE'][0]); rec = m.deques[pq][0]
    m.setword(rec + O['REC_ID'], 77); m.setword(rec + O['REC_PATH'], m.cstr(cachep))
    m.open_cc(); m.swipe(260, 40, 8, y=160); m.settle()
    m.ops = []; m.calls = []; m.fav_rows = []
    m.tap_at(276, 44); m.settle()
    expect(not [o for o in m.ops if o[0] in ('addMyFav', 'deleteMusicFromFav')] and not m.fav_rows
           and not [c for c in m.calls if c[0] in ('addMyFav', 'deleteMusicFromFav', 'checkFavExist')],
           f'Control Center treats a cache path as server/read-only ({m.ops})')
    m.destroy()

    # Queue row menu for a cache path is read-only (no Favorite / Add to Playlist)
    L = sibling('lvgl')
    m = L.LVN(); m.install_libcstl(); m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
    pq = m.word(pod.DATA['PLAY_QUEUE'][0]); rec = m.deques[pq][m.play_pos]
    m.setword(rec + O['REC_ID'], 78); m.setword(rec + O['REC_PATH'], m.cstr(cachep))
    rec2 = m.deques[pq][m.play_pos + 1]
    m.setword(rec2 + O['REC_ID'], 79); m.setword(rec2 + O['REC_PATH'], m.cstr(cachep))
    m.tap_at(288, 420); m.settle(); m.tick(60)
    m.point('down', 120, L.qrow(0)); m.tick(45); m.point('up', 120, L.qrow(0)); m.tick(20)
    words = L.menu(m)
    expect(words == ['Play Next', 'Play After', 'Remove from Queue'],
           f'a cache-path Queue row menu has no local write actions ({words})')
    m.destroy()


def queue_lookup_tests(ctx):
    """NetEase Queue rows offer Look up Album/Artist and call pm_goto_rec/nemusic_open_lookup."""
    expect = ctx.expect
    L = sibling('lvgl')
    m = L.LVN(); m.install_libcstl(); m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
    pq = m.word(pod.DATA['PLAY_QUEUE'][0])
    rec = m.deques[pq][m.play_pos + 1]
    m.setword(rec + O['REC_ID'], 0x60000300); m.setword(rec + O['REC_PATH'], m.cstr('https://m7.music.126.net/3000.flac'))
    m.setword(rec + O['REC_ALBUM'], m.cstr('NE Album')); m.setword(rec + O['REC_ARTIST'], m.cstr('NE Artist'))
    iso = _iso(m); calls = {'look': []}
    idset = {0x60000300}
    iso.add('ne_rec_ours', lambda mm, a0, a1, a2, a3: int(bool(a0) and mm.word(a0 + O['REC_ID']) in idset))
    def sid(mm, a0, a1, a2, a3):
        b = b'3000'[:max(0, a2 - 1)] + b'\0'; mm.u.mem_write(a1, b); return 1
    iso.add('ne_rec_song_id', sid)
    iso.add('ne_rec_liked', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_rec_thumb', lambda mm, a0, a1, a2, a3: -1)
    iso.add('ne_likes_ready', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ne_likes_gen', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ne_likes_sync', lambda mm, a0, a1, a2, a3: 0)
    iso.add('nemusic_open_lookup', lambda mm, a0, a1, a2, a3: (calls['look'].append((mm.read_cstr(a0), a1, mm.read_cstr(a2))), 1)[1])
    m.tap_at(288, 420); m.settle(); m.tick(60)
    m.point('down', 120, L.qrow(0)); m.tick(45); m.point('up', 120, L.qrow(0)); m.tick(20)
    words = L.menu(m)
    expect('Go to Album' in words and 'Go to Artist' in words
           and 'Favorite' not in words and 'Add to Playlist' not in words,
           f'a NetEase Queue row menu offers Look up Album/Artist without local write actions ({words})')
    L.pick(m, 'Go to Album'); m.tick(6)
    expect(calls['look'] == [('3000', 0, 'NE Album')],
           f'Look up Album on a NetEase Queue row opens the NetEase lookup ({calls["look"]})')
    m.destroy()


def shared_playback_ui_tests(ctx):
    """Shared playback UI isolation: NetEase covers/tones, lookup routing, read-only star hints and long mixed Queue likes scan."""
    expect = ctx.expect
    L = sibling('lvgl')
    import pod_i18n
    hint = 'NetEase likes are read-only'

    # The read-only hint is a translated key for every language, not the streaming/loading wording.
    expect(hint in pod_i18n.TEXT and len(pod_i18n.TEXT[hint]) == len(pod_i18n.LOCALES)
           and all(pod_i18n.TEXT[hint][loc] for loc in pod_i18n.LOCALES)
           and pod_i18n.TEXT[hint]['en_US'] == hint,
           f'the read-only hint translation exists in all languages ({pod_i18n.TEXT.get(hint)})')

    def ne_record(m, rid, album=None, artist=None, path=None, title='NE Track'):
        return m.record(album=album or 'NE Album', artist=artist or 'NE Artist', path=path or f'https://m7.music.126.net/{rid:x}.flac',
                        title=title, name=f'{rid:x}.flac', rid=rid)

    def net_stubs(m, ids, liked=0, ready=0, gen=1, cover=(-1, None)):
        iso = _iso(m)
        idset = set(ids)
        state = {'liked': liked, 'ready': ready, 'gen': gen, 'cover': cover}
        calls = {'sync': 0, 'tone_get': [], 'lvh_tone': []}
        iso.add('ne_rec_ours', lambda mm, a0, a1, a2, a3: int(bool(a0) and mm.word(a0 + O['REC_ID']) in idset))
        def cover_fn(mm, a0, a1, a2, a3):
            r, p = state['cover']
            if r == 1: mm.u.mem_write(a1, p.encode() + b'\0')
            return r
        iso.add('ne_rec_cover', cover_fn)
        iso.add('ne_now_cover', lambda mm, a0, a1, a2, a3: mm.cstr(state['cover'][1]) if state['cover'][0] == 1 else 0)
        iso.add('ne_cover_gen', lambda mm, a0, a1, a2, a3: 1)
        iso.add('ne_rec_cover_ver', lambda mm, a0, a1, a2, a3: 1)
        iso.add('ne_rec_thumb', lambda mm, a0, a1, a2, a3: -1)
        iso.add('ne_rec_liked', lambda mm, a0, a1, a2, a3: state['liked'])
        iso.add('ne_likes_ready', lambda mm, a0, a1, a2, a3: state['ready'])
        iso.add('ne_likes_gen', lambda mm, a0, a1, a2, a3: state['gen'])
        def sync_fn(mm, a0, a1, a2, a3):
            calls['sync'] += 1
            return int(state['ready'])
        iso.add('ne_likes_sync', sync_fn)
        iso.add('ne_rec_song_id', lambda mm, a0, a1, a2, a3: (mm.u.mem_write(a1, b'3000\0'), 1)[1])
        def get_tone(mm, a0, a1, a2, a3):
            calls['tone_get'].append(a0)
            return 0
        iso.add('m1_tone_get', get_tone)
        def lvh_tone(mm, a0, a1, a2, a3):
            calls['lvh_tone'].append(a0)
            return 0x887766
        iso.add('lvh_tone', lvh_tone)
        return iso, state, calls

    # 1. NetEase Now Playing with the same album/artist as the open local album never reuses lvt_cover or its tone cache;
    #    it opens on GRID_PLACEHOLDER and then takes its own NetEase cover/tone with a fresh tone key.
    m = L.LVN(); m.album()  # local album D03 (Artist 96) is open, its cover and tone cached
    nrid = 0x60000400
    rec = ne_record(m, nrid, album='D03', artist='Artist 96')
    local_key = album_key('Artist 96', 'D03')
    iso, state, calls = net_stubs(m, {nrid})
    m.play([rec], 0); m.status, m.pt = 2, (0, 200, 1)
    m.loads.clear()
    m.tap_at(290, 25)
    expect(m.up() == 1 and 'p_default' in m.loads and not any(p in m.loads for p in (art_file(local_key), '/tmp/externpic.jpg')),
           f'NetEase Now Playing opens on the placeholder, not the local same-name album cover ({m.loads[:6]})')
    expect(local_key not in calls['tone_get'],
           f'NetEase Now Playing does not read the local same-name tone cache key ({calls["tone_get"]})')
    m.settle(); m.tick(80); m.settle()
    ncover = '/mnt/mmc/.m1plus/ne-art/ne-own-500.jpg'
    state['cover'] = (1, ncover)
    m.present.add(ncover); m.files[ncover] = 5000
    m.images['file://' + ncover] = (m.art, m.art, bytes((200, 20, 30, 255)) * (m.art * m.art))
    m.tick(80); m.settle()
    expect(L.box(m.frame(), L.rgba(200, 20, 30)) and calls['lvh_tone'] and calls['lvh_tone'][-1] == 0,
           f'NetEase Now Playing takes its own cover and a fresh tone key, not the local album key ({calls["lvh_tone"]})')
    m.destroy()

    # 2. Look up Album/Artist on a NetEase Now Playing track routes to nemusic_open_lookup and keeps the page open.
    def lookup_case(row, want, crid):
        m = L.LVN(); m.install_libcstl(); m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
        pq = m.word(pod.DATA['PLAY_QUEUE'][0])
        rec = m.deques[pq][m.play_pos]
        m.setword(rec + O['REC_ID'], crid); m.setword(rec + O['REC_PATH'], m.cstr(f'https://m7.music.126.net/{crid & 0xfff}.flac'))
        m.setword(rec + O['REC_ALBUM'], m.cstr('D03')); m.setword(rec + O['REC_ARTIST'], m.cstr('Artist 96'))
        iso = _iso(m); look = []
        iso.add('ne_rec_ours', lambda mm, a0, a1, a2, a3: int(bool(a0) and mm.word(a0 + O['REC_ID']) == crid))
        iso.add('ne_rec_song_id', lambda mm, a0, a1, a2, a3: (mm.u.mem_write(a1, b'3000\0'), 1)[1])
        iso.add('ne_rec_cover', lambda mm, a0, a1, a2, a3: -1)
        iso.add('ne_rec_liked', lambda mm, a0, a1, a2, a3: 0)
        iso.add('ne_likes_ready', lambda mm, a0, a1, a2, a3: 0)
        iso.add('ne_likes_gen', lambda mm, a0, a1, a2, a3: 1)
        iso.add('ne_likes_sync', lambda mm, a0, a1, a2, a3: 0)
        iso.add('nemusic_open_lookup', lambda mm, a0, a1, a2, a3: (look.append((mm.read_cstr(a0), a1, mm.read_cstr(a2))), 1)[1])
        m.handlers.pop(PSYMS['pm_goto'], None)   # let the real pm_goto route to the stubbed NetEase lookup
        m.tick(20); m.settle()
        m.tap_at(276, 328); m.settle(); rows = L.menu(m)
        if row in rows: L.pick(m, row); m.tick(6)
        expect(m.up() == 1 and look == [want],
               f'Look up {row} on a NetEase Now Playing track calls NetEase lookup and keeps the page ({m.up()}, {look})')
        m.destroy()
    lookup_case('Go to Album', ('3000', 0, 'D03'), 0x60000410)
    lookup_case('Go to Artist', ('3000', 1, 'Artist 96'), 0x60000411)

    # 3. Read-only NetEase star: hidden until likes are ready (-1), then liked/unliked display with the translated hint.
    m = L.LVN(); m.install_libcstl(); m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
    pq = m.word(pod.DATA['PLAY_QUEUE'][0]); rec = m.deques[pq][m.play_pos]
    srid = 0x60000420
    m.setword(rec + O['REC_ID'], srid); m.setword(rec + O['REC_PATH'], m.cstr('https://m7.music.126.net/420.flac'))
    iso, state, calls = net_stubs(m, {srid}, liked=1, ready=0, gen=1)
    m.tick(60); m.settle(); m.calls = []; m.fav_rows = []; m.did.clear()
    fav_off = 8 + 52
    expect(s32(m.word(PSYMS['lvp'] + fav_off)) == -1, 'an unready NetEase Now Playing star is hidden (-1)')
    m.tap_at(232, 328); m.tick(10)
    expect(not m.read_cstr(PSYMS['lvh_tst']) and not m.fav_rows
           and not [c for c in m.calls if c[0] in ('addMyFav', 'deleteMusicFromFav', 'checkFavExist')],
           'a hidden unready NetEase star takes no tap and shows no toast')
    state['ready'] = 1; state['liked'] = 1; state['gen'] += 1
    m.tick(60); m.settle()
    expect(s32(m.word(PSYMS['lvp'] + fav_off)) == 1, 'once ready the NetEase star shows the liked state')
    m.tap_at(232, 328); m.tick(10)
    expect(m.read_cstr(PSYMS['lvh_tst']) == hint and not m.fav_rows
           and not [c for c in m.calls if c[0] in ('addMyFav', 'deleteMusicFromFav', 'checkFavExist')],
           f'liked read-only star tap shows the translated read-only hint ({m.read_cstr(PSYMS["lvh_tst"])!r})')
    state['liked'] = 0; state['gen'] += 1
    m.tick(60); m.settle(); m.tap_at(232, 328); m.tick(10)
    expect(s32(m.word(PSYMS['lvp'] + fav_off)) == 0 and m.read_cstr(PSYMS['lvh_tst']) == hint and not m.fav_rows,
           f'unliked read-only star tap also shows the translated read-only hint ({m.read_cstr(PSYMS["lvh_tst"])!r})')
    m.destroy()

    # 4. Queue likes scan covers a long mixed queue: a NetEase row beyond the first 32 rows still triggers ne_likes_sync.
    m = L.LVN(); m.install_libcstl(); m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
    local = [m.record(album=f'Local {i}', artist='A', path=f'/mnt/mmc/l/{i}.flac', title=f'Local {i}', name=f'{i}.flac', rid=100 + i)
             for i in range(40)]
    qrid = 0x60000430
    netrec = ne_record(m, qrid, title='NetEase Deep Row')
    recs = local + [netrec]
    m.play(recs, 0)
    iso, state, calls = net_stubs(m, {qrid}, liked=0, ready=0, gen=1)
    m.calls = []; m.did.clear()
    m.tap_at(288, 420); m.settle(); m.tick(60)
    expect(m.call(PSYMS['lyq_up'], count=1000) == 1 and calls['sync'] > 0,
           f'a NetEase row past index 32 in a mixed queue triggers Queue likes sync ({calls["sync"]})')
    m.destroy()

    # 5. Control Center keeps the shared server-track rule for a NetEase stream record: no favourite star or local write.
    ccmod = sibling('lvcc')
    m = ccmod.LVCC(playing=True)
    pq = m.word(pod.DATA['PLAY_QUEUE'][0]); rec = m.deques[pq][0]
    crid = 0x60000440
    m.setword(rec + O['REC_ID'], crid); m.setword(rec + O['REC_PATH'], m.cstr('https://m7.music.126.net/440.flac'))
    iso, state, calls = net_stubs(m, {crid}, liked=1, ready=1, gen=1)
    m.open_cc(); m.swipe(260, 40, 8, y=160); m.settle()
    m.ops = []; m.calls = []; m.fav_rows = []
    m.tap_at(276, 44); m.settle()
    expect(not [o for o in m.ops if o[0] in ('addMyFav', 'deleteMusicFromFav')] and not m.fav_rows
           and not [c for c in m.calls if c[0] in ('addMyFav', 'deleteMusicFromFav', 'checkFavExist')],
           f'Control Center treats a NetEase stream as server/read-only with its star hidden ({m.ops})')
    m.destroy()

    # 6. Confirming Sign Out in the login engine stops active NetEase playback before logout cleanup.
    m = api_m([_body({'code': 200, 'profile': {'userId': '42', 'nickname': 'Nick', 'vipType': 3}, 'account': {'id': 42}})], jar='MUSIC_U=token; __csrf=c')
    iso = _iso(m)
    stopped = []
    iso.add('ne_playing_ours', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ne_play_stop', lambda mm, a0, a1, a2, a3: (stopped.append('ne_play_stop'), 0)[1])
    iso.add_addr(pod.FUNCTIONS['stop_player'][2], 'stop_player', lambda mm, a0, a1, a2, a3: (stopped.append('stop_player'), 0)[1])
    m.call(PSYMS['nelogin_ui_attach'], a0=0, count=20_000_000)
    m.call(PSYMS['nelogin_ui_logout'], count=20_000_000)
    expect(stopped == ['stop_player', 'ne_play_stop'],
           f'Sign Out stops active NetEase playback before credential/logout cleanup ({stopped})')


def extension_seam_tests(ctx):
    """Neutral extension API defaults, ordinary local records and the staged boot order."""
    expect = ctx.expect
    api = ('ext_rec_owned', 'ext_path_owned', 'ext_rec_remote', 'ext_rec_server', 'ext_rec_fav', 'ext_rec_liked', 'ext_path_fav',
           'ext_rec_fav_gen', 'ext_rec_likes_needed', 'ext_likes_sync', 'ext_likes_gen', 'ext_rec_likes_sync',
           'ext_rec_fav_toggle', 'ext_rec_lookup', 'ext_rec_lookup_available', 'ext_rec_cover', 'ext_rec_now_cover',
           'ext_rec_thumb', 'ext_cover_gen', 'ext_rec_cover_ver', 'ext_rec_song_id', 'ext_rec_size', 'ext_rec_level',
           'ext_level_label', 'ext_rec_info_ver', 'ext_rec_info_place', 'ext_lyric_state', 'ext_lyric_request',
           'ext_lyric_retry', 'ext_lyric_resolve', 'ext_boot_early', 'ext_boot_ready', 'ext_play_retime', 'ext_open_row',
           'ext_destination_closed', 'ext_setting_file_count', 'ext_setting_file_path')
    missing = [n for n in api if n not in PSYMS]
    expect(not missing, f'the neutral extension API is exported ({missing})')
    if missing: return

    m = Machine(); buf = m.alloc(128); hand = m.alloc(4)
    expect(m.call(PSYMS['ext_rec_owned'], a0=0, count=2_000_000) == 0
           and m.call(PSYMS['ext_path_owned'], a0=m.cstr('/mnt/mmc/song.mp3'), count=2_000_000) == 0
           and m.call(PSYMS['ext_rec_remote'], a0=0, count=2_000_000) == 0
           and m.call(PSYMS['ext_rec_server'], a0=0, count=2_000_000) == 0,
           'non-extension record/path queries return neutral 0')
    expect(s32(m.call(PSYMS['ext_rec_fav'], a0=0, count=2_000_000)) == -2
           and m.call(PSYMS['ext_rec_liked'], a0=0, count=2_000_000) == 0
           and s32(m.call(PSYMS['ext_path_fav'], a0=m.cstr('/mnt/mmc/song.mp3'), count=2_000_000)) == -2
           and s32(m.call(PSYMS['ext_rec_lookup'], a0=0, a1=0, count=2_000_000)) == -1
           and s32(m.call(PSYMS['ext_lyric_state'], count=2_000_000)) == -1
           and s32(m.call(PSYMS['ext_open_row'], a0=-1, count=2_000_000)) == 0
           and m.call(PSYMS['ext_rec_fav_gen'], a0=0, count=2_000_000) == 0
           and m.call(PSYMS['ext_rec_likes_needed'], a0=0, count=2_000_000) == 0
           and m.call(PSYMS['ext_rec_fav_toggle'], a0=0, count=2_000_000) == 0
           and m.call(PSYMS['ext_rec_lookup_available'], a0=0, count=2_000_000) == 0
           and m.call(PSYMS['ext_rec_info_ver'], a0=0, count=2_000_000) == 0
           and m.call(PSYMS['ext_rec_info_place'], a0=0, a1=buf, a2=128, count=2_000_000) == 0
           and m.call(PSYMS['ext_rec_cover_ver'], a0=0, count=2_000_000) == 0,
           'non-extension extension queries return their neutral defaults (-2/-1/0)')
    expect(s32(m.call(PSYMS['ext_rec_cover'], a0=0, a1=buf, a2=128, count=2_000_000)) == -1
           and s32(m.call(PSYMS['ext_rec_thumb'], a0=0, a1=buf, a2=128, count=2_000_000)) == -1
           and m.call(PSYMS['ext_rec_now_cover'], a0=0, count=2_000_000) == 0
           and s32(m.call(PSYMS['ext_rec_song_id'], a0=0, a1=buf, a2=128, count=2_000_000)) == 0
           and m.call(PSYMS['ext_rec_size'], a0=0, count=2_000_000) == 0
           and s32(m.call(PSYMS['ext_rec_level'], a0=0, a1=buf, a2=128, count=2_000_000)) == 0
           and s32(m.call(PSYMS['ext_lyric_resolve'], a0=0, a1=buf, a2=128, a3=hand, count=2_000_000)) == 0
           and m.word(hand) == 0,
           'non-extension cover/info/lyric queries return neutral defaults (NULL/-1/0)')
    m.u.mem_write(hand, bytes(4))
    import ext_pages
    paths = [m.read_cstr(m.call(PSYMS['ext_setting_file_path'], a0=i, count=2_000_000)) for i in range(len(ext_pages.SETTING_FILES))]
    expect(m.call(PSYMS['ext_setting_file_count'], count=2_000_000) == len(ext_pages.SETTING_FILES)
           and paths == ['/mnt/data/m1plus/' + name for name in ext_pages.SETTING_FILES]
           and m.call(PSYMS['ext_setting_file_path'], a0=len(ext_pages.SETTING_FILES), count=2_000_000) == 0,
           f'the extension setting files match ext_pages.SETTING_FILES in order ({paths})')

    # An ordinary local record stays on the stock paths through the neutral defaults.
    m = Machine()
    iso = _iso(m)
    iso.add_addr(pod.FUNCTIONS['mclGetPlayType'][2], 'mclGetPlayType', lambda mm, a0, a1, a2, a3: 0)
    rec = m.record(album='Album', artist='Artist', path='/mnt/mmc/Music/song.mp3', title='Song', name='song.mp3', rid=7)
    expect(m.call(PSYMS['ls_rec_server'], a0=rec, count=2_000_000) == 0,
           'an ordinary local record is not a server track through the neutral default')
    m.fav_rows.append(('song.mp3', '/mnt/mmc/Music/song.mp3', 'Song'))
    expect(s32(m.call(PSYMS['lvp_fav'], a0=rec, count=2_000_000)) == 1,
           'lvp_fav on an ordinary local record uses the local favourite')
    m.play([rec], 0)
    expect(m.call(PSYMS['onlineart_can'], count=2_000_000) == 1, 'Online Art still accepts an ordinary local record')

    L = sibling('lvgl')
    m = L.playing(); m.tick(60); m.settle()
    m.swipe(250, 90, 6, y=200); m.settle(); m.swipe(250, 90, 6, y=200); m.settle()
    text = [t.decode() for t in bytes(m.u.mem_read(PSYMS['lvin'] + 16, 1536)).split(b'\0') if t]
    expect(any(t.startswith('SD:/') for t in text) and not any('NetEase' in t for t in text),
           f'ordinary local Info rows are unchanged through the neutral extension defaults ({text[:8]})')
    m.destroy()

    # Boot order: early extension cleanup runs before the guard marker; ready work only after the marker is valid.
    RUN, BAD, KILL = '/mnt/data/m1plus-run', '/mnt/data/m1plus-bad', '/mnt/mmc/m1plus-off'
    class BootMachine(Machine):
        def __init__(self):
            super().__init__()
            self.handlers[PSYMS['ext_boot_early']] = 'ext_boot_early'
            self.handlers[PSYMS['ext_boot_ready']] = 'ext_boot_ready'
        def _hook(self, u, address, size, _):
            name = self.handlers.get(address)
            if name in ('ext_boot_early', 'ext_boot_ready'):
                self.calls.append((name,))
                u.reg_write(UC_MIPS_REG_V0, 0); u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA))
                return
            return super()._hook(u, address, size, _)
    def boot(m):
        return m.call(PSYMS['m1plus_home_init'], a0=0x23000000, a1=0, count=3_000_000)
    def idx(calls, pred):
        return next((i for i, c in enumerate(calls) if pred(c)), -1)
    m = BootMachine(); boot(m)
    calls = list(m.calls)
    early = idx(calls, lambda c: c[0] == 'ext_boot_early')
    marker_open = idx(calls, lambda c: c[0] == 'open' and len(c) > 1 and c[1] == RUN + '.tmp')
    marker_rename = idx(calls, lambda c: c[0] == 'rename' and c[1:] == (RUN + '.tmp', RUN))
    ready = idx(calls, lambda c: c[0] == 'ext_boot_ready')
    expect(early >= 0 and marker_open > early and marker_rename > marker_open and ready > marker_rename,
           f'home_boot calls ext_boot_early before the guard marker and ext_boot_ready after it ({early}, {marker_open}, {marker_rename}, {ready})')
    m = BootMachine(); m.present.add(KILL); boot(m)
    names = [c[0] for c in m.calls]
    expect('ext_boot_early' in names and 'ext_boot_ready' not in names and RUN not in m.fs and not m.timers,
           f'the kill switch keeps stock boot: no marker, no ready work, no timers ({names[:8]}, {m.timers})')
    m = BootMachine(); m.fs[RUN] = b'1\n'; boot(m)
    expect('ext_boot_early' in [c[0] for c in m.calls] and 'ext_boot_ready' not in [c[0] for c in m.calls] and m.fs.get(BAD) == b'1\n',
           'a found crash marker keeps stock fallback and runs no ready work')



def playback_queue_seam_tests(ctx):
    """Shared playback UI and queue seam: neutral extension calls, neutral queue primitives, and no provider symbols in shared files."""
    expect = ctx.expect
    import os, re
    for name in ('lvplay.c', 'lvqueue.c', 'shuffle.c'):
        text = open(os.path.join(ROOT, 'patch', name), encoding='utf-8').read()
        hits = re.findall(r'\bne_[A-Za-z0-9_]*\b|\bne(?:audio|play|cover|lyric)\.h\b|NetEase', text)
        expect(not hits, f'{name} has no direct NetEase names or headers ({sorted(set(hits))[:8]})')
    for sym in ('pod_queue_fix_after_replace', 'pod_queue_fix_after_remove', 'queuepage_refresh'):
        expect(sym in PSYMS, f'the neutral queue seam exports {sym}')

    # lvp_fav routes extension records and cache paths through ext_rec_fav / ext_path_fav.
    m = Machine()
    rec = m.record(path='https://m7.music.126.net/seam.flac', rid=0x60000700, album='A', artist='B', title='T')
    iso = _iso(m); calls = {'fav': 0, 'path': 0}
    iso.add_addr(pod.FUNCTIONS['mclGetPlayType'][2], 'mclGetPlayType', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ext_rec_remote', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ext_rec_owned', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ext_rec_fav', lambda mm, a0, a1, a2, a3: (calls.__setitem__('fav', calls['fav'] + 1), -1)[1])
    iso.add('ext_path_fav', lambda mm, a0, a1, a2, a3: (calls.__setitem__('path', calls['path'] + 1), -1)[1])
    expect(s32(m.call(PSYMS['lvp_fav'], a0=rec, count=2_000_000)) == -1 and calls['fav'] == 1,
           f'lvp_fav asks ext_rec_fav for an extension record ({calls})')
    iso.add('ext_rec_owned', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ext_rec_remote', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ext_rec_fav', lambda mm, a0, a1, a2, a3: -2)
    m.setword(rec + O['REC_PATH'], m.cstr(f'{NE_AUDIO_DIR}/4242.flac'))
    expect(s32(m.call(PSYMS['lvp_fav'], a0=rec, count=2_000_000)) == -1 and calls['path'] == 1,
           f'lvp_fav asks ext_path_fav for an extension cache path ({calls})')

    # lvp_star asks ext_rec_fav_toggle for a record and a cache path, and never writes a local favourite.
    L = sibling('lvgl')
    for path in (None, f'{NE_AUDIO_DIR}/4242.flac'):
        m = L.LVN(); m.install_libcstl(); m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
        pq = m.word(pod.DATA['PLAY_QUEUE'][0]); rec = m.deques[pq][m.play_pos]
        if path: m.setword(rec + O['REC_PATH'], m.cstr(path))
        iso = _iso(m); toggles = []
        iso.add('ext_rec_fav_toggle', lambda mm, a0, a1, a2, a3: (toggles.append(a0), 1)[1])
        m.tick(60); m.settle(); m.calls = []; m.fav_rows = []; m.did.clear()
        m.call(PSYMS['lvp_act'], a0=96 + 5, a1=0, count=2_000_000)  # LVN_FAV
        expect(len(toggles) == 1 and not m.fav_rows
               and not [c for c in m.calls if c[0] in ('addMyFav', 'deleteMusicFromFav', 'checkFavExist')],
               f'lvp_star uses ext_rec_fav_toggle and writes no local favourite (path={path}, toggles={toggles})')
        m.destroy()

    # Now Playing likes sync uses the neutral extension capabilities.
    m = L.LVN(); m.install_libcstl(); m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
    pq = m.word(pod.DATA['PLAY_QUEUE'][0]); rec = m.deques[pq][m.play_pos]
    nrid = 0x60000710
    m.setword(rec + O['REC_ID'], nrid); m.setword(rec + O['REC_PATH'], m.cstr('https://m7.music.126.net/710.flac'))
    iso = _iso(m); calls = {'sync': 0, 'owned': 0}
    owned = lambda mm, a0, a1, a2, a3: int(bool(a0) and mm.word(a0 + O['REC_ID']) == nrid)
    iso.add('ext_rec_owned', owned)
    iso.add('ext_rec_remote', owned)
    iso.add('ext_rec_fav', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ext_rec_fav_gen', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ext_rec_likes_sync', lambda mm, a0, a1, a2, a3: (calls.__setitem__('sync', calls['sync'] + 1), 0)[1])
    iso.add('ext_rec_fav_toggle', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ext_cover_gen', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ext_rec_cover_ver', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ext_rec_now_cover', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ext_path_owned', lambda mm, a0, a1, a2, a3: 0)
    m.tick(60); m.settle()
    expect(calls['sync'] > 0, f'the Now Playing look syncs extension likes through ext_rec_likes_sync ({calls})')
    m.destroy()

    # Queue likes tracking uses ext_rec_likes_needed / ext_likes_sync and ext_rec_fav / ext_rec_thumb.
    m = L.LVN(); m.install_libcstl(); m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
    local = [m.record(album=f'Local {i}', artist='A', path=f'/mnt/mmc/l/{i}.flac', title=f'Local {i}', name=f'{i}.flac', rid=100 + i)
             for i in range(40)]
    qrid = 0x60000720
    extrec = m.record(album='Ext', artist='E', path='https://m7.music.126.net/720.flac', title='Ext Row', name='720.flac', rid=qrid)
    m.play(local + [extrec], 0)
    iso = _iso(m); calls = {'needed': 0, 'sync': 0}
    def needed(mm, a0, a1, a2, a3):
        calls['needed'] += 1
        return int(bool(a0) and mm.word(a0 + O['REC_ID']) == qrid)
    iso.add('ext_rec_likes_needed', needed)
    iso.add('ext_likes_sync', lambda mm, a0, a1, a2, a3: (calls.__setitem__('sync', calls['sync'] + 1), 0)[1])
    iso.add('ext_likes_gen', lambda mm, a0, a1, a2, a3: 1)
    iso.add('ext_rec_fav', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ext_rec_remote', lambda mm, a0, a1, a2, a3: int(bool(a0) and mm.word(a0 + O['REC_ID']) == qrid))
    iso.add('ext_rec_thumb', lambda mm, a0, a1, a2, a3: -1)
    iso.add('ext_path_owned', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ext_rec_lookup_available', lambda mm, a0, a1, a2, a3: int(bool(a0) and mm.word(a0 + O['REC_ID']) == qrid))
    m.calls = []; m.did.clear()
    m.tap_at(288, 420); m.settle(); m.tick(60)
    expect(m.call(PSYMS['lyq_up'], count=1000) == 1 and calls['needed'] > 0 and calls['sync'] > 0,
           f'the Queue syncs likes through ext_rec_likes_needed/ext_likes_sync ({calls})')
    m.destroy()

    # A queue row whose path ext_path_owned claims has no local write actions.
    m = L.LVN(); m.install_libcstl(); m.album(); m.tap_at(120, L.NP_ROW); m.settle(); m.reports(1); m.tick(80); m.settle()
    pq = m.word(pod.DATA['PLAY_QUEUE'][0]); rec = m.deques[pq][m.play_pos]
    fpath = '/mnt/mmc/fake-ext-cache.flac'
    m.setword(rec + O['REC_PATH'], m.cstr(fpath))
    rec2 = m.deques[pq][m.play_pos + 1]
    m.setword(rec2 + O['REC_ID'], 79); m.setword(rec2 + O['REC_PATH'], m.cstr(fpath))
    iso = _iso(m)
    iso.add('ext_path_owned', lambda mm, a0, a1, a2, a3: int(mm.read_cstr(a0) == fpath))
    iso.add('ext_rec_remote', lambda mm, a0, a1, a2, a3: int(bool(a0) and mm.read_cstr(mm.word(a0 + O['REC_PATH'])) == fpath))
    iso.add('ext_rec_likes_needed', lambda mm, a0, a1, a2, a3: 0)
    iso.add('ext_rec_fav_toggle', lambda mm, a0, a1, a2, a3: 1)
    m.tap_at(288, 420); m.settle(); m.tick(60)
    m.point('down', 120, L.qrow(0)); m.tick(45); m.point('up', 120, L.qrow(0)); m.tick(20)
    words = L.menu(m)
    expect(words == ['Play Next', 'Play After', 'Remove from Queue'],
           f'an ext_path_owned queue row offers no local write actions ({words})')
    m.destroy()

SECTIONS = [prefetch_tests, queue_replace_tests, offline_hook_tests, error_map_tests,
            lyric_state_tests, lyric_ui_tests, stream_tap_sync_tests, likes_playback_tests,
            shared_ui_isolation_tests, queue_lookup_tests, shared_playback_ui_tests, extension_seam_tests,
            playback_queue_seam_tests]
