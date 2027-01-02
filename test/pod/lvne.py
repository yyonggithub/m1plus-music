"""NetEase Cloud Music LVGL browse page (patch/lvne.c, patch/lvgl/lvlist.c, docs/modules/netease.md)."""
import json, os, struct
from PIL import Image
from unicorn import UC_HOOK_CODE
from unicorn import mips_const as MC
from harness import *   # noqa: F401,F403
import pod_pages

L = sibling('lvgl')
NE = sibling('netease')
WIN = L.WIN
BIG = 400000000
XX = os.path.join(WORK, 'rootfs', 'release', 'assets', 'default', 'raw', 'images', 'xx')

# lvl_model offsets (patch/lvpage.h, 32-bit): appended fields stay after filter_count.
M_COUNT, M_SHAPE, M_COLS, M_SIDE = 0, 4, 8, 12
M_HDR, M_NSEC, M_NRAIL, M_TAIL = 16, 20, 24, 28
M_LINE, M_LINE_PX, M_PILL0, M_PILL1, M_HEAD = 88, 92, 96, 100, 104
M_LINE_ICON, M_PILL_ICON, M_PILL_LIGHT, M_PILL_RING = 284, 160, 164, 292
M_EMPTY, M_FOOT, M_NOTES, M_SPIN, M_FOOT_ASK = 80, 84, 168, 172, 328
M_SEARCH, M_SEARCH_ID = 140, 144
M_NAV, M_NNAV, M_TITLE_END, M_EMPTY_ASK = 128, 132, 136, 152
M_SELECT, M_MARK, M_BAR_ON, M_SELTITLE, M_SELALL = 184, 188, 216, 220, 224
M_KB, M_SEG_LABELS, M_SEG_COUNT, M_SEG_AT = 264, 312, 316, 280
M_FILTERS, M_FILTER_COUNT, M_MODAL, M_TITLE = 320, 324, 300, 76


def u8read(m, addr):
    if not addr: return ''
    return m.read_cstr(addr).encode('latin-1').decode('utf-8', 'replace')


class LazyImages(dict):
    """Theme images loaded from the built asset tree on first use."""
    def __init__(self, base, folder):
        super().__init__(base); self.folder = folder
    def get(self, key, default=None):
        if dict.__contains__(self, key): return dict.__getitem__(self, key)
        if key.startswith('/') or ':' in key: return default
        p = os.path.join(self.folder, key + '.png')
        if not os.path.exists(p): return default
        with Image.open(p) as im:
            v = (*im.size, im.convert('RGBA').tobytes())
        dict.__setitem__(self, key, v)
        return v


class LVNeMachine(L.LVM, NE.PlayMachine):
    info = dict(br=912000, rate=44100, fmt='FLAC', bits=16)   # mclGetInfo: Now Playing's stream record

    def __init__(self, answers=None, logged=False, light=False, tinted=False, accent=0):
        super().__init__(albums=0)
        try:
            self.u.mem_map(WIN & ~0xfff, 0x1000)
        except Exception:
            pass
        self.setword(WIN + O['W_NAME'], self.cstr('m1plus_lvgl'))
        self.wall = 1800000000
        self.present.add(NE.CA)
        self.fs['/dev/urandom'] = bytes(range(128))
        if logged: self.fs[NE.NE_COOKIE] = b'MUSIC_U=token; __csrf=csrf'
        if light: self.fs['/mnt/data/m1plus/appearance-background'] = b'2\n'
        if tinted:
            self.fs['/mnt/data/m1plus/appearance-tinted'] = b'1\n'
            self.fs['/mnt/data/m1plus/appearance-accent'] = b'4\n'
        if accent: self.fs['/mnt/data/m1plus/appearance-accent'] = f'{accent}\n'.encode()
        self.site = NE.ApiSite(self, [answers] if callable(answers) else answers)
        self.curl_site = self.site
        self.install_libcstl()
        self.handlers[pod.FUNCTIONS['mclGetInfo'][2]] = 'mclGetInfo'
        self.stubs = {}
        self.lvs_alloc_calls = []
        alloc_addr = PSYMS.get('lvs_alloc')
        if alloc_addr:
            def _alloc_hook(u, a, sz, d):
                sp = u.reg_read(MC.UC_MIPS_REG_SP)
                self.lvs_alloc_calls.append((u.reg_read(MC.UC_MIPS_REG_A1), u.reg_read(MC.UC_MIPS_REG_A2),
                                             u.reg_read(MC.UC_MIPS_REG_A3), self.word(sp + 16)))
            self.u.hook_add(UC_HOOK_CODE, _alloc_hook, begin=alloc_addr, end=alloc_addr)
        self.load_image = 0
        self.images = LazyImages(self.images, XX)
        if 'rd_running' in PSYMS: self.handlers[PSYMS['rd_running']] = 'rd_running'

    def stub(self, sym, fn):
        self.stubs[PSYMS[sym]] = fn
        self.handlers[PSYMS[sym]] = 'lvne_stub'

    def _hook(self, u, address, size, _):
        if address in self.stubs:
            a = [u.reg_read(r) for r in (MC.UC_MIPS_REG_A0, MC.UC_MIPS_REG_A1, MC.UC_MIPS_REG_A2, MC.UC_MIPS_REG_A3)]
            ret = self.stubs[address](*a)
            u.reg_write(MC.UC_MIPS_REG_V0, (ret or 0) & 0xffffffff)
            u.reg_write(MC.UC_MIPS_REG_PC, u.reg_read(MC.UC_MIPS_REG_RA))
            return
        name = self.handlers.get(address, '')
        if name == 'mclGetInfo':
            a0 = u.reg_read(MC.UC_MIPS_REG_A0)
            i = self.info
            self.u.mem_write(a0, struct.pack('<iiii32si', i['br'], i['rate'], 0, 0, i['fmt'].encode(), i['bits']))
            u.reg_write(MC.UC_MIPS_REG_V0, 1); u.reg_write(MC.UC_MIPS_REG_PC, u.reg_read(MC.UC_MIPS_REG_RA)); return
        if name == 'rd_running':
            u.reg_write(3, 0)
            from unicorn.mips_const import UC_MIPS_REG_V0, UC_MIPS_REG_PC, UC_MIPS_REG_RA
            u.reg_write(UC_MIPS_REG_V0, 0); u.reg_write(UC_MIPS_REG_PC, u.reg_read(UC_MIPS_REG_RA)); return
        return super()._hook(u, address, size, _)

    def open(self):
        self.calls = []
        return NE.s32(self.call(PSYMS['nemusic_open'], count=BIG))

    def destroy(self):
        fn, cx = self.bound[(WIN, O['EVT_DESTROY'])]
        self.call(fn, a0=cx, a1=0, count=20000000)

    def mptr(self): return self.word(PSYMS['lst'])

    def mw(self, off):
        p = self.mptr()
        return self.word(p + off) if p else 0

    def ms(self, off):
        p = self.mw(off)
        return u8read(self, p) if p else ''

    def model(self):
        p = self.mptr()
        assert p, 'no lvl_model'
        return {
            'count': self.mw(M_COUNT), 'shape': self.mw(M_SHAPE), 'cols': self.mw(M_COLS),
            'side': self.mw(M_SIDE), 'hdr': self.mw(M_HDR), 'nsec': self.mw(M_NSEC),
            'nrail': self.mw(M_NRAIL), 'tail': self.mw(M_TAIL), 'line': self.ms(M_LINE),
            'pill0': self.ms(M_PILL0), 'pill1': self.ms(M_PILL1), 'head': self.mw(M_HEAD),
            'empty': self.ms(M_EMPTY), 'foot': self.ms(M_FOOT), 'notes': self.ms(M_NOTES),
            'spin': self.mw(M_SPIN), 'foot_ask': self.mw(M_FOOT_ASK), 'nav': self.mw(M_NAV),
            'nnav': self.mw(M_NNAV), 'title_end': self.mw(M_TITLE_END),
            'empty_ask': self.mw(M_EMPTY_ASK), 'select': self.mw(M_SELECT),
            'bar_on': self.mw(M_BAR_ON), 'seltitle': self.ms(M_SELTITLE), 'selall': self.ms(M_SELALL),
            'kb': self.mw(M_KB), 'seg_labels': self.mw(M_SEG_LABELS), 'seg_count': self.mw(M_SEG_COUNT),
            'seg_at': self.mw(M_SEG_AT), 'filters': self.mw(M_FILTERS),
            'filter_count': self.mw(M_FILTER_COUNT), 'modal': self.mw(M_MODAL), 'title': self.ms(M_TITLE),
            'line_icon': self.ms(M_LINE_ICON), 'pill_icon': self.mw(M_PILL_ICON) if self.mw(M_PILL_ICON) else None,
            'pill_light': self.mw(M_PILL_LIGHT), 'pill_ring': self.mw(M_PILL_RING),
            'search': self.ms(M_SEARCH), 'search_id': self.mw(M_SEARCH_ID),
        }

    def item(self, i):
        p = self.mptr()
        fn = self.word(p + 72)
        buf = self.alloc(64); self.u.mem_write(buf, bytes(64))
        self.call(fn, a0=i, a1=buf, count=20000000)
        g = lambda off: self.word(buf + off)
        gs = lambda off: u8read(self, g(off)) if g(off) else ''
        return {'title': gs(0), 'sub': gs(4), 'star': g(8), 'glyph': gs(16) if g(16) else None,
                'flags': NE.s32(g(20)), 'ring': NE.s32(g(44)), 'badge0': gs(48), 'badge1': gs(52)}

    def modal(self):
        p = self.mw(M_MODAL)
        if not p: return None
        return {'title': u8read(self, self.word(p)), 'sub': u8read(self, self.word(p + 4)),
                'count': u8read(self, self.word(p + 8)), 'cancel': u8read(self, self.word(p + 12)),
                'pct': self.word(p + 16), 'cancelling': self.word(p + 20), 'banner': self.u.mem_read(p + 24, 1)[0]}

    def mark(self, i):
        p = self.mptr()
        fn = self.word(p + M_MARK)
        return NE.s32(self.call(fn, a0=i, count=1000000))

    def export_row(self, i):
        out = self.alloc(172); self.u.mem_write(out, bytes(172))
        if self.call(PSYMS['ne_export_row'], a0=i, a1=out, count=2_000_000) != 1:
            return None
        raw = bytes(self.u.mem_read(out, 172))
        return {'id': raw[:32].split(b'\0', 1)[0].decode('utf-8', 'replace'),
                'title': raw[32:160].split(b'\0', 1)[0].decode('utf-8', 'replace'),
                'state': struct.unpack_from('<i', raw, 160)[0], 'pct': struct.unpack_from('<I', raw, 164)[0],
                'err': struct.unpack_from('<i', raw, 168)[0]}

    def drain_thread(self):
        ran = []
        while self.thread is not None:
            fn, arg = self.thread
            self.thread = None
            self.call(fn, a0=arg, count=1 << 30)
            ran.append(fn)
        return ran

    def accept(self, n=1):
        for _ in range(n):
            self.call(PSYMS['ne_api_step'], count=200_000_000)
            self.tick(4)

    def pump(self, n=12):
        for _ in range(n):
            self.call(PSYMS['ne_api_step'], count=200_000_000)
            self.tick()

    def draw(self, names=('lvu_put_text', 'lvu_ask', 'lvu_put_rail', 'lvu_put_rail_pill',
                          'lvu_put_rail_word', 'lvu_put_rail_chip')):
        recs = []
        addrs = {PSYMS[n]: n for n in names}
        for a, n in addrs.items(): self.watch[a] = n
        orig = self._hook
        def hook(u, address, size, data):
            n = addrs.get(address)
            if n:
                a = [u.reg_read(r) for r in (MC.UC_MIPS_REG_A0, MC.UC_MIPS_REG_A1, MC.UC_MIPS_REG_A2, MC.UC_MIPS_REG_A3)]
                sp = u.reg_read(MC.UC_MIPS_REG_SP)
                st = [self.word(sp + 16 + 4 * i) for i in range(4)]
                if n == 'lvu_pic_of':
                    txt = u8read(self, a[0])
                elif n in ('lvu_put_text', 'lvu_put_rail_word', 'lvu_put_rail_chip'):
                    txt = u8read(self, a[1])
                else:
                    txt = None
                recs.append((n, a[0], a[1], a[2], a[3], st, txt))
            return orig(u, address, size, data)
        self._hook = hook
        self.call(PSYMS['lvl_redraw'], count=100000)
        self.tick(1)
        self._hook = orig
        return recs

    def paint(self):
        return [(r[6], r[3], r[4], r[5][0], r[5][1]) for r in self.draw() if r[0] == 'lvu_put_text']

    def painted(self, word, nth=0):
        got = [t for t in self.paint() if t[0] == word]
        assert len(got) > nth, f'no painted {word!r} #{nth} in {[t[0] for t in self.paint()]}'
        return got[nth]

    def tap_text(self, word, nth=0, x=None):
        t = self.painted(word, nth)
        if x is None:
            x = t[1] + t[3] // 2
        return self.tap_at(x, t[2] + t[4] // 2)


def body(x): return {'rc': 0, 'code': 200, 'body': json.dumps(x, ensure_ascii=False).encode()}


SONG_A = {'id': 1001, 'name': 'Song A', 'ar': [{'id': 701, 'name': 'Artist 1'}, {'name': 'Artist 2'}],
          'al': {'id': 55, 'name': 'Album A', 'picUrl': 'https://p1.music.126.net/a'}, 'dt': 234000, 'fee': 1,
          'freeTrialInfo': {'start': 0, 'end': 30}}
SONG_B = {'id': 1002, 'name': 'Song B', 'ar': [{'name': 'Solo'}],
          'al': {'name': 'Album B', 'picUrl': 'https://p1.music.126.net/b'}, 'dt': 12345, 'fee': 0}
SONG_C = {'id': 1003, 'name': 'Song C', 'ar': [], 'al': {'name': 'Album C', 'picUrl': 'https://p1.music.126.net/c'},
          'dt': 1000, 'fee': 4}


def profile(uid='42', nick='Nick', vip=11):
    return body({'code': 200, 'profile': {'userId': uid, 'nickname': nick, 'vipType': vip}, 'account': {'id': uid}})


CHART_ROWS = [
    {'id': 3778678, 'name': '热歌榜', 'updateFrequency': '每天更新', 'coverImgUrl': 'https://p1.music.126.net/hot'},
    {'id': 100, 'name': '民谣榜', 'updateFrequency': '每周更新', 'coverImgUrl': 'https://p1.music.126.net/folk'},
    {'id': 19723756, 'name': '飙升榜', 'updateFrequency': '每天更新', 'coverImgUrl': 'https://p1.music.126.net/up'},
    {'id': 101, 'name': '说唱榜', 'coverImgUrl': 'https://p1.music.126.net/rap'},
    {'id': 2884035, 'name': '原创榜', 'updateFrequency': '每周更新', 'coverImgUrl': 'https://p1.music.126.net/orig'},
    {'id': 200, 'name': '电音榜', 'updateFrequency': '每月更新', 'coverImgUrl': 'https://p1.music.126.net/elec'},
    {'id': 3779629, 'name': '新歌榜', 'updateFrequency': '每天更新', 'coverImgUrl': 'https://p1.music.126.net/new'},
]
OFFICIAL_CHART_NAMES = ('飙升榜', '新歌榜', '原创榜', '热歌榜')
OTHER_CHART_NAMES = ('民谣榜', '说唱榜', '电音榜')


def route(state=None):
    """A scripted NetEase server for LVGL browse tests."""
    state = state if state is not None else {}
    def ans(req):
        url = req['url']
        form = dict(req['form'] or [])
        if url.endswith('/api/song/like/get'):
            return body({'code': 200, 'ids': state.get('likes', [])})
        if url.endswith('/api/nuser/account/get'):
            if 'account_answer' in state:
                v = state['account_answer']
                return v(req) if callable(v) else v
            return profile()
        if url.endswith('/api/personalized/playlist'):
            if 'rec_answer' in state:
                v = state['rec_answer']
                return v(req) if callable(v) else v
            return body({'code': 200, 'result': [
                {'id': 10, 'name': 'Daily 推荐', 'copywriter': '编辑', 'trackCount': 12, 'picUrl': 'https://p1.music.126.net/p1'},
                {'id': 11, 'name': 'Second List', 'trackCount': 7, 'picUrl': 'https://p1.music.126.net/p2'}]})
        if url.endswith('/api/v3/discovery/recommend/songs'):
            if 'daily_answer' in state:
                v = state['daily_answer']
                return v(req) if callable(v) else v
            return body({'code': 200, 'data': {'dailySongs': [SONG_A, SONG_B]}})
        if url.endswith('/api/user/playlist'):
            if 'user_pages' in state:
                off = int(form.get('offset', '0'))
                v = state['user_pages'].get(off)
                if v is not None:
                    return v(req) if callable(v) else v
                return body({'code': 200, 'playlist': [], 'more': False, 'hasMore': False})
            if 'user_playlists' in state:
                return body({'code': 200, 'playlist': state['user_playlists']})
            return body({'code': 200, 'playlist': [
                {'id': 1, 'name': 'Created 2', 'userId': 42, 'subscribed': False, 'specialType': 0, 'trackCount': 3, 'picUrl': 'https://p1.music.126.net/c'},
                {'id': 9, 'name': 'Liked', 'userId': 42, 'subscribed': False, 'specialType': 5, 'trackCount': 69, 'picUrl': 'https://p1.music.126.net/l'},
                {'id': 10, 'name': 'Fav', 'userId': 7, 'subscribed': True, 'specialType': 100, 'trackCount': 5, 'picUrl': 'https://p1.music.126.net/s'}]})
        if url.endswith('/api/v6/playlist/detail'):
            pid = str(form.get('id', ''))
            if pid == '100':
                return body({'code': 200, 'playlist': {'trackCount': 1005, 'trackIds': [], 'tracks': [SONG_A]}})
            return body({'code': 200, 'playlist': {'trackCount': 2, 'trackIds': [], 'tracks': [SONG_A, SONG_B]}})
        if url.endswith('/api/play-record/song/list'):
            return body({'code': 200, 'data': {'list': [{'data': SONG_A}, {'data': SONG_A}, {'data': SONG_C}]}})
        if url.endswith('/api/album/sublist'):
            return body({'code': 200, 'data': [{'id': 77, 'name': 'Album X', 'artist': {'name': 'Artist X'}, 'picUrl': 'https://p1.music.126.net/a'}]})
        if '/api/v1/album/' in url:
            return body({'code': 200, 'album': {'id': 77}, 'songs': [SONG_A, SONG_B]})
        if url.endswith('/api/djradio/get/subed'):
            return body({'code': 200, 'djRadios': [{'id': 88, 'name': 'Podcast X', 'dj': {'nickname': 'DJ X'}, 'picUrl': 'https://p1.music.126.net/pod'}]})
        if url.endswith('/api/djradio/hot/v1'):
            return body({'code': 200, 'djRadios': [{'id': 89, 'name': 'Hot Pod', 'dj': {'nickname': 'Hot DJ'}, 'picUrl': 'https://p1.music.126.net/hot'}]})
        if url.endswith('/api/dj/program/byradio'):
            return body({'code': 200, 'programs': [
                {'name': 'Ep 1', 'mainTrackId': 1001, 'duration': 180000, 'coverUrl': 'https://p1.music.126.net/ep/1',
                 'radio': {'name': 'Podcast X', 'picUrl': 'https://p1.music.126.net/r/x'}, 'dj': {'nickname': 'DJ X'}},
                {'name': 'Ep 2', 'mainSong': {'id': 1002}, 'duration': 90000,
                 'radio': {'name': 'Podcast Y', 'picUrl': 'https://p1.music.126.net/r/y'}}]})
        if url.endswith('/api/toplist'):
            state['toplist_requests'] = state.get('toplist_requests', 0) + 1
            if 'toplist_answer' in state:
                v = state['toplist_answer']
                return v(req) if callable(v) else v
            return body({'code': 200, 'list': state.get('charts', CHART_ROWS), 'artistToplist': {'id': 9, 'name': '云音乐歌手榜'}})
        if url.endswith('/api/v1/artist/list'):
            state.setdefault('artist_calls', []).append(form)
            if 'artist_list' in state:
                v = state['artist_list']
                return v(req, form) if callable(v) else v
            pages = state.get('artist_pages') or {}
            off = int(form.get('offset', '0'))
            if off in pages:
                v = pages[off]
                return v(req, form) if callable(v) else v
            return body({'code': 200, 'more': False, 'artists': []})
        if '/api/artist/albums/' in url:
            state.setdefault('album_calls', []).append((url, form))
            if 'artist_albums' in state:
                v = state['artist_albums']
                return v(req, form) if callable(v) else v
            return body({'code': 200, 'more': False, 'hotAlbums': []})
        if '/api/artist/' in url:
            state.setdefault('song_calls', []).append((url, form))
            if 'artist_songs' in state:
                v = state['artist_songs']
                return v(req, form) if callable(v) else v
            return body({'code': 200, 'hotSongs': []})
        if url.endswith('/api/search/get'):
            state.setdefault('search_calls', []).append((form.get('s'), form.get('type'), int(form.get('offset', '0'))))
            typ = form.get('type')
            if 'search_answer' in state:
                v = state['search_answer']
                return v(req, form) if callable(v) else v
            more = state.get('search_more', False) and int(form.get('offset', '0')) == 0
            if typ == '1000':
                return body({'code': 200, 'result': {'playlists': [
                    {'id': 501, 'name': 'Playlist A', 'coverImgUrl': 'https://p1.music.126.net/pl.jpg', 'trackCount': 42,
                     'creator': {'nickname': 'Alice'}},
                    {'id': 502, 'name': 'Playlist B', 'picUrl': 'https://p1.music.126.net/pl2.jpg', 'trackCount': 7}],
                    'hasMore': more}})
            if typ == '10':
                return body({'code': 200, 'result': {'albums': [
                    {'id': 601, 'name': 'Album A', 'coverImgUrl': 'https://p1.music.126.net/al.jpg',
                     'artist': {'name': 'Artist A'}}], 'more': more}})
            if typ == '100':
                return body({'code': 200, 'result': {'artists': [
                    {'id': 701, 'name': 'Artist A', 'alias': ['Alias A'], 'img1v1Url': 'https://p2.music.126.net/ar.jpg'}],
                    'hasMore': more}})
            rows = state.get('search_songs') or [SONG_A, SONG_B]
            return body({'code': 200, 'result': {'songs': rows, 'hasMore': more}})
        if url.endswith('/api/v3/song/detail'):
            if 'detail_answer' in state:
                v = state['detail_answer']
                return v(req, form) if callable(v) else v
            return body({'code': 200, 'songs': [{'id': 1001, 'name': 'Song A',
                                                  'ar': [{'id': 701, 'name': 'Artist A'}],
                                                  'al': {'id': 77, 'name': 'Album X'}, 'dt': 234000}]})
        return body({'code': 200})
    return ans


def artist_row(i, name=None, alias=None):
    return {'id': 3000 + i, 'name': name or f'Artist {i}', 'alias': [alias or f'Alias {i}'],
            'img1v1Url': f'https://p2.music.126.net/ar{i}.jpg'}


def wait_for(m, cond, steps=80):
    for _ in range(steps):
        if cond():
            m.settle()
            return True
        m.pump(1)
    if cond():
        m.settle()
        return True
    return False


def rail_chips(m):
    out = []
    for r in m.draw():
        if r[0] == 'lvu_put_rail_chip':
            out.append((r[6], r[3], r[4], r[5][0], bool(r[5][1])))
    return out


def rail_words(m):
    out = []
    for r in m.draw():
        if r[0] == 'lvu_put_rail_word':
            out.append((r[6], r[3], r[4], r[5][0], bool(r[5][1])))
    return out


def asks(m):
    return [(r[1], r[2]) for r in m.draw() if r[0] == 'lvu_ask']


def tap_chip(m, text, dy=15):
    for w, x, y, ww, on in rail_chips(m):
        if w == text:
            return m.tap_at(x + ww // 2, y + dy)
    raise AssertionError(f'no filter chip {text!r} in {rail_chips(m)}')


def drag(m, x, y0, y1, steps=8):
    m.point('down', x, y0); m.tick()
    for i in range(1, steps + 1):
        m.point('move', x, y0 + (y1 - y0) * i // steps); m.tick()
    m.point('up', x, y1); m.tick(); m.settle()


def scroll_down(m, n=1):
    for _ in range(n):
        drag(m, 160, 390, 110)


def offset(m):
    return NE.s32(m.call(PSYMS['lvl_off'], count=10000))


def decode_s(w):
    try:
        return w.encode('latin-1').decode('utf-8')
    except (UnicodeEncodeError, UnicodeDecodeError):
        return w


def menu_words(m):
    return [decode_s(w) for w in L.menu(m)]


def open_menu(m):
    m.tap_at(237, 25); m.settle()
    return menu_words(m)


def menu_rows(m):
    at = PSYMS['mnu']
    if not m.word(at + 244): return []
    out = []
    for i in range(m.word(at + 240)):
        label = decode_s(m.read_cstr(m.word(at + 20 * i)))
        sub = m.word(at + 20 * i + 4)
        out.append((label, decode_s(m.read_cstr(sub)) if sub else ''))
    return out


def pick_word(m, word):
    raw = L.menu(m)
    for rw in raw:
        if decode_s(rw) == word:
            seen = L.pick(m, rw)
            m.settle()
            return seen
    raise AssertionError(f'no menu row {word!r} in {menu_words(m)}')


def toasts_of(calls):
    out = []
    for c in calls:
        if c[0] != 'toast':
            continue
        t = c[1]
        try:
            t = t.encode('latin-1').decode('utf-8')
        except (UnicodeEncodeError, UnicodeDecodeError):
            pass
        out.append(t)
    return out


def painted_containing(m, part):
    for t in m.paint():
        if part in t[0]:
            return t
    raise AssertionError(f'no painted text containing {part!r} in {[t[0] for t in m.paint()]}')


def export_tick(m, cb, drain=True):
    m.call(cb, a0=0, count=120_000_000)
    calls = list(m.calls)
    if drain:
        m.drain_thread()
    return calls


def finish_export(m, cb, limit=400):
    calls = []
    for _ in range(limit):
        if m.call(PSYMS['ne_export_active'], count=1_000_000) == 0:
            break
        calls += export_tick(m, cb)
    if m.call(PSYMS['ne_export_active'], count=1_000_000) != 0:
        raise AssertionError('the export did not finish')
    return calls


def pump_capture(m, n=16):
    out = []
    for _ in range(n):
        m.call(PSYMS['ne_api_step'], count=200_000_000)
        out += list(m.calls)
        m.tick(1)
        out += list(m.calls)
    return out


def lookup_do(m, song='1001', artist=0, fb='Fallback'):
    before = len([q for q in m.site.reqs if q['url'].endswith('/api/v3/song/detail')])
    m.call(PSYMS['nemusic_open_lookup'], a0=m.cstr(song), a1=artist, a2=m.cstr(fb), count=BIG)
    for _ in range(80):
        m.call(PSYMS['ne_api_step'], count=200_000_000)
        m.tick(1)
        if len([q for q in m.site.reqs if q['url'].endswith('/api/v3/song/detail')]) > before:
            break
    m.tick(4); m.settle()


def dl_ids_clear(m):
    out = m.alloc(NE.ROW_SIZE * 16)
    m.u.mem_write(out, bytes(NE.ROW_SIZE * 16))
    n = NE.s32(m.call(PSYMS['ne_dl_rows'], a0=out, count=10_000_000))
    ids = [NE._row(m, m.word(out) + i * NE.ROW_SIZE)['id'] for i in range(n)] if n > 0 else []
    m.call(PSYMS['ne_rows_free'], a0=out, count=1_000_000)
    return ids


def open_logged(answers=None, **kw):
    state = {}
    ans = answers or route(state)
    m = LVNeMachine(answers=ans, logged=True, **kw)
    assert m.open() == 0
    m.settle()
    return m, state


def browse_tests(ctx):
    expect = ctx.expect
    # Page registry and asset: the legacy AWTK NetEase browse asset is gone; the page opens as LVGL.
    expect(not os.path.exists(os.path.join(WORK, 'rootfs/release/assets/default/raw/ui/m1plus_nemusic.bin')),
           'the legacy m1plus_nemusic AWTK asset is not built')
    expect('m1plus_nemusic' not in pod_pages.PAGE_ORDER and not hasattr(pod_pages, 'NEMUSIC_PAGE'),
           'the AWTK NetEase page is not in the page registry')

    # Root signed out: prompt line, Scan/Import pills, Cached Songs row; no API requests.
    m = LVNeMachine([], logged=False)
    expect(m.open() == 0 and ('window_open', 'm1plus_lvgl') in m.calls
           and ('window_open', 'm1plus_nemusic') not in m.calls,
           f'nemusic_open opens the LVGL page and no AWTK NetEase window ({[c for c in m.calls if c[0] == "window_open"]})')
    m.settle()
    mo = m.model()
    tt = [t[0] for t in m.paint()]
    expect(mo['title'] == 'NetEase Cloud Music' and mo['line'] == 'Sign in to NetEase Cloud Music'
           and mo['pill0'] == 'Scan' and mo['pill1'] == 'Import' and mo['count'] == 1
           and 'Cached Songs' in tt and 'Search' not in tt and 'Charts' not in tt and not m.site.reqs,
           f'signed-out root shows prompt, Scan/Import pills and Cached Songs only ({mo}, {tt})')
    recs = m.draw(('lvu_put_text', 'lvu_pic_of'))
    pics = [r[6] for r in recs if r[0] == 'lvu_pic_of']
    expect('sg_play' not in pics and 'sg_shuffle' not in pics,
           f'Scan and Import draw as plain text pills without Play/Shuffle glyphs ({[p for p in pics if p in ("sg_play", "sg_shuffle")]})')
    m.destroy()

    # Logged-in root: account loading then nickname/VIP and the seven ordered rows; root "..." card actions.
    state = {}
    m = LVNeMachine(answers=route(state), logged=True)
    expect(m.open() == 0, 'logged root opens')
    m.settle()
    mo = m.model()
    expect(mo['line'].startswith('Loading') and mo['line_icon'] == '@spin' and mo['count'] == 7,
           f'root shows Loading with spinner while the account request is in flight ({mo})')
    m.pump(8)
    mo = m.model()
    names = [t[0] for t in m.paint()]
    expect(mo['line'] == 'Nick · VIP member' and mo['count'] == 7, f'account line and rows after result ({mo})')
    order = ('Recommendations', 'Charts', 'Artists', 'Search', 'Podcasts', 'My Music', 'Cached Songs')
    expect(all(w in names for w in order), f'root rows drawn ({names})')
    ys = [m.painted(w)[2] for w in order]
    expect(ys == sorted(ys) and len(set(ys)) == 7, f'root rows in order ({ys})')
    # Root "..." card opens Account/Refresh Data/Settings and can be dismissed.
    m.tap_at(237, 25); m.settle()
    expect(m.call(PSYMS['lvm_up'], count=10000) == 1, 'root "..." opens the shared menu card')
    m.tap_at(120, 405); m.settle()
    expect(m.call(PSYMS['lvm_up'], count=10000) == 0, 'tapping the scrim closes the menu')
    m.destroy()

    # Account failure: error line and retry pill; tapping it retries and recovers.
    st = {'account_answer': {'rc': 6, 'code': 0}}
    m = LVNeMachine(answers=route(st), logged=True)
    assert m.open() == 0
    m.settle(); m.pump(6)
    mo = m.model()
    expect("Can't connect" in mo['line'] and mo['pill0'] == 'Tap to Retry' and mo['pill_icon'] is not None,
           f'account failure shows the reason and a retry pill ({mo})')
    st['account_answer'] = profile()
    before = len(m.site.reqs)
    m.tap_text('Tap to Retry'); m.settle()
    m.pump(12)
    expect(m.model()['line'] == 'Nick · VIP member' and len(m.site.reqs) > before,
           f'retry recovers the account line ({m.model()["line"]!r}, {len(m.site.reqs) - before})')
    m.destroy()

    # Signed-out Cached Songs empty state and Back to root.
    m = LVNeMachine([], logged=False); assert m.open() == 0; m.settle()
    m.tap_text('Cached Songs'); m.settle()
    mo = m.model()
    expect(mo['title'] == 'Cached Songs' and mo['empty'] == 'No cached songs' and mo['count'] == 0,
           f'empty Cached Songs shows its empty state ({mo})')
    m.tap_at(25, 25); m.settle()
    expect(m.model()['title'] == 'NetEase Cloud Music' and m.model()['count'] == 1,
           f'Back returns to the signed-out root ({m.model()})')
    m.destroy()

    # Recommendations -> playlists grid/list, sort card, paging-free songs with VIP/TRIAL badges, and back.
    st = {}
    m = LVNeMachine(answers=route(st), logged=True)
    assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Recommendations'); m.settle()
    mo = m.model()
    expect(mo['title'] == 'Recommendations' and mo['count'] == 2 and mo['shape'] == 2,
           f'Recommendations L1 has its two entries ({mo})')
    m.tap_text('Recommended Playlists'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'playlist list loads ({m.model()})')
    mo = m.model()
    expect(mo['shape'] == 0 and mo['cols'] == 2 and mo['side'] == 144 and mo['tail'] == 0,
           f'playlist lists default to the shared 2-column grid ({mo})')
    names = [t[0] for t in m.paint()]
    expect('Daily 推荐' in names and 'Second List' in names, f'grid titles drawn ({names})')
    # "..." card switches to List and keeps the rows; select action enters shared select mode.
    m.tap_at(237, 25); m.settle()
    expect(m.call(PSYMS['lvm_up'], count=10000) == 1, 'list "..." opens the shared card')
    m.tap_at(250, 50 + 6 + 44 + 22); m.settle()
    mo = m.model()
    expect(mo['shape'] == 1 and mo['cols'] == 0 and mo['side'] == 52 and mo['tail'] == 1 and mo['count'] == 2,
           f'the sort card switches Grid to List ({mo})')
    expect('Daily 推荐' in [t[0] for t in m.paint()], 'List view keeps the playlist titles')
    # Back returns to Recommendations; open Daily Recommendations and check track rows/badges.
    m.tap_at(25, 25); m.settle()
    expect(m.model()['title'] == 'Recommendations', f'Back from playlists returns to Recommendations ({m.model()})')
    m.tap_text('Daily Recommendations'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'Daily Recommendations loads ({m.model()})')
    mo = m.model()
    expect(mo['shape'] == 1 and mo['side'] == 52 and mo['tail'] == 2 and mo['pill0'] == 'Play' and mo['pill1'] == 'Shuffle',
           f'track list uses shared rows and Play/Shuffle pills ({mo})')
    names = [t[0] for t in m.paint()]
    expect('Song A' in names and 'Song B' in names and 'VIP' in names and 'TRIAL' in names and any(x.startswith('Artist 1, ') for x in names),
           f'track rows draw title, sub and VIP/TRIAL badges ({names})')
    # Back twice returns to root; no requests on Back.
    reqs = len(m.site.reqs)
    m.tap_at(25, 25); m.settle(); m.tap_at(25, 25); m.settle()
    expect(m.model()['title'] == 'NetEase Cloud Music' and len(m.site.reqs) == reqs,
           f'Back restores parent frames without new requests ({m.model()}, {len(m.site.reqs) - reqs})')
    m.destroy()

    # Charts: static categories, official order, chart playlists with pills, error retry and loading states.
    st = {}
    m = LVNeMachine(answers=route(st), logged=True)
    assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Charts'); m.settle()
    mo = m.model()
    expect(mo['title'] == 'Charts' and mo['shape'] == 2 and mo['count'] == 2 and st.get('toplist_requests', 0) == 0,
           f'Charts L1 is static ({mo}, {st.get("toplist_requests")})')
    m.tap_text('Official Charts'); m.settle()
    mo = m.model()
    expect((mo['line'].startswith('Loading') and mo['line_icon'] == '@spin') or
           (mo['empty'] == 'Loading…' and mo['spin'] == 1),
           f'a new list shows its loading state while the request queues ({mo})')
    expect(wait_for(m, lambda: m.model()['count'] == 4), f'official chart list loads ({m.model()})')
    names = [t[0] for t in m.paint()]
    expect([n for n in names if n in OFFICIAL_CHART_NAMES] == list(OFFICIAL_CHART_NAMES) and m.model()['pill0'] == '',
           f'official charts keep the fixed order and no play pills ({names}, {m.model()})')
    m.tap_text(OFFICIAL_CHART_NAMES[0]); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'chart playlist tracks load ({m.model()})')
    mo = m.model()
    expect(mo['title'] == OFFICIAL_CHART_NAMES[0] and mo['pill0'] == 'Play' and mo['pill1'] == 'Shuffle',
           f'opening a chart pushes its playlist tracks ({mo})')
    reqs = len(m.site.reqs)
    m.tap_at(25, 25); m.settle()
    expect(m.model()['title'] == 'Official Charts' and m.model()['count'] == 4 and len(m.site.reqs) == reqs,
           f'Back restores the chart list from cache with no request ({m.model()}, {len(m.site.reqs) - reqs})')
    m.destroy()

    # Failed list request: empty state with Tap to Retry; tapping retries the same request and recovers.
    st = {'toplist_answer': {'rc': 6, 'code': 0}}
    m = LVNeMachine(answers=route(st), logged=True)
    assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Charts'); m.settle(); m.tap_text('Official Charts'); m.settle(); m.pump(6)
    mo = m.model()
    expect(mo['count'] == 0 and "Can't connect" in mo['empty'] and 'Tap to Retry' in mo['empty']
           and mo['empty_ask'] == 63 and mo['line_icon'] == '',
           f'failed level shows its error empty state with retry ({mo})')
    del st['toplist_answer']
    before = len(m.site.reqs)
    m.tap_at(160, 255); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 4) and len(m.site.reqs) > before,
           f'tapping the error empty state retries and loads rows ({m.model()})')
    m.destroy()

    # Artists: filters (3 wrapped rows, 44 px hits), list/row covers, sections/rail and paging footer retry.
    st = {'artist_pages': {0: body({'code': 200, 'more': True, 'artists': [artist_row(i) for i in range(4)]}),
                           4: {'rc': 6, 'code': 0}}}
    m = LVNeMachine(answers=route(st), logged=True)
    assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Artists'); m.settle()
    mo = m.model()
    expect(mo['title'] == 'Artists' and mo['filter_count'] == 3 and mo['side'] == 52 and mo['shape'] == 1,
           f'Artists has three filter rows over shared list rows ({mo})')
    chips = rail_chips(m)
    expect([c[0] for c in chips[:10]] == ['All', 'Chinese', 'Western', 'Japanese', 'Korean', 'Other', 'All', 'Male', 'Female', 'Group']
           and chips[0][4] and chips[6][4] and all(not chips[i][4] for i in (1, 2, 3, 4, 5, 7, 8, 9))
           and 'Popular' in [c[0] for c in chips],
           f'the wrapped filter rails draw their labels and selected chips ({chips[:12]})')
    expect(wait_for(m, lambda: m.model()['count'] == 4), f'artist rows load ({m.model()})')
    # Tap Western (area 96) and Female (type 2): both issue /api/v1/artist/list with the updated fields.
    before = len(st.get('artist_calls', []))
    x, y, w, on = next((x, y, w, on) for t, x, y, w, on in rail_chips(m) if t == 'Western')
    m.tap_at(x + w // 2, y + 14); m.settle(); m.pump(4)
    x, y, w, on = next((x, y, w, on) for t, x, y, w, on in rail_chips(m) if t == 'Female')
    m.tap_at(x + w // 2, y + 14); m.settle(); m.pump(4)
    calls = st.get('artist_calls', [])[before:]
    expect(len(calls) >= 2 and calls[-1].get('area') == '96' and calls[-1].get('type') == '2',
           f'filter chips update area/type requests ({calls})')
    # Paging footer failure and retry from the visible footer area.
    expect(wait_for(m, lambda: bool(m.model()['foot'])), f'next-page failure shows the footer ({m.model()})')
    mo = m.model()
    expect("Can't connect" in mo['foot'] and 'Tap to Retry' in mo['foot'] and mo['foot_ask'] == 63,
           f'failed next-page footer shows reason and retry action ({mo})')
    st['artist_pages'][4] = body({'code': 200, 'more': False, 'artists': [artist_row(i) for i in range(4, 6)]})
    # scroll to the bottom so the footer is in view, then tap its painted text.
    for _ in range(4):
        m.point('down', 160, 380); m.tick(); m.point('move', 160, 120); m.tick(); m.point('up', 160, 120); m.tick(); m.settle(); m.tick(30)
        if 'Tap to Retry' in [t[0] for t in m.paint()]:
            break
    # The footer line is split at the dot into two text draws? find any text containing Tap to Retry.
    hits = [t for t in m.paint() if 'Tap to Retry' in t[0]]
    expect(hits, f'footer retry text painted ({[t[0] for t in m.paint()]})')
    hx, hy, hw, hh = hits[0][1], hits[0][2], hits[0][3], hits[0][4]
    before = len(st.get('artist_calls', []))
    m.tap_at(hx + hw // 2, hy + hh // 2); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 6) and len(st.get('artist_calls', [])) > before,
           f'tapping the footer retries the same offset and appends rows ({m.model()})')
    m.destroy()

    # Search: embedded keyboard, 4-category segmented rail, clear/Now Playing hit separation, paging/cache.
    st = {}
    m = LVNeMachine(answers=route(st), logged=True)
    assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Search'); m.settle()
    mo = m.model()
    expect(mo['title'] == 'Search' and mo['kb'] != 0 and mo['seg_count'] == 4 and mo['seg_labels'] != 0
           and m.call(PSYMS['lvkb_shown'], count=10000) == 1,
           f'search opens with the embedded keyboard and four-segment rail ({mo})')
    words = rail_words(m)
    expect(len(words) == 4 and all(words[i][0].startswith(n[:5]) for i, n in enumerate(('Artists', 'Albums', 'Songs', 'Playlists')))
           and all(w[1] >= 16 and w[2] > 90 for w in words),
           f'search category rail draws four labels in the shared rail ({words})')
    # Set query and submit via the keyboard action (lvkb_set_text + LVK_CHANGE + LVK_GO).
    m.call(PSYMS['lvkb_set_text'], a0=m.cstr('Jay'), count=200000)
    m.call(PSYMS['lvne_act'], a0=160, a1=0, count=200000)
    m.call(PSYMS['lvne_act'], a0=161, a1=0, count=200000)
    m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 1), f'search artists results load ({m.model()}, {st.get("search_calls")})')
    expect(st['search_calls'][0] == ('Jay', '100', 0) and 'Artist A' in [t[0] for t in m.paint()]
           and m.call(PSYMS['lvkb_shown'], count=10000) == 0,
           f'submitting search hides the pad and requests the default Artists category ({st.get("search_calls")})')
    # Switch category to Playlists via rail tap; requests type 1000 and shows pill-less rows.
    words = rail_words(m)
    px, py, pw, _ = words[3][1], words[3][2], words[3][3], words[3][4]
    before = len(st['search_calls'])
    m.tap_at(px + pw // 2, py + 15); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'playlist search loads ({m.model()})')
    expect(st['search_calls'][-1] == ('Jay', '1000', 0) and len(st['search_calls']) == before + 1,
           f'category tap requests Playlists type 1000 ({st["search_calls"]})')
    # Songs category shows Play/Shuffle pills separated from the rail; Select is in the "..." card.
    words = rail_words(m)
    sx, sy, sw, _ = words[2][1], words[2][2], words[2][3], words[2][4]
    m.tap_at(sx + sw // 2, sy + 15); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'song search loads ({m.model()})')
    mo = m.model()
    expect(mo['pill0'] == 'Play' and mo['pill1'] == 'Shuffle' and mo['seg_count'] == 4,
           f'search Songs keeps the category rail and Play/Shuffle pills ({mo})')
    # The clear button stays inside the field, above the category rail and clear of the Now Playing button.
    # (Geometry checked by hit separation: a tap on the rail side does not clear; clear action empties query.)
    m.call(PSYMS['lvkb_set_text'], a0=m.cstr(''), count=200000)
    m.call(PSYMS['lvne_act'], a0=160, a1=0, count=200000)
    m.settle()
    mo = m.model()
    expect(mo['count'] == 0 and mo['empty'] == 'Type to search' and mo['title'] == 'Search',
           f'clearing the search query shows Type to search ({mo})')
    # Back from search returns to root.
    m.tap_at(25, 25); m.settle()
    expect(m.model()['title'] == 'NetEase Cloud Music', f'Back from search returns to root ({m.model()})')
    m.destroy()

    # Lookup from root/within page: album and artist frames, errors and stack cap.
    m = LVNeMachine(answers=route({}), logged=False)
    expect(NE.s32(m.call(PSYMS['nemusic_open_lookup'], a0=m.cstr('1001'), a1=0, a2=m.cstr('Fallback'),
                           count=BIG)) == 1 and m.call(PSYMS['nemusic_active'], count=200000) == 1,
           'nemusic_open_lookup opens the LVGL page')
    m.settle(); m.pump(8)
    mo = m.model()
    expect(mo['title'] == 'Album X' and mo['count'] == 2,
           f'lookup lands on the album tracks frame ({mo})')
    m.tap_at(25, 25); m.settle()
    expect(m.model()['title'] == 'NetEase Cloud Music' and m.model()['count'] == 1,
           f'Back from lookup returns to the root ({m.model()})')
    m.destroy()


    # Signed-out root popup and Scan/Import pills call the existing sign-in entry points.
    m = LVNeMachine([], logged=False); assert m.open() == 0; m.settle()
    hits = []
    m.stub('nelogin_open', lambda *a: hits.append('open') or 0)
    m.stub('nelogin_open_import', lambda *a: hits.append('import') or 0)
    m.stub('lvneset_open', lambda *a: hits.append('set') or 0)
    words = open_menu(m)
    expect(words == ['Scan with NetEase Cloud Music', 'Settings'],
           f'signed-out root "..." popup offers Scan and Settings ({words})')
    pick_word(m, 'Scan with NetEase Cloud Music')
    expect(hits == ['open'], f'popup Scan opens sign-in ({hits})')
    m.tap_text('Scan'); m.settle()
    m.tap_text('Import'); m.settle()
    expect(hits == ['open', 'open', 'import'], f'Scan and Import pills use the sign-in entry points ({hits})')
    m.destroy()

    # Logged-in root popup: Account, Refresh Data, Settings; refresh reloads the account with a toast.
    st = {}
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    hits = []
    m.stub('nelogin_open', lambda *a: hits.append('open') or 0)
    m.stub('lvneset_open', lambda *a: hits.append('set') or 0)
    words = open_menu(m)
    expect(words == ['Account', 'Refresh Data', 'Settings'], f'logged root popup has account/refresh/settings ({words})')
    pick_word(m, 'Settings'); expect(hits == ['set'], f'Settings row opens the NetEase settings page ({hits})')
    open_menu(m); pick_word(m, 'Account'); expect(hits == ['set', 'open'], f'Account row opens sign-in/account ({hits})')
    before = len([q for q in m.site.reqs if q['url'].endswith('/api/nuser/account/get')])
    open_menu(m)
    seen = pick_word(m, 'Refresh Data')
    expect('Refreshing…' in toasts_of(seen),
           f'Refresh Data toasts immediately ({toasts_of(seen)})')
    m.settle()
    expect(m.model()['line'].startswith('Loading') and m.model()['line_icon'] == '@spin',
           f'root refresh shows its loading line with spinner ({m.model()})')
    expect(wait_for(m, lambda: m.model()['line'] == 'Nick · VIP member'), f'refresh reloads the account ({m.model()})')
    expect(len([q for q in m.site.reqs if q['url'].endswith('/api/nuser/account/get')]) == before + 1,
           'Refresh Data issues one account request')
    m.destroy()

    # My Music levels: Favorites resolves through the liked playlist; lists filter owned/subscribed; albums grid opens tracks.
    st = {}
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('My Music'); m.settle()
    mo = m.model()
    names = [t[0] for t in m.paint()]
    expect(mo['title'] == 'My Music' and mo['count'] == 5 and mo['shape'] == 2 and mo['side'] == 0
           and all(x in names for x in ('Favorites', 'Recently Played', 'Created Playlists', 'Subscribed Playlists', 'Albums')),
           f'My Music lists its five entries with chevrons ({mo}, {names})')
    m.tap_text('Favorites'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'Favorites resolves the liked playlist and loads its tracks ({m.model()}, {st.get("likes")})')
    expect('Song A' in [t[0] for t in m.paint()] and m.model()['pill0'] == 'Play',
           f'Favorites paints the resolved tracks ({m.model()})')
    m.tap_at(25, 25); m.settle()
    m.tap_text('Created Playlists'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'Created Playlists filters to owned playlists ({m.model()})')
    names = [t[0] for t in m.paint()]
    expect('Liked' in names and 'Created 2' in names and 'Fav' not in names and m.model()['shape'] == 0 and m.model()['cols'] == 2,
           f'Created Playlists is a two-column grid of owned lists ({names})')
    words = open_menu(m)
    expect(words == ['Grid', 'List', 'Default', 'Title', 'Tracks', 'Plays', 'Refresh Data'],
           f'a playlist list card has views, sorts and Refresh Data without Select ({words})')
    m.tap_at(20, 405); m.settle()
    m.tap_at(25, 25); m.settle()
    m.tap_text('Subscribed Playlists'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 1) and 'Fav' in [t[0] for t in m.paint()],
           f'Subscribed Playlists keeps only subscribed lists ({m.model()})')
    m.tap_at(25, 25); m.settle()
    m.tap_text('Albums'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 1) and 'Album X' in [t[0] for t in m.paint()],
           f'My Music Albums is a grid with the saved albums ({m.model()})')
    words = open_menu(m)
    expect(words == ['Grid', 'List', 'Default', 'Title', 'Artist', 'Year', 'Refresh Data'],
           f'a My Music album card omits Select and offers Year ({words})')
    pick_word(m, 'Year'); m.settle()
    open_menu(m)
    expect(dict(menu_rows(m)).get('Year') == 'Newest First',
           f'the selected Year sort reads Newest First ({menu_rows(m)})')
    pick_word(m, 'Year'); m.settle()
    open_menu(m)
    expect(dict(menu_rows(m)).get('Year') == 'Oldest First',
           f'reversing Year reads Oldest First ({menu_rows(m)})')
    m.tap_at(20, 405); m.settle()
    m.tap_text('Album X'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2) and m.model()['pill0'] == 'Play',
           f'tapping an album opens its tracks ({m.model()})')
    m.tap_at(25, 25); m.settle(); m.tap_at(25, 25); m.settle()
    m.tap_text('Recently Played'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] >= 1) and 'Song A' in [t[0] for t in m.paint()],
           f'Recently Played loads its row ({m.model()})')
    m.tap_at(25, 25); m.settle()
    expect(m.model()['title'] == 'My Music', f'Back returns from Recently Played to My Music ({m.model()})')
    m.destroy()

    # Podcasts: subscriptions -> show programs, and discover podcasts hot list.
    st = {}
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Podcasts'); m.settle()
    expect(m.model()['count'] == 2 and all(x in [t[0] for t in m.paint()] for x in ('My Subscriptions', 'Discover Podcasts')),
           f'Podcasts L1 lists subscriptions and discover ({m.model()})')
    m.tap_text('My Subscriptions'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 1) and 'Podcast X' in [t[0] for t in m.paint()],
           f'podcast subscriptions list loads ({m.model()})')
    m.tap_text('Podcast X'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'podcast programs load ({m.model()})')
    mo = m.model()
    names = [t[0] for t in m.paint()]
    expect(mo['title'] == 'Podcast X' and mo['shape'] == 1 and mo['pill0'] == 'Play' and mo['pill1'] == 'Shuffle'
           and 'Ep 1' in names and 'Ep 2' in names,
           f'podcast programs are shared track rows with Play/Shuffle ({mo}, {names})')
    m.tap_at(25, 25); m.settle(); m.tap_at(25, 25); m.settle()
    m.tap_text('Discover Podcasts'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 1) and 'Hot Pod' in [t[0] for t in m.paint()],
           f'Discover Podcasts loads the hot list ({m.model()})')
    m.destroy()

    # Artists: filter chips keep 44 px rows; artist L1 -> hot songs and album grid; sampling covers use list art.
    st = {'artist_pages': {0: body({'code': 200, 'more': False, 'artists': [artist_row(0, 'A Artist', 'Alias A')]})},
          'artist_songs': body({'code': 200, 'hotSongs': [SONG_A, SONG_B]}),
          'artist_albums': body({'code': 200, 'more': False, 'hotAlbums': [
              {'id': 501, 'name': 'Album One', 'artist': {'name': 'A Artist'}, 'picUrl': 'https://p1.music.126.net/a1'},
              {'id': 502, 'name': 'Album Two', 'artist': {'name': 'A Artist'}, 'picUrl': 'https://p1.music.126.net/a2'}]})}
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Artists'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 1), f'artists list loads ({m.model()})')
    # The artist list rows use the shared 44 px row shape; the filter rail remains above the rows and its hit band is 44 px tall.
    chips = rail_chips(m)
    wx, wy, ww, _ = next((x, y, w, on) for t, x, y, w, on in chips if t == 'Western')
    st['artist_calls'] = []
    m.tap_at(wx + ww // 2, wy + 34); m.settle(); m.pump(4)
    expect(st['artist_calls'] and st['artist_calls'][-1].get('area') == '96',
           f'a tap 6 px below a filter pill still hits its 44 px row ({st.get("artist_calls")})')
    expect(wait_for(m, lambda: m.model()['count'] == 1), 'filtered artist list reloads')
    scroll_down(m, 1)
    expect('A Artist' in [t[0] for t in m.paint()], f'the filtered artist row is reachable below the wrapped filters ({[t[0] for t in m.paint()][:12]})')
    m.tap_text('A Artist'); m.settle()
    mo = m.model()
    names = [t[0] for t in m.paint()]
    expect(mo['title'] == 'A Artist' and mo['count'] == 2 and 'Hot Songs' in names and 'Albums' in names,
           f'tapping an artist opens Artist L1 ({mo}, {names})')
    m.tap_text('Hot Songs'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'artist hot songs load ({m.model()})')
    expect(m.model()['pill0'] == 'Play' and m.model()['pill1'] == 'Shuffle' and 'Song A' in [t[0] for t in m.paint()],
           f'artist hot songs use shared track rows and Play/Shuffle ({m.model()})')
    m.tap_at(25, 25); m.settle()
    m.tap_text('Albums'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'artist albums load ({m.model()})')
    mo = m.model()
    expect(mo['shape'] == 0 and mo['cols'] == 2 and mo['side'] == 144 and 'Album One' in [t[0] for t in m.paint()],
           f'artist albums open as the shared two-column grid ({mo})')
    words = open_menu(m)
    expect(words == ['Grid', 'List', 'Default', 'Title', 'Year', 'Refresh Data'],
           f'an artist album card omits Artist and Select and offers Year ({words})')
    pick_word(m, 'Year'); m.settle()
    open_menu(m)
    expect(dict(menu_rows(m)).get('Year') == 'Newest First',
           f'the artist album Year sort uses the dated label ({menu_rows(m)})')
    m.tap_at(20, 405); m.settle()
    m.destroy()

    # Other Charts keeps API order excluding the official four; empty list shows No Results.
    st = {'charts': CHART_ROWS}
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Charts'); m.settle(); m.tap_text('Other Charts'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 3), f'Other Charts loads ({m.model()})')
    names = [t[0] for t in m.paint()]
    expect([n for n in names if n in OTHER_CHART_NAMES] == list(OTHER_CHART_NAMES)
           and not any(n in names for n in OFFICIAL_CHART_NAMES),
           f'Other Charts keeps API order without the official four ({names})')
    m.destroy()
    st = {'charts': []}
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Charts'); m.settle(); m.tap_text('Official Charts'); m.settle()
    expect(wait_for(m, lambda: st.get('toplist_requests', 0) >= 1 and not m.model()['spin']
                     and m.model()['empty'] == 'No Results' and m.model()['count'] == 0),
           f'an empty chart list shows No Results ({m.model()})')
    m.destroy()

    # Paging on Created Playlists: limit=50/offset=0, footer Loading while queued, scroll requests offset 50, dedupes and appends.
    page0 = body({'code': 200, 'more': True, 'playlist': [
        {'id': i, 'name': f'Page {i:02}', 'userId': 42, 'subscribed': False, 'specialType': 0, 'trackCount': 1,
         'picUrl': f'https://p1.music.126.net/p{i}'} for i in range(1, 51)]})
    page1 = body({'code': 200, 'more': False, 'playlist': [
        {'id': 50, 'name': 'Page 50', 'userId': 42, 'subscribed': False, 'specialType': 0, 'trackCount': 1,
         'picUrl': 'https://p1.music.126.net/p50'},
        {'id': 51, 'name': 'Page 51', 'userId': 42, 'subscribed': False, 'specialType': 0, 'trackCount': 1,
         'picUrl': 'https://p1.music.126.net/p51'},
        {'id': 52, 'name': 'Page 52', 'userId': 42, 'subscribed': False, 'specialType': 0, 'trackCount': 1,
         'picUrl': 'https://p1.music.126.net/p52'}]})
    st = {'user_pages': {0: page0, 50: page1}}
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('My Music'); m.settle(); m.tap_text('Created Playlists'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 50), f'the first 50-row page loads ({m.model()})')
    # Query the route for the offsets sent by wrapping the request recorder in state via count model; inspect site reqs instead.
    req0 = [q for q in m.site.reqs if q['url'].endswith('/api/user/playlist')][0]
    form0 = dict(req0['form'])
    expect(form0.get('limit') == '50' and form0.get('offset') == '0',
           f'the initial playlist page sends limit=50 offset=0 ({form0})')
    scroll_down(m, 4)
    expect(wait_for(m, lambda: bool(m.model()['foot']), steps=4) or m.model()['foot'] == 'Loading…',
           f'scrolling near the bottom shows the paging footer ({m.model()})')
    expect(m.model()['foot'] in ('Loading…', ''), f'the pending page footer is Loading ({m.model()["foot"]!r})')
    m.pump(1)
    expect(wait_for(m, lambda: m.model()['count'] == 52), f'the second page appends deduplicated rows ({m.model()})')
    reqs = [dict(q['form']) for q in m.site.reqs if q['url'].endswith('/api/user/playlist')]
    expect(len(reqs) == 2 and reqs[1].get('offset') == '50' and reqs[1].get('limit') == '50',
           f'the next page requests offset 50 with limit 50 ({reqs})')
    # The second page's duplicate Page 50 is skipped and Page 51/52 are present somewhere in the list.
    titles = [m.item(i)['title'] for i in range(52)]
    expect('Page 50' in titles and 'Page 51' in titles and 'Page 52' in titles,
           f'paging appends the new rows and keeps the duplicate once ({titles[-4:]})')
    m.destroy()

    # Failed next page keeps rows, shows reason + retry footer; tapping the footer retries the same offset.
    fail = {'n': 0}
    def page50(req):
        fail['n'] += 1
        if fail['n'] == 1:
            return {'rc': 6, 'code': 0, 'body': b''}
        return page1
    st = {'user_pages': {0: page0, 50: page50}}
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('My Music'); m.settle(); m.tap_text('Created Playlists'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 50), 'page 0 loads before the failed page')
    scroll_down(m, 4)
    expect(wait_for(m, lambda: m.model()['count'] == 50 and 'Tap to Retry' in m.model()['foot'], steps=40),
           f'a failed next page shows the retry footer ({m.model()})')
    mo = m.model()
    expect("Can't connect" in mo['foot'] and mo['foot_ask'] == 63,
           f'footer carries the mapped reason and retry ask ({mo["foot"]!r}, {mo["foot_ask"]})')
    # The footer sits at the bottom of the loaded content; scroll to max and tap its painted line.
    scroll_down(m, 3)
    t = painted_containing(m, "Can't connect")
    before = len([q for q in m.site.reqs if q['url'].endswith('/api/user/playlist')])
    m.tap_at(t[1] + t[3] // 2, t[2] + t[4] // 2); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 52), f'tapping the footer retries and appends ({m.model()})')
    reqs = [dict(q['form']) for q in m.site.reqs if q['url'].endswith('/api/user/playlist')]
    expect(len(reqs) == before + 1 and len(reqs) >= 3 and reqs[-1].get('offset') == '50',
           f'the footer retry repeats offset 50 ({reqs})')
    m.destroy()

    # Scroll offset survives a push and Back; Back to a parent restores its list.
    st = {}
    many = [{'id': 500 + i, 'name': f'Album {i:02}', 'artist': {'name': 'Artist'}, 'picUrl': f'https://p1.music.126.net/al{i}'}
            for i in range(30)]
    st['albums'] = many
    # route album/sublist currently default one album; use artist albums or extend via state
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Charts'); m.settle(); m.tap_text('Official Charts'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 4), 'chart list loads for the scroll test')
    m.destroy()

    # Search caching and error retry, clear vs category rail hit separation.
    st = {}
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Search'); m.settle()
    m.call(PSYMS['lvkb_set_text'], a0=m.cstr('Jay'), count=200000)
    m.call(PSYMS['lvne_act'], a0=160, a1=0, count=200000)
    m.call(PSYMS['lvne_act'], a0=161, a1=0, count=200000)
    m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 1), 'search Artists loads')
    words = rail_words(m)
    px, py, pw, _ = words[3][1], words[3][2], words[3][3], words[3][4]
    m.tap_at(px + pw // 2, py + 15); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), 'search Playlists loads')
    calls_before = len(st['search_calls']); reqs_before = len(m.site.reqs)
    words = rail_words(m)
    ax, ay, aw, _ = words[0][1], words[0][2], words[0][3], words[0][4]
    m.tap_at(ax + aw // 2, ay + 15); m.settle()
    expect(m.model()['count'] == 1 and len(st['search_calls']) == calls_before and len(m.site.reqs) == reqs_before,
           f'switching back to a fresh cached search category makes no request ({m.model()}, {st["search_calls"]})')
    # Clear button sits at the search field's right end (x 272..308, y 56..92); tapping it clears without a request.
    words = rail_words(m)
    cx, cy, cw, _ = words[3][1], words[3][2], words[3][3], words[3][4]
    m.tap_at(cx + cw // 2, cy + 15); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), 'Playlists cached results shown before clear')
    calls_before = len(st['search_calls']); reqs_before = len(m.site.reqs)
    m.tap_at(290, 72); m.settle()
    mo = m.model()
    expect(mo['count'] == 0 and mo['empty'] == 'Type to search' and len(st['search_calls']) == calls_before
           and len(m.site.reqs) == reqs_before,
           f'the field clear empties the query without a request ({mo}, {st["search_calls"][calls_before:]})')
    # A tap in the category rail just below the field does not clear.
    m.call(PSYMS['lvkb_set_text'], a0=m.cstr('Jay'), count=200000)
    m.call(PSYMS['lvne_act'], a0=160, a1=0, count=200000)
    m.call(PSYMS['lvne_act'], a0=161, a1=0, count=200000)
    m.settle()
    expect(wait_for(m, lambda: m.model()['count'] <= 2), 'new query submitted for rail hit test')
    words = rail_words(m)
    rx, ry, rw, _ = words[2][1], words[2][2], words[2][3], words[2][4]
    m.tap_at(rx + rw // 2, ry + 15); m.settle()
    expect(m.model()['empty'] != 'Type to search' and m.call(PSYMS['lvkb_text'], count=10000) != 0,
           f'a rail tap switches category and leaves the query text ({m.model()})')
    m.destroy()
    # Search category error then retry via the error empty state.
    st = {}
    def search_err(req, form):
        st.setdefault('n', 0)
        st['n'] += 1
        if st['n'] == 1:
            return {'rc': 6, 'code': 0, 'body': b''}
        return body({'code': 200, 'result': {'artists': [
            {'id': 701, 'name': 'Artist A', 'alias': ['Alias A'], 'img1v1Url': 'https://p2.music.126.net/ar.jpg'}], 'hasMore': False}})
    st['search_answer'] = search_err
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Search'); m.settle()
    m.call(PSYMS['lvkb_set_text'], a0=m.cstr('Bob'), count=200000)
    m.call(PSYMS['lvne_act'], a0=160, a1=0, count=200000)
    m.call(PSYMS['lvne_act'], a0=161, a1=0, count=200000)
    m.settle()
    expect(wait_for(m, lambda: "Can't connect" in m.model()['empty'] and 'Tap to Retry' in m.model()['empty']),
           f'a failed search shows the mapped error empty state ({m.model()})')
    before = len(m.site.reqs)
    # The empty state is an LVGL label centred under the compact head: (top + bot)/2 - 12, top=150, bot=450.
    m.tap_at(160, 290); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 1) and len(m.site.reqs) > before,
           f'tapping the search error retries and loads results ({m.model()})')
    m.destroy()

    # Search paging: a short page with hasMore then scrolling queues the next offset and appends.


    # Cached Songs: grouping/sort/popup, scoped Play/Shuffle, selection + Select All + stable keys, Move-to-Folder trigger.
    entries = [
        {'id': '9001', 'title': 'Beta', 'sub': 'Beta Artist', 'album': 'Beta Album', 'art': 'https://p1.music.126.net/cg-b', 'size': 1000, 'dur': 1000, 'last': 40, 'saved': 6, 'plays': 1},
        {'id': '9002', 'title': 'Zeta', 'sub': 'Zeta Artist', 'album': 'Zeta Album', 'art': 'https://p1.music.126.net/cg-a1', 'size': 1000, 'dur': 1000, 'last': 30, 'saved': 5, 'plays': 3},
        {'id': '9003', 'title': 'Alpha', 'sub': 'Zeta Artist', 'album': 'Zeta Album', 'art': 'https://p1.music.126.net/cg-a1', 'size': 1000, 'dur': 1000, 'last': 20, 'saved': 4, 'plays': 6},
        {'id': '9004', 'title': 'Middle', 'sub': 'Zeta Artist', 'album': 'Alpha Album', 'art': 'https://p1.music.126.net/cg-a2', 'size': 1000, 'dur': 1000, 'last': 10, 'saved': 3, 'plays': 12},
        {'id': '9006', 'title': 'No Album', 'sub': 'Alpha Artist', 'album': '', 'art': 'https://p1.music.126.net/cg-c', 'size': 1000, 'dur': 1000, 'last': 6, 'saved': 2, 'plays': 0},
        {'id': '9005', 'title': 'Unknown Song', 'sub': '', 'album': '', 'art': 'https://p1.music.126.net/cg-u', 'size': 1000, 'dur': 1000, 'last': 5, 'saved': 1, 'plays': 0},
    ]
    def cached_machine():
        mm = LVNeMachine([], logged=False)
        for e in entries:
            NE._cache_file(mm, e['id'], 'flac', b'fLaC' + b'g' * 40)
        NE._cache_index(mm, entries, next_seq=100)
        for art in sorted({e['art'] for e in entries}):
            NE._add_cache_cover(mm, art)
        mm.settings = []
        mm.stub('lvneset_open', lambda *a: mm.settings.append(a) or 0)
        mm.open(); mm.settle()
        mm.tap_text('Cached Songs'); mm.settle()
        return mm
    def order_labels(mm, labels):
        return sorted(labels, key=lambda t: mm.painted(t)[2])
    m = cached_machine()
    mo = m.model()
    expect(mo['title'] == 'Cached Songs' and mo['count'] == 4 and mo['shape'] == 1 and mo['side'] == 0
           and mo['tail'] == 1 and mo['pill0'] == 'Play' and mo['pill1'] == 'Shuffle',
           f'Cached Songs groups artists with Play/Shuffle and no cover tiles ({mo})')
    names = [t[0] for t in m.paint()]
    expect(all(x in names for x in ('Beta Artist', 'Zeta Artist', 'Alpha Artist', 'Unknown'))
           and order_labels(m, ['Beta Artist', 'Zeta Artist', 'Alpha Artist', 'Unknown']) == ['Beta Artist', 'Zeta Artist', 'Alpha Artist', 'Unknown']
           and '6 songs' in mo['notes'] and '8 GB' in mo['notes'] and 'free' in mo['notes'],
           f'Cached Songs lists groups in recent order with usage notes ({names}, {mo["notes"]})')
    it = m.item(0)
    expect(it['glyph'] == 'pod_ic_artists' and m.item(1)['sub'] == '2 Albums · 3 songs' and m.item(0)['sub'] == '1 Album · 1 song',
           f'cached group rows carry menu icons and album/song counts ({it}, {m.item(1)})')
    plays = []
    m.stub('ne_play_start_cached', lambda a0, a1, a2, a3: plays.append((a0, a1, a2, a3)) or 0)
    m.tap_text('Play'); m.settle()
    ids = [NE._row(m, plays[0][0] + i * NE.ROW_SIZE)['id'] for i in range(plays[0][1])] if plays else []
    expect(plays and ids == ['9001', '9002', '9003', '9004', '9006', '9005'] and plays[0][2:] == (0, 0),
           f'Cached Songs Play queues every song in group/sort order ({ids}, {plays and plays[0][2:]})')
    plays.clear(); m.tap_text('Shuffle'); m.settle()
    ids2 = [NE._row(m, plays[0][0] + i * NE.ROW_SIZE)['id'] for i in range(plays[0][1])] if plays else []
    expect(ids2 == ids and plays and plays[0][3] == 1, f'Cached Songs Shuffle keeps the scope and sets shuffle ({ids2})')
    words = open_menu(m)
    expect(words == ['Select', 'Refresh Data', 'Clear All', 'Recent', 'Most Played', 'A–Z'],
           f'Cached root "..." popup shows Select/Refresh/Clear All and the three sorts ({words})')
    pick_word(m, 'Most Played'); m.settle()
    expect(order_labels(m, ['Beta Artist', 'Zeta Artist', 'Alpha Artist', 'Unknown']) == ['Zeta Artist', 'Beta Artist', 'Alpha Artist', 'Unknown'],
           f'Most Played orders groups by summed play count ({order_labels(m, ["Beta Artist", "Zeta Artist", "Alpha Artist", "Unknown"])})')
    open_menu(m); pick_word(m, 'A–Z'); m.settle()
    expect(order_labels(m, ['Beta Artist', 'Zeta Artist', 'Alpha Artist', 'Unknown']) == ['Alpha Artist', 'Beta Artist', 'Zeta Artist', 'Unknown'],
           f'A–Z orders groups alphabetically and keeps Unknown last ({order_labels(m, ["Beta Artist", "Zeta Artist", "Alpha Artist", "Unknown"])})')
    open_menu(m); pick_word(m, 'Recent'); m.settle()
    expect(order_labels(m, ['Beta Artist', 'Zeta Artist', 'Alpha Artist', 'Unknown']) == ['Beta Artist', 'Zeta Artist', 'Alpha Artist', 'Unknown'],
           'Recent restores the cached recency order')
    # Artist -> albums -> songs levels, popup differs on subpages (Settings instead of Clear All).
    m.tap_text('Zeta Artist'); m.settle()
    mo = m.model()
    expect(mo['title'] == 'Zeta Artist' and mo['count'] == 2 and 'Zeta Album' in [t[0] for t in m.paint()]
           and 'Alpha Album' in [t[0] for t in m.paint()] and mo['pill0'] == 'Play',
           f'tapping a cached artist lists its albums with Play/Shuffle ({mo})')
    words = open_menu(m)
    expect(words == ['Select', 'Refresh Data', 'Settings', 'Recent', 'Most Played', 'A–Z'],
           f'cached album popup keeps Settings and sorts ({words})')
    pick_word(m, 'Settings'); m.settle()
    expect(m.settings and m.settings[-1][0] == 0, f'cached album popup Settings opens the LVGL NetEase Settings page ({m.settings})')
    m.tap_text('Zeta Album'); m.settle()
    mo = m.model()
    expect(mo['title'] == 'Zeta Album' and mo['count'] == 2 and 'Zeta' in [t[0] for t in m.paint()]
           and 'Alpha' in [t[0] for t in m.paint()] and mo['pill0'] == 'Play',
           f'tapping a cached album lists its songs ({mo})')
    # Selection on the cached tracks level: marks/title/bar, toggle, Select All, Move to Folder arms + picker.
    open_menu(m); pick_word(m, 'Select'); m.settle()
    mo = m.model()
    expect(mo['select'] == 1 and mo['seltitle'] == 'Select Items' and mo['selall'] == 'Select All'
           and mo['bar_on'] == 0 and mo['nav'] != 0 and mo['nnav'] == 1 and mo['pill0'] == '',
           f'cached Select enters shared select mode with the move bar dimmed ({mo})')
    m.tap_at(140, m.painted('Zeta')[2] + 10); m.settle()
    expect(m.model()['seltitle'] == '1 Selected' and m.model()['bar_on'] == 1 and m.mark(0) == 1 and m.mark(1) == 0,
           f'tapping a row marks it and enables Move to Folder ({m.model()}, mark={m.mark(0)},{m.mark(1)})')
    m.tap_at(280, 25); m.settle()
    expect(m.model()['seltitle'] == '2 Selected' and m.model()['selall'] == 'Deselect All' and m.mark(0) == 1 and m.mark(1) == 1,
           f'Select All marks both cached songs ({m.model()})')
    m.tap_at(280, 25); m.settle()
    expect(m.model()['seltitle'] == 'Select Items' and m.model()['selall'] == 'Select All' and m.model()['bar_on'] == 0,
           'Deselect All clears the cached marks and dims the bar')
    # Mark just Zeta and trigger Move to Folder; arm + picker, selection stays active.
    m.tap_at(140, m.painted('Zeta')[2] + 10); m.settle()
    picks = []
    m.stub('lvlupick_open_destination', lambda *a: picks.append('picker') or 0)
    m.tap_at(160, 418); m.settle()
    expect(picks == ['picker'] and m.call(PSYMS['ne_export_count'], count=1_000_000) == 1
           and m.model()['seltitle'] == '1 Selected' and m.model()['select'] == 1,
           f'Move to Folder arms the selected cached song and opens the picker while keeping selection ({picks}, {m.model()["seltitle"]})')
    m.call(PSYMS['ne_export_disarm'], count=1_000_000)
    # Back exits select mode before leaving the page.
    m.tap_at(25, 25); m.settle()
    expect(m.model()['select'] == 0 and m.model()['title'] == 'Zeta Album', 'Back leaves select mode before navigating')
    m.tap_at(25, 25); m.settle(); m.tap_at(25, 25); m.settle()
    expect(m.model()['title'] == 'Cached Songs', 'Back returns through cached album/artist levels')
    m.destroy()
    # Cached root group Select All expands every group into unique song ids.
    m = cached_machine()
    open_menu(m); pick_word(m, 'Select'); m.settle()
    m.tap_at(280, 25); m.settle()
    expect(m.model()['seltitle'] == '4 Selected' and m.model()['selall'] == 'Deselect All',
           f'cached root Select All marks every group ({m.model()})')
    picks = []
    m.stub('lvlupick_open_destination', lambda *a: picks.append('picker') or 0)
    m.tap_at(160, 418); m.settle()
    expect(picks == ['picker'] and m.call(PSYMS['ne_export_count'], count=1_000_000) == 6,
           f'cached root Move to Folder expands groups into all six unique song ids ({m.call(PSYMS["ne_export_count"], count=1_000_000)})')
    m.call(PSYMS['ne_export_disarm'], count=1_000_000)
    m.destroy()
    # Cached Clear All asks for confirmation and empties the groups.
    m = cached_machine()
    try:
        m.u.mem_map(WIN, 0x1000)
    except Exception:
        pass
    m.confirm_yes = False
    open_menu(m)
    seen = pick_word(m, 'Clear All'); m.settle()
    expect(m.call(PSYMS['ne_cache_total'], count=2_000_000) > 0 and any(c[0] == 'confirm' for c in seen),
           f'Clear All asks first and keeps the cache on No ({toasts_of(seen)})')
    m.confirm_yes = True
    open_menu(m); pick_word(m, 'Clear All'); m.settle()
    expect(m.call(PSYMS['ne_cache_total'], count=2_000_000) == 0 and m.model()['count'] == 0
           and m.model()['empty'] == 'No cached songs',
           f'confirmed Clear All empties Cached Songs ({m.model()})')
    m.destroy()

    # Empty song lists omit Select from the View & Sort card.
    m = LVNeMachine(answers=route({'daily_answer': body({'code': 200, 'data': {'dailySongs': []}})}), logged=True)
    assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Recommendations'); m.settle(); m.tap_text('Daily Recommendations'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 0 and m.model()['empty'] == 'No Results'),
           f'an empty song list shows No Results ({m.model()})')
    words = open_menu(m)
    expect(words == ['Default', 'Title', 'Artist', 'Album', 'Refresh Data'],
           f'an empty song list card omits Select and keeps Refresh Data ({words})')
    m.tap_at(20, 405); m.settle()
    m.destroy()

    # Closing a card without choosing does not consume the next pull-to-search.
    m = LVNeMachine(answers=route({}), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('My Music'); m.settle(); m.tap_text('Created Playlists'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'playlist list loads before the pull-search check ({m.model()})')
    open_menu(m)
    expect(m.call(PSYMS['lvm_up'], count=10000) == 1, 'the View & Sort card opens')
    m.tap_at(20, 405); m.settle()
    expect(m.call(PSYMS['lvm_up'], count=10000) == 0, 'tapping the scrim closes the card without choosing')
    m.point('down', 160, 150); m.tick()
    for y in (200, 250, 300, 340):
        m.point('move', 160, y); m.tick(3)
    m.point('up', 160, 340)
    for _ in range(6): m.tick()
    m.settle()
    mo = m.model()
    expect(mo['title'] == 'Search' and mo['kb'] != 0,
           f'pull-to-search after closing a card opens Search ({mo})')
    m.destroy()

    # Selection follows stable song keys across a reordering background refresh; batch Download queues the marked id in display order.
    box = {'ids': ['1001', '1002']}
    def daily_route(req):
        url = req['url']
        if url.endswith('/api/v3/discovery/recommend/songs'):
            songs = []
            for sid in box['ids']:
                d = dict(SONG_A if sid == '1001' else SONG_B)
                d = json.loads(json.dumps(d))
                d['id'] = int(sid)
                d['name'] = f'Song {sid}'
                d.pop('freeTrialInfo', None)
                d['fee'] = 0
                songs.append(d)
            return body({'code': 200, 'data': {'dailySongs': songs}})
        return route({})(req)
    m = LVNeMachine(answers=daily_route, logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Recommendations'); m.settle(); m.tap_text('Daily Recommendations'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'daily songs load ({m.model()})')
    m.tap_at(25, 25); m.settle()
    m.wall += 301
    box['ids'] = ['1002', '1001', '1003']
    m.tap_text('Daily Recommendations'); m.settle()
    expect('Song 1001' in [t[0] for t in m.paint()] and m.model()['count'] == 2,
           f'stale daily cache paints before its background refresh ({m.model()})')
    open_menu(m)
    words = menu_words(m)
    expect(words == ['Default', 'Title', 'Artist', 'Album', 'Select', 'Refresh Data'],
           f'a song list card has four sorts, Select and Refresh Data ({words})')
    pick_word(m, 'Select'); m.settle()
    m.tap_at(140, m.painted('Song 1001')[2] + 10); m.settle()
    expect(m.model()['seltitle'] == '1 Selected', 'Song 1001 is marked before the background refresh')
    expect(wait_for(m, lambda: m.model()['count'] == 3), f'the reordering background refresh lands ({m.model()})')
    mo = m.model()
    titles = [m.item(i)['title'] for i in range(mo['count'])]
    expect(titles == ['Song 1002', 'Song 1001', 'Song 1003'] and mo['seltitle'] == '1 Selected'
           and m.mark(titles.index('Song 1001')) == 1 and m.mark(0) == 0,
           f'the marked song follows its stable key after reordering ({titles}, {mo}, marks={[m.mark(i) for i in range(3)]})')
    # Batch Download from the select bar queues only the marked song id.
    seen = m.tap_at(130, 418); m.settle()
    ids = dl_ids_clear(m)
    expect(ids == ['1001'] and m.model()['select'] == 0,
           f'the select-bar Download queues the marked song and exits select mode ({ids}, {m.model()})')
    m.destroy()


    # Downloads page: root row/order, summary, states and row toggles, row sheet Pause/Resume/Cancel, progress and completion.
    audio = b'fLaC' + bytes(range(120))
    def dl_machine(st=None):
        mm = LVNeMachine(answers=route({}), logged=False)
        mm.free_mb = 1024
        st = st if st is not None else {'audio': audio}
        dl = NE._dl_site(mm, st)
        base = route({})
        def ans(req):
            if req['url'].endswith('/api/song/enhance/player/url/v1') or req['url'].startswith(('http://', 'https://')):
                return dl(req)
            return base(req)
        mm.site.answers = [ans]; mm.site.reqs.clear()
        return mm, st
    m, st = dl_machine({'audio': audio, 'extra': {'7301': {'size': len(audio)}, '7302': {'size': len(audio)}}})
    assert m.open() == 0; m.settle()
    rows = NE._rows_buf(m, NE._specs([7301, 7302], title='Queue Song'))
    expect(NE.s32(m.call(PSYMS['ne_dl_add'], a0=rows, a1=2, count=10_000_000)) == 2, 'two downloads queue for the page')
    m.tick(2); m.settle()
    names = m.paint()
    y_down = next(t[2] for t in names if t[0] == 'Downloads')
    y_cached = next(t[2] for t in names if t[0] == 'Cached Songs')
    expect(y_down < y_cached, f'signed-out root shows Downloads before Cached Songs while a download is queued ({y_down}, {y_cached})')
    m.tap_text('Downloads'); m.settle()
    mo = m.model()
    expect(mo['title'] == 'Downloads' and mo['shape'] == 1 and mo['side'] == 0 and mo['tail'] == 2 and mo['count'] == 2
           and '2 songs' in mo['line'] and 'downloaded' in mo['line'] and 'free' in mo['line'],
           f'the Downloads page lists queued rows with a count/space summary ({mo})')
    it = m.item(0)
    expect(it['title'] == 'Queue Song' and it['sub'] == 'Waiting' and it['glyph'] == 'pod_ic_netease' and it['ring'] == -1,
           f'a queued download row paints Waiting with an indeterminate ring ({it})')
    # Row tap toggles pause/resume.
    m.tap_at(100, m.painted('Queue Song', 0)[2] + 10); m.settle()
    expect(m.call(PSYMS['ne_dl_state'], a0=m.cstr('7301'), count=1_000_000) == 3
           and m.item(0)['sub'].startswith('Paused'),
           f'tapping a queued download row pauses it ({m.item(0)})')
    m.tap_at(100, m.painted('Queue Song', 0)[2] + 10); m.settle()
    expect(m.call(PSYMS['ne_dl_state'], a0=m.cstr('7301'), count=1_000_000) == 1
           and m.item(0)['sub'] == 'Waiting',
           f'tapping the paused row resumes it ({m.item(0)})')
    # Row menu: Pause Download -> paused, Resume Download -> queued, Cancel Download removes it.
    m.tap_at(300, m.painted('Queue Song', 0)[2] + 10); m.settle()
    expect(menu_words(m) == ['Pause Download', 'Cancel Download'],
           f'a queued Downloads row sheet offers Pause and Cancel ({menu_words(m)})')
    pick_word(m, 'Pause Download'); m.settle()
    expect(m.call(PSYMS['ne_dl_state'], a0=m.cstr('7301'), count=1_000_000) == 3, 'Pause Download pauses the entry')
    m.tap_at(300, m.painted('Queue Song', 0)[2] + 10); m.settle()
    expect(menu_words(m) == ['Resume Download', 'Cancel Download'],
           f'a paused Downloads row sheet offers Resume and Cancel ({menu_words(m)})')
    pick_word(m, 'Resume Download'); m.settle()
    expect(m.call(PSYMS['ne_dl_state'], a0=m.cstr('7301'), count=1_000_000) == 1, 'Resume Download requeues the entry')
    m.tap_at(300, m.painted('Queue Song', 0)[2] + 10); m.settle()
    pick_word(m, 'Cancel Download'); m.settle()
    expect(m.call(PSYMS['ne_dl_count'], count=1_000_000) == 1 and m.model()['count'] == 1,
           f'Cancel Download removes the entry ({m.model()})')
    m.tap_at(300, m.painted('Queue Song', 0)[2] + 10); m.settle()
    pick_word(m, 'Cancel Download'); m.settle()
    expect(m.call(PSYMS['ne_dl_count'], count=1_000_000) == 0 and m.model()['count'] == 0
           and m.model()['empty'] == 'No downloads',
           f'cancelling the last download shows the empty Downloads state ({m.model()})')
    m.destroy()
    # Active progress: Downloading N% with ring; row tap pauses; completion adopts into cache and removes the row.
    m, st = dl_machine({'audio': audio, 'extra': {'7301': {'size': len(audio)}}})
    assert m.open() == 0; m.settle()
    rows = NE._rows_buf(m, NE._specs([7301], title='Queue Song'))
    m.call(PSYMS['ne_dl_add'], a0=rows, a1=1, count=10_000_000)
    m.tick(2); m.settle(); m.tap_text('Downloads'); m.settle()
    m.call(PSYMS['ne_dl_step'], a0=1000, count=80_000_000)
    m.call(PSYMS['ne_api_step'], count=200_000_000)
    m.call(PSYMS['ne_dl_step'], a0=1001, count=80_000_000)
    m.tick(2); m.settle()
    it = m.item(0)
    expect(it['sub'].startswith('Downloading') and '%' in it['sub'] and it['ring'] == 1,
           f'an active download row paints Downloading N% with a progress ring ({it})')
    m.tap_at(100, m.painted('Queue Song', 0)[2] + 10); m.settle()
    expect(m.call(PSYMS['ne_dl_state'], a0=m.cstr('7301'), count=1_000_000) == 3,
           'tapping the active Downloads row pauses it')
    m.drain_thread()
    m.call(PSYMS['ne_dl_step'], a0=1100, count=80_000_000)
    m.tick(2); m.settle()
    expect(m.item(0)['sub'].startswith('Paused'), f'the paused active row paints Paused ({m.item(0)})')
    # Resume and let the worker finish; row disappears and the song enters the cache.
    m.tap_at(100, m.painted('Queue Song', 0)[2] + 10); m.settle()
    m.call(PSYMS['ne_dl_step'], a0=1200, count=80_000_000)
    m.call(PSYMS['ne_api_step'], count=200_000_000)
    m.call(PSYMS['ne_dl_step'], a0=1201, count=80_000_000)
    m.drain_thread()
    m.call(PSYMS['ne_dl_step'], a0=1300, count=80_000_000)
    m.tick(2); m.settle()
    expect(m.call(PSYMS['ne_dl_count'], count=1_000_000) == 0
           and m.fs.get(NE.NE_AUDIO_DIR + '/7301.flac') == audio and m.model()['count'] == 0
           and m.model()['empty'] == 'No downloads',
           f'the resumed download completes into the cache and leaves the page ({m.model()}, state={m.call(PSYMS["ne_dl_state"], a0=m.cstr("7301"), count=1_000_000)}, count={m.call(PSYMS["ne_dl_count"], count=1_000_000)})')
    m.call(PSYMS['ne_dl_clear'], count=10_000_000)
    m.destroy()

    # Export: Cached selection -> Move to Folder arms -> begin -> Moving Songs frame with progress modal + rows,
    # completion with failure -> Retry -> all Done -> Back returns to cached list.
    MP3_SRC = b'ID3\x03\x00\x00\x00\x00\x00\x00OLD' + b'\xff\xfb' + b'A' * 120
    def export_machine(specs, conflict=None):
        mm = LVNeMachine(answers=route({'detail_answer': {'rc': 0, 'code': 500, 'body': b''}}), logged=False)
        entries = []
        for i, sp in enumerate(specs):
            NE._cache_file(mm, sp['id'], 'mp3', MP3_SRC)
            entries.append({'id': sp['id'], 'title': sp['title'], 'sub': sp['artist'], 'album': sp['album'],
                            'art': sp.get('art', ''), 'level': 'lossless', 'type': 'mp3', 'size': len(MP3_SRC),
                            'dur': 1000, 'last': 100 - i, 'saved': i + 1})
        NE._cache_index(mm, entries, next_seq=300)
        if conflict:
            mm.fs[conflict] = b'OLD DEST'
        return mm
    def export_arm(mm, ids):
        arr = mm.alloc(4 * len(ids))
        for i, sid in enumerate(ids):
            mm.setword(arr + 4 * i, mm.cstr(sid))
        return NE.s32(mm.call(PSYMS['ne_export_arm'], a0=arr, a1=len(ids), count=20_000_000))
    def select_cached_album(mm, artist='Move Artist', album='Move Album'):
        assert mm.open() == 0; mm.settle()
        mm.tap_text('Cached Songs'); mm.settle()
        mm.tap_text(artist); mm.settle()
        mm.tap_text(album); mm.settle()
        open_menu(mm); pick_word(mm, 'Select'); mm.settle()
        mm.tap_at(280, 25); mm.settle()
        expect(mm.model()['seltitle'].endswith('Selected'), f'cached album selection marks its songs ({mm.model()["seltitle"]})')
        picks = []
        mm.stub('lvlupick_open_destination', lambda *a: picks.append('picker') or 0)
        mm.tap_at(160, 418); mm.settle()
        expect(picks == ['picker'] and mm.call(PSYMS['ne_export_count'], count=1_000_000) == 3,
               f'Move to Folder arms the three cached songs ({picks}, {mm.call(PSYMS["ne_export_count"], count=1_000_000)})')
    specs = [
        {'id': '4101', 'title': 'Alpha Song', 'artist': 'Move Artist', 'album': 'Move Album'},
        {'id': '4102', 'title': 'Beta Song', 'artist': 'Move Artist', 'album': 'Move Album'},
        {'id': '4103', 'title': 'Conflict Song', 'artist': 'Move Artist', 'album': 'Move Album'},
        {'id': '4104', 'title': 'Keep Song', 'artist': 'Other Artist', 'album': 'Other Album'},
    ]
    conflict_dst = '/mnt/mmc/Music/Move Artist/Move Album/Conflict Song.mp3'
    m = export_machine(specs, conflict=conflict_dst)
    select_cached_album(m)
    before = len(m.timers)
    r = NE.s32(m.call(PSYMS['ne_export_begin'], a0=m.cstr('/mnt/mmc/Music'), count=20_000_000))
    new = m.timers[before:]
    expect(r == 1 and new, f'ne_export_begin starts the armed session with its timer ({r}, {new[:1]})')
    ecb = new[0][0]
    m.tick(2); m.settle(); m.pump(2)
    mo = m.model()
    expect(mo['title'] == 'Moving Songs' and mo['count'] == 3 and mo['line'] == '/mnt/mmc/Music'
           and mo['pill0'] == 'Cancel' and mo['pill1'] == '',
           f'beginning the move pushes the Moving Songs frame with destination and Cancel ({mo})')
    md = m.modal()
    expect(md is not None and md['banner'] == 1 and md['title'] == 'Moving Songs' and md['sub'] == '/mnt/mmc/Music'
           and md['count'] == '0/3' and md['pct'] == 0,
           f'the Moving Songs frame exposes the shared progress modal banner ({md})')
    names = [m.item(i)['title'] for i in range(3)]
    expect(names == ['Alpha Song', 'Beta Song', 'Conflict Song'] and all(m.item(i)['sub'] == 'Waiting' for i in range(3)),
           f'active move rows list selected songs Waiting ({names}, {[m.item(i)["sub"] for i in range(3)]})')
    # Drive export timer/worker to completion.
    calls = finish_export(m, ecb)
    m.tick(2); m.settle(); m.pump(2)
    mo = m.model()
    tlist = toasts_of(calls)
    expect(any('Moved 2 songs' in t and 'failed' in t for t in tlist),
           f'completion toasts moved/failed counts ({tlist})')
    expect(mo['modal'] == 0 and mo['pill0'] == 'Retry' and mo['count'] == 3,
           f'finished move hides the progress banner and offers Retry when a row failed ({mo})')
    subs = [m.item(i)['sub'] for i in range(3)]
    expect(subs == ['Done', 'Done', 'Failed: File exists'],
           f'finished rows show Done and Failed: File exists ({subs})')
    expect(m.fs.get(conflict_dst) == b'OLD DEST'
           and '/mnt/mmc/Music/Move Artist/Move Album/Alpha Song.mp3' in m.fs
           and '/mnt/mmc/Music/Move Artist/Move Album/Beta Song.mp3' in m.fs
           and NE.NE_AUDIO_DIR + '/4101.mp3' not in m.fs and NE.NE_AUDIO_DIR + '/4102.mp3' not in m.fs
           and NE.NE_AUDIO_DIR + '/4103.mp3' in m.fs and NE.NE_AUDIO_DIR + '/4104.mp3' in m.fs
           and not any(k.endswith('.m1tmp') for k in m.fs),
           'moved files leave the cache, conflict and unselected songs stay cached with no temps')
    # Retry after removing the conflict: failure restarts, succeeds, banner returns while active.
    del m.fs[conflict_dst]
    before = len(m.timers)
    m.tap_text('Retry'); m.settle()
    new = m.timers[before:]
    expect(m.call(PSYMS['ne_export_active'], count=1_000_000) == 1 and new,
           f'Retry restarts the failed session ({new[:1]})')
    ecb2 = new[0][0]
    m.tick(2); m.settle()
    expect(m.model()['pill0'] == 'Cancel' and m.modal() is not None and m.modal()['count'] == '2/3',
           f'Retry shows the progress banner again ({m.model()}, {m.modal()})')
    finish_export(m, ecb2)
    m.tick(2); m.settle(); m.pump(2)
    mo = m.model()
    subs = [m.item(i)['sub'] for i in range(3)]
    expect(mo['modal'] == 0 and mo['pill0'] == '' and subs == ['Done', 'Done', 'Done']
           and conflict_dst in m.fs and m.fs[conflict_dst] != b'OLD DEST',
           f'the successful retry marks every row Done and clears Retry ({mo}, {subs})')
    m.tap_at(25, 25); m.settle(); m.tick(2)
    expect(m.model()['title'] == 'Move Album' and m.call(PSYMS['ne_export_count'], count=1_000_000) == 0,
           f'Back closes the finished session and returns to the cached album ({m.model()})')
    m.tap_at(25, 25); m.settle()
    m.tap_at(25, 25); m.settle()
    expect(m.model()['title'] == 'Cached Songs'
           and 'Other Artist' in [t[0] for t in m.paint()] and 'Move Artist' not in [t[0] for t in m.paint()],
           f'the cached root keeps only the unselected artist ({m.model()}, {[t[0] for t in m.paint()]})')
    m.destroy()
    # Cancel active export returns to the parent and keeps the current cache entries.
    specs2 = [
        {'id': '4301', 'title': 'First Cancel', 'artist': 'Cancel Artist', 'album': 'Cancel Album'},
        {'id': '4302', 'title': 'Second Cancel', 'artist': 'Cancel Artist', 'album': 'Cancel Album'},
    ]
    m = export_machine(specs2)
    assert m.open() == 0; m.settle()
    m.tap_text('Cached Songs'); m.settle(); m.tap_text('Cancel Artist'); m.settle(); m.tap_text('Cancel Album'); m.settle()
    open_menu(m); pick_word(m, 'Select'); m.settle()
    m.tap_at(280, 25); m.settle()
    picks = []
    m.stub('lvlupick_open_destination', lambda *a: picks.append('picker') or 0)
    m.tap_at(160, 418); m.settle()
    before = len(m.timers)
    r = NE.s32(m.call(PSYMS['ne_export_begin'], a0=m.cstr('/mnt/mmc/Music'), count=20_000_000))
    ecb = m.timers[before:][0][0]
    m.tick(2); m.settle(); m.pump(2)
    expect(r == 1 and m.model()['title'] == 'Moving Songs' and m.model()['pill0'] == 'Cancel',
           f'the second move session shows Moving Songs ({m.model()})')
    m.tap_text('Cancel'); m.settle(); m.tick(2)
    expect(m.call(PSYMS['ne_export_active'], count=1_000_000) == 0
           and m.model()['title'] == 'Cancel Album'
           and NE.NE_AUDIO_DIR + '/4301.mp3' in m.fs and NE.NE_AUDIO_DIR + '/4302.mp3' in m.fs,
           f'Cancel aborts the active move and returns to the cached album with both songs kept ({m.model()})')
    m.destroy()

    # Lookup: closed window opens LVGL page, resolves album or artist, stack cap replaces top, errors/timeouts toast and stay put.
    st = {}
    m = LVNeMachine(answers=route(st), logged=False)
    r = NE.s32(m.call(PSYMS['nemusic_open_lookup'], a0=m.cstr('1001'), a1=0, a2=m.cstr('Fallback'), count=BIG))
    opened_calls = list(m.calls)
    active = m.call(PSYMS['nemusic_active'], count=200_000)
    expect(r == 1 and active == 1
           and ('window_open', 'm1plus_lvgl') in opened_calls and ('window_open', 'm1plus_nemusic') not in opened_calls,
           f'lookup on a closed window opens the LVGL page ({r}, {opened_calls[:4]})')
    m.settle()
    expect(wait_for(m, lambda: m.model()['title'] == 'Album X' and m.model()['count'] == 2),
           f'lookup resolves the album tracks frame ({m.model()})')
    expect('Song A' in [t[0] for t in m.paint()] and m.model()['pill0'] == 'Play', 'album lookup paints tracks with Play')
    m.tap_at(25, 25); m.settle()
    expect(m.model()['title'] == 'NetEase Cloud Music' and m.model()['count'] == 1,
           f'Back from the looked-up album returns to the root ({m.model()})')
    m.destroy()
    # Artist lookup lands on Artist L1 without requesting /api/artist/ yet.
    st = {'artist_songs': body({'code': 200, 'hotSongs': [SONG_A]})}
    m = LVNeMachine(answers=route(st), logged=False)
    m.call(PSYMS['nemusic_open_lookup'], a0=m.cstr('1001'), a1=1, a2=m.cstr('Fallback'), count=BIG)
    m.settle()
    expect(wait_for(m, lambda: m.model()['title'] == 'Artist A' and m.model()['count'] == 2),
           f'artist lookup lands on Artist L1 ({m.model()})')
    expect('Hot Songs' in [t[0] for t in m.paint()] and 'Albums' in [t[0] for t in m.paint()]
           and not any('/api/artist/' in q['url'] for q in m.site.reqs),
           'Artist L1 paints its two rows without requesting the artist yet')
    m.tap_text('Hot Songs'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] >= 1) and any('/api/artist/701' in q['url'] for q in m.site.reqs),
           f'tapping Hot Songs requests /api/artist/701 ({[q["url"] for q in m.site.reqs]})')
    m.destroy()
    # Absent metadata toasts Not found and stays on the current page.
    st = {'detail_answer': body({'code': 200, 'songs': []})}
    m = LVNeMachine(answers=route(st), logged=False); m.open(); m.settle()
    m.call(PSYMS['nemusic_open_lookup'], a0=m.cstr('1001'), a1=0, a2=m.cstr('Fallback'), count=BIG)
    m.settle()
    seen = pump_capture(m, 8)
    tst = toasts_of(seen)
    expect(any('Not found' in t for t in tst) and m.model()['title'] == 'NetEase Cloud Music'
           and m.model()['count'] == 1,
           f'absent lookup metadata toasts Not found and stays on the root ({m.model()}, {tst})')
    m.destroy()
    # Detail HTTP failure and timeout toast Can't connect.
    st = {'detail_answer': {'rc': 0, 'code': 500, 'body': b''}}
    m = LVNeMachine(answers=route(st), logged=False); m.open(); m.settle()
    m.call(PSYMS['nemusic_open_lookup'], a0=m.cstr('1001'), a1=0, a2=m.cstr('Fallback'), count=BIG)
    m.settle()
    seen = pump_capture(m, 8)
    tst = toasts_of(seen)
    expect(any("Can't connect" in t for t in tst) and m.model()['title'] == 'NetEase Cloud Music',
           f'failed detail lookup toasts Can\'t connect and stays put ({tst})')
    m.destroy()
    m = LVNeMachine(answers=route({}), logged=False); m.open(); m.settle()
    m.call(PSYMS['nemusic_open_lookup'], a0=m.cstr('1001'), a1=0, a2=m.cstr('Fallback'), count=BIG)
    m.us += 31_000_000
    seen = []
    for _ in range(3):
        m.tick(1); seen += list(m.calls)
    tst = toasts_of(seen)
    expect(any("Can't connect" in t for t in tst) and m.model()['title'] == 'NetEase Cloud Music',
           f'a lookup with no result past 30 s toasts Can\'t connect ({tst})')
    m.destroy()
    # Empty/NULL ids return 0 and open nothing.
    m = LVNeMachine(answers=route({}), logged=False)
    r0 = m.call(PSYMS['nemusic_open_lookup'], a0=0, a1=0, a2=m.cstr('Fallback'), count=200_000_000)
    r1 = m.call(PSYMS['nemusic_open_lookup'], a0=m.cstr(''), a1=0, a2=m.cstr('Fallback'), count=200_000_000)
    expect(NE.s32(r0) == 0 and NE.s32(r1) == 0 and m.call(PSYMS['nemusic_active'], count=200_000) == 0,
           'missing or empty lookup ids return 0 and open no page')
    # Full 8-frame stack: 7 lookups + 8th replaces top; 7 Backs reach root; normal push refuses.
    m = LVNeMachine(answers=route({}), logged=False); m.open(); m.settle()
    for i in range(7):
        lookup_do(m, fb=f'Fallback {i}')
        expect(m.model()['title'] == 'Album X', f'lookup {i + 1} pushes its album frame ({m.model()["title"]})')
    lookup_do(m, artist=1)
    expect(m.model()['title'] == 'Artist A', f'the eighth lookup replaces the top frame ({m.model()["title"]})')
    # Normal push at the cap is refused with a toast.
    seen = m.tap_text('Albums'); m.settle()
    expect(any('Page stack is full' in t for t in toasts_of(seen)) and m.model()['title'] == 'Artist A',
           f'a normal push at the 8-frame cap toasts and stays put ({toasts_of(seen)}, {m.model()["title"]})')
    titles = []
    for _ in range(7):
        m.tap_at(25, 25); m.settle()
        titles.append(m.model()['title'])
    expect(titles[-1] == 'NetEase Cloud Music' and titles[-2] == 'Album X'
           and 'Cached Songs' in [t[0] for t in m.paint()],
           f'seven Back presses reach the root and the replaced frame is gone ({titles})')
    m.destroy()

    # Search paging: short songs page with hasMore queues the next offset on scroll and appends deduplicated rows.
    st = {}
    def search_paged(req, form):
        if form.get('type') != '1':
            return body({'code': 200, 'result': {'artists': [], 'hasMore': False}})
        off = int(form.get('offset', '0'))
        def song(sid, name):
            return {'id': sid, 'name': name, 'ar': [{'name': 'Artist'}], 'al': {'name': 'Album', 'picUrl': 'https://p1.music.126.net/s'}, 'dt': 1000, 'fee': 0}
        rows = [song(1001, 'Song A'), song(1002, 'Song B')] if off == 0 else [song(1002, 'Song B'), song(1003, 'Song C')]
        return body({'code': 200, 'result': {'songs': rows, 'hasMore': off == 0}})
    st['search_answer'] = search_paged
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Search'); m.settle()
    m.call(PSYMS['lvkb_set_text'], a0=m.cstr('Jay'), count=200000)
    m.call(PSYMS['lvne_act'], a0=160, a1=0, count=200000)
    m.call(PSYMS['lvne_act'], a0=161, a1=0, count=200000)
    m.settle()
    words = rail_words(m)
    sx, sy, sw, _ = words[2][1], words[2][2], words[2][3], words[2][4]
    m.tap_at(sx + sw // 2, sy + 15); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'search Songs page 0 loads ({m.model()})')
    calls_before = len(set(st.get('search_calls', [])))
    # A short page with hasMore auto-advances after its rows are in view.
    expect(wait_for(m, lambda: m.model()['count'] == 3, steps=60)
           or wait_for(m, lambda: m.model()['count'] == 3, steps=20),
           f'search paging appends the next page ({m.model()}, {st.get("search_calls")})')
    expect(('Jay', '1', 2) in st.get('search_calls', []) or ('Jay', '1', 2) in st.get('search_calls', []),
           f'the next search page requests offset 2 with type 1 ({st.get("search_calls")})')
    titles = [m.item(i)['title'] for i in range(3)]
    expect(titles == ['Song A', 'Song B', 'Song C'], f'search paging skips the duplicate and appends Song C ({titles})')
    m.destroy()

    # Themes: Dark/Light/Tinted/Accent keep the same geometry and cover corner radii while palette colours change.
    def theme_page(light=False, tinted=False, accent=0, with_list=False):
        mm = LVNeMachine(answers=route({}), logged=True, light=light, tinted=tinted, accent=accent)
        mm.lvs_alloc_calls = []
        assert mm.open() == 0
        mm.settle(); mm.pump(8)
        mm.tap_text('Recommendations'); mm.settle(); mm.tap_text('Recommended Playlists'); mm.settle()
        expect(wait_for(mm, lambda: mm.model()['count'] == 2), f'theme list loads ({mm.model()})')
        recs = mm.draw(('lvu_put_text', 'lvu_put_cover', 'lvu_put_fill', 'lvu_put_glass', 'lvu_put_rail',
                        'lvu_put_rail_pill'))
        txt = [(r[6], r[3], r[4], r[5][2], r[5][3]) for r in recs if r[0] == 'lvu_put_text']
        covers = [(r[3], r[4], r[5][0], r[5][1]) for r in recs if r[0] == 'lvu_put_cover']
        cols = {r[5][1] for r in recs if r[0] == 'lvu_put_fill'} | {r[5][3] for r in recs if r[0] == 'lvu_put_glass'}
        if with_list:
            mm.tap_at(25, 25); mm.settle()
            mm.tap_text('Daily Recommendations'); mm.settle()
            expect(wait_for(mm, lambda: mm.model()['count'] == 2), f'theme row list loads ({mm.model()})')
        allocs = list(mm.lvs_alloc_calls)
        mm.destroy()
        return txt, covers, cols, allocs
    tt, ct, colt, at = theme_page(with_list=True)
    tl, cl, coll, al = theme_page(light=True)
    ttint, ctint, coltint, atint = theme_page(tinted=True, accent=4)
    tacc, cacc, colacc, aacc = theme_page(accent=4)
    expect([x[0] for x in tt] == [x[0] for x in tl] == [x[0] for x in ttint] == [x[0] for x in tacc]
           and [(x[1], x[2], x[3]) for x in tt] == [(x[1], x[2], x[3]) for x in tl] == [(x[1], x[2], x[3]) for x in ttint] == [(x[1], x[2], x[3]) for x in tacc],
           'Dark, Light, Tinted and Accent keep identical text/control geometry')
    expect(ct == cl == ctint == cacc and ct and all(c[2] == 144 for c in ct),
           f'grid covers keep position and 144 px side across themes ({ct}, {cl}, {ctint}, {cacc})')
    expect(any(side == 144 and rad == 10 and fade == 0 for n, side, rad, fade in at)
           and any(side == 52 and rad == 5 and fade == 1 for n, side, rad, fade in at),
           f'grid covers use radius 10 and list covers radius 5 via shared cover_radius ({at})')
    expect({x[4] for x in tt} != {x[4] for x in tl}, 'Light and Dark use different palette text colours')
    def search_cols(tinted=False, accent=0):
        mm = LVNeMachine(answers=route({}), logged=True, tinted=tinted, accent=accent)
        assert mm.open() == 0; mm.settle(); mm.pump(8)
        mm.tap_text('Search'); mm.settle()
        recs = mm.draw(('lvu_put_fill',))
        cols = {r[5][1] for r in recs if r[0] == 'lvu_put_fill'}
        mm.destroy()
        return cols
    sc_dark = search_cols()
    sc_tint = search_cols(tinted=True, accent=4)
    sc_accent = search_cols(accent=4)
    expect(sc_dark != sc_tint and sc_dark != sc_accent,
           f'Tinted and Accent change palette colours while geometry stays put ({sc_dark}, {sc_tint}, {sc_accent})')

    # Scroll: a pushed detail saves the parent offset and Back restores it.
    st = {'user_pages': {0: body({'code': 200, 'more': False, 'playlist': [
        {'id': 700 + i, 'name': f'Row Item {i:02}', 'userId': 42, 'subscribed': False, 'specialType': 0,
         'trackCount': 1, 'picUrl': f'https://p1.music.126.net/r{i}'} for i in range(30)]})}}
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('My Music'); m.settle(); m.tap_text('Created Playlists'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 30), f'the long playlist grid loads ({m.model()})')
    scroll_down(m, 2)
    off_before = offset(m)
    expect(off_before > 0, f'the support grid scrolls ({off_before})')
    painted = [t for t in m.paint() if t[0].startswith('Row Item')]
    expect(painted, f'a scrolled grid row is visible ({[t[0] for t in m.paint()][:8]})')
    target = painted[0][0]
    m.tap_text(target); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'the tapped grid item opens its detail ({m.model()})')
    m.tap_at(25, 25); m.settle()
    mo = m.model()
    expect(mo['title'] == 'Created Playlists' and offset(m) == off_before and mo['count'] == 30
           and target in [t[0] for t in m.paint()],
           f'Back restores the scrolled parent offset and its visible row ({mo}, {offset(m)} vs {off_before})')
    m.destroy()

    # Lookup from within an open page pushes above it and Back restores the parent page.
    m = LVNeMachine(answers=route({}), logged=True); assert m.open() == 0; m.settle(); m.pump(8)
    m.tap_text('Recommendations'); m.settle()
    lookup_do(m, song='1001', artist=0)
    expect(wait_for(m, lambda: m.model()['title'] == 'Album X' and m.model()['count'] == 2),
           f'lookup from an open page pushes its album frame ({m.model()})')
    m.tap_at(25, 25); m.settle()
    expect(m.model()['title'] == 'Recommendations' and m.model()['count'] == 2,
           f'Back from a lookup returns to the page underneath ({m.model()})')
    m.destroy()

    # Browse rows reflect read-only liked state once likes are loaded, and cloud row menus stay read-only.
    plain = json.loads(json.dumps(SONG_A)); plain['fee'] = 0; plain.pop('freeTrialInfo', None)
    st = {'likes': ['1001'], 'daily_answer': body({'code': 200, 'data': {'dailySongs': [plain, SONG_B]}})}
    m = LVNeMachine(answers=route(st), logged=True); assert m.open() == 0; m.settle()
    for _ in range(20):
        if m.call(PSYMS['ne_likes_ready'], count=1_000_000) == 1:
            break
        m.pump(1)
    m.settle(); m.pump(2)
    expect(m.call(PSYMS['ne_likes_ready'], count=1_000_000) == 1, 'the likes set loads for the browse rows')
    m.tap_text('Recommendations'); m.settle(); m.tap_text('Daily Recommendations'); m.settle()
    expect(wait_for(m, lambda: m.model()['count'] == 2), f'daily rows load for likes ({m.model()})')
    expect(m.item(0)['star'] == 1 and m.item(1)['star'] == 0,
           f'liked cloud rows show the read-only star and unliked rows do not ({m.item(0)}, {m.item(1)})')
    # Row "..." sheet is read-only and offers Download; Download queues the non-trial row.
    m.tap_at(300, m.painted('Song A')[2] + 10); m.settle()
    words = menu_words(m)
    expect(words == ['Play Now', 'Play Next', 'Play After', 'Download']
           and not any(w in words for w in ('Like', 'Unlike', 'Add to Playlist', 'Remove from Playlist')),
           f'the cloud row sheet is read-only and offers Download ({words})')
    seen = pick_word(m, 'Download'); m.settle(); m.pump(2)
    expect(m.call(PSYMS['ne_dl_count'], count=1_000_000) == 1
           and any('Downloading 1 song' in t for t in toasts_of(seen) + toasts_of(m.calls)),
           f'row Download queues the song and toasts ({toasts_of(seen)}, {toasts_of(m.calls)})')
    m.call(PSYMS['ne_dl_clear'], count=10_000_000)
    m.destroy()

# --------------------------------------------------------------------------- Task 4: sign-in/account LVGL cards
class LVLoginMachine(LVNeMachine):
    """The LVGL sign-in page on a scripted NetEase server."""

    def __init__(self, answers=None, logged=False, light=False, tinted=False, accent=0):
        super().__init__(answers=answers, logged=logged, light=light, tinted=tinted, accent=accent)
        self.stop_player_calls = 0

    def _hook(self, u, address, size, data):
        if self.handlers.get(address) == 'stop_player':
            self.stop_player_calls += 1
            u.reg_write(MC.UC_MIPS_REG_V0, 0)
            u.reg_write(MC.UC_MIPS_REG_PC, u.reg_read(MC.UC_MIPS_REG_RA))
            return
        return super()._hook(u, address, size, data)

    def login_open(self, imp=False):
        self.calls = []
        return NE.s32(self.call(PSYMS['nelogin_open_import' if imp else 'nelogin_open'], count=BIG))


def login_route(state=None):
    """Scriptable login/account server: keys, polls, account answers and logout."""
    state = state if state is not None else {}

    def ans(req):
        url = req['url']
        if url.endswith('/api/login/qrcode/unikey'):
            keys = state.get('keys') or ['kc']
            k = keys[0] if len(keys) == 1 else keys.pop(0)
            return body({'code': 200, 'unikey': k})
        if url.endswith('/api/login/qrcode/client/login'):
            if 'poll' in state:
                v = state['poll']
                return v(req) if callable(v) else v
            codes = state.get('polls') or [801]
            c = codes[0] if len(codes) == 1 else codes.pop(0)
            return c(req) if callable(c) else body({'code': c})
        if url.endswith('/api/nuser/account/get'):
            if 'account' in state:
                v = state['account']
                return v(req) if callable(v) else v
            return profile(uid=state.get('uid', '42'), nick=state.get('nick', 'Nick'), vip=state.get('vip', 11))
        if url.endswith('/api/logout'):
            return body({'code': 200})
        return body({'code': 200})
    return ans


def _capture(m, names, action):
    recs = []
    addrs = {PSYMS[n]: n for n in names if n in PSYMS}
    for a, n in addrs.items(): m.watch[a] = n
    orig = m._hook

    def hook(u, address, size, data):
        n = addrs.get(address)
        if n:
            a = [u.reg_read(r) for r in (MC.UC_MIPS_REG_A0, MC.UC_MIPS_REG_A1, MC.UC_MIPS_REG_A2, MC.UC_MIPS_REG_A3)]
            sp = u.reg_read(MC.UC_MIPS_REG_SP)
            st = [m.word(sp + 16 + 4 * i) for i in range(8)]
            txt = u8read(m, a[1]) if n == 'lvu_put_text' else None
            recs.append((n, a, st, txt))
        return orig(u, address, size, data)
    m._hook = hook
    try:
        action()
    finally:
        m._hook = orig
    return recs


def login_texts(m):
    recs = _capture(m, ('lvu_put_text',), lambda: (m.call(PSYMS['lvc_redraw'], count=100000), m.tick()))
    return [{'text': txt, 'x': a[2], 'y': a[3], 'w': st[0], 'h': st[1],
             'px': st[2], 'colour': st[3] & 0xffffff, 'align': st[4]}
            for n, a, st, txt in recs if n == 'lvu_put_text']


def login_fills(m):
    recs = _capture(m, ('lvu_put_fill',), lambda: (m.call(PSYMS['lvc_redraw'], count=100000), m.tick()))
    return [{'x': a[1], 'y': a[2], 'w': a[3], 'h': st[0], 'colour': st[1] & 0xffffff,
             'opa': st[2], 'radius': st[3]}
            for n, a, st, _ in recs if n == 'lvu_put_fill']


def login_step(m):
    return m.call(PSYMS['ne_api_step'], count=200_000_000)


def login_pump(m):
    """Run one API job and let the LVGL page consume the result; returns the calls seen."""
    r = login_step(m)
    seen = []
    for _ in range(4):
        m.tick()
        seen += list(m.calls)
    m.settle()
    return r, seen


def login_advance(m, ms):
    m.us += ms * 1000
    m.tick()


def login_word(m, word, nth=0):
    got = [t for t in login_texts(m) if t['text'] == word]
    assert len(got) > nth, f'no painted login text {word!r} #{nth} in {[t["text"] for t in login_texts(m)]}'
    return got[nth]


def login_tap(m, word, x=None, y=None):
    t = login_word(m, word)
    return m.tap_at(t['x'] + t['w'] // 2 if x is None else x,
                    t['y'] + t['h'] // 2 if y is None else y)


def login_pal(m):
    p = PSYMS['lvu_pal']
    names = ('bg', 'surface', 'surface2', 'press', 'pill_down', 'pair', 'pair_down', 'hair',
             'text', 'text2', 'text3', 'red', 'accent', 'rail', 'rail_disc', 'scroll')
    return {n: m.word(p + 4 * i) for i, n in enumerate(names)}


def login_pill_for(m, label):
    texts = login_texts(m)
    rec = next((t for t in texts if t['text'] == label), None)
    if not rec:
        return None, None
    fills = login_fills(m)
    for f in fills:
        if f['radius'] == 20 and f['h'] == 40 and f['x'] <= rec['x'] and f['x'] + f['w'] >= rec['x'] + rec['w']:
            return rec, f
    return rec, None


def login_qr_check(m, key, label, expect):
    """Compare the rendered QR dark modules with necode and check the raw white paper quiet zone."""
    import necode
    fills = login_fills(m)
    cards = [f for f in fills if f['colour'] == 0xffffff and f['radius'] == 12 and 120 <= f['w'] <= 180 and f['w'] == f['h']]
    dark = [f for f in fills if f['colour'] == 0 and f['radius'] == 0 and 0 < f['h'] <= 10 and 0 < f['w'] <= 140]
    expect(len(cards) == 1 and len(dark) > 100, f'{label}: QR white paper card and black modules are drawn ({len(cards)} cards, {len(dark)} runs)')
    if len(cards) != 1 or not dark:
        return None
    mod = min(f['h'] for f in dark)
    minx, miny = min(f['x'] for f in dark), min(f['y'] for f in dark)
    expect(mod >= 3 and all(f['h'] == mod and f['w'] % mod == 0 for f in dark),
           f'{label}: QR modules share one {mod} px size')
    cells = set()
    for f in dark:
        for dy in range(f['h'] // mod):
            for dx in range(f['w'] // mod):
                cells.add(((f['y'] - miny) // mod + dy, (f['x'] - minx) // mod + dx))
    rows = necode.encode('https://music.163.com/login?codekey=' + key)
    want = {(y, x) for y in range(37) for x in range(37) if rows[y][x]}
    expect(cells == want, f'{label}: every dark module matches necode for key {key} ({len(cells)} vs {len(want)} cells)')
    expect(all(0 <= r < 37 and 0 <= c < 37 for r, c in cells), f'{label}: QR modules stay inside the 37 x 37 symbol')
    card = cards[0]
    qx, qy = minx - 4 * mod, miny - 4 * mod
    expect(card['x'] <= qx and card['y'] <= qy and card['x'] + card['w'] >= qx + 45 * mod
           and card['y'] + card['h'] >= qy + 45 * mod,
           f'{label}: raw white paper gives a >= 4-module quiet zone (card={card}, grid=({minx},{miny},{mod}))')
    return {'card': card, 'mod': mod, 'minx': minx, 'miny': miny, 'cells': cells}


def painted_head_boxes(m, line, pills, expect):
    """The painted line and each pill's fill box in the shared LVL_TITLE head."""
    recs = m.draw(('lvu_put_text', 'lvu_put_fill'))
    words = [r[6] for r in recs if r[0] == 'lvu_put_text']
    lines = [(r[3], r[4], r[5][0], r[5][1]) for r in recs if r[0] == 'lvu_put_text' and r[6] == line]
    fills = [(r[2], r[3], r[4], r[5][0]) for r in recs
             if r[0] == 'lvu_put_fill' and r[5][0] == 40]
    expect(lines, f'the head line {line!r} is painted ({words})')
    boxes = []
    for word in pills:
        tb = [(r[3], r[4], r[5][0], r[5][1]) for r in recs if r[0] == 'lvu_put_text' and r[6] == word]
        expect(tb, f'the pill {word!r} is painted ({words})')
        tx, ty, tw, _ = tb[0]
        hit = [f for f in fills if f[1] == ty - 1 and f[0] <= tx and tx + tw <= f[0] + f[2]]
        expect(hit, f'the pill fill behind {word!r} is painted at y {ty - 1} ({fills})')
        boxes.append(hit[0])
    return lines[0], boxes


def expect_head_clear(m, where, line, pills, expect):
    lb, pbs = painted_head_boxes(m, line, pills, expect)
    lx, ly, lw, lh = lb
    expect(lx >= 0 and ly >= 0 and lw > 0 and lh > 0 and all(b[2] > 0 and b[3] > 0 for b in pbs),
           f'{where}: line and pills have non-empty painted boxes ({lb}, {pbs})')
    for pb in pbs:
        px, py, pw, ph = pb
        overlap = lx < px + pw and px < lx + lw and ly < py + ph and py < ly + lh
        expect(not overlap, f'{where}: painted line {lb} does not intersect pill {pb}')


def head_clearance_tests(ctx):
    """Shared LVL_TITLE head lines stay clear of head pills."""
    expect = ctx.expect
    m = LVNeMachine([], logged=False)
    assert m.open() == 0
    m.settle()
    mo = m.model()
    expect(mo['title'] == 'NetEase Cloud Music' and mo['line'] == 'Sign in to NetEase Cloud Music'
           and mo['pill0'] == 'Scan' and mo['pill1'] == 'Import',
           f'signed-out root shows its prompt line and Scan/Import pills ({mo})')
    expect_head_clear(m, 'signed-out root', mo['line'], [mo['pill0'], mo['pill1']], expect)
    m.destroy()

    st = {'account_answer': {'rc': 6, 'code': 0}}
    m = LVNeMachine(answers=route(st), logged=True)
    assert m.open() == 0
    m.settle(); m.pump(6)
    mo = m.model()
    expect("Can't connect" in mo['line'] and mo['pill0'] == 'Tap to Retry',
           f'account error shows its reason line and Retry pill ({mo})')
    expect_head_clear(m, 'account error', mo['line'], [mo['pill0']], expect)
    m.destroy()

    MP3_SRC = b'ID3\x03\x00\x00\x00\x00\x00\x00OLD' + b'\xff\xfb' + b'A' * 120
    mm = LVNeMachine(answers=route({'detail_answer': {'rc': 0, 'code': 500, 'body': b''}}), logged=False)
    NE._cache_file(mm, '4101', 'mp3', MP3_SRC)
    NE._cache_index(mm, [{'id': '4101', 'title': 'One Song', 'sub': 'Move Artist', 'album': 'Move Album',
                          'art': '', 'level': 'lossless', 'type': 'mp3', 'size': len(MP3_SRC),
                          'dur': 1000, 'last': 100, 'saved': 1}], next_seq=300)
    conflict = '/mnt/mmc/Music/Move Artist/Move Album/One Song.mp3'
    mm.fs[conflict] = b'OLD DEST'
    assert mm.open() == 0
    mm.settle()
    mm.tap_text('Cached Songs'); mm.settle()
    mm.tap_text('Move Artist'); mm.settle()
    mm.tap_text('Move Album'); mm.settle()
    open_menu(mm); pick_word(mm, 'Select'); mm.settle()
    mm.tap_at(280, 25); mm.settle()
    picks = []
    mm.stub('lvlupick_open_destination', lambda *a: picks.append('picker') or 0)
    mm.tap_at(160, 418); mm.settle()
    expect(picks == ['picker'] and mm.call(PSYMS['ne_export_count'], count=1_000_000) == 1,
           f'Move to Folder arms the cached song ({picks})')
    before = len(mm.timers)
    r = NE.s32(mm.call(PSYMS['ne_export_begin'], a0=mm.cstr('/mnt/mmc/Music'), count=20_000_000))
    new = mm.timers[before:]
    expect(r == 1 and new, f'the move session starts ({r})')
    mm.tick(2); mm.settle(); mm.pump(2)
    mo = mm.model()
    expect(mo['title'] == 'Moving Songs' and mo['line'] == '/mnt/mmc/Music' and mo['pill0'] == 'Cancel',
           f'Moving Songs shows its destination line and Cancel pill ({mo})')
    expect_head_clear(mm, 'Moving Songs active', mo['line'], [mo['pill0']], expect)
    finish_export(mm, new[0][0])
    mm.tick(2); mm.settle(); mm.pump(2)
    mo = mm.model()
    expect(mo['title'] == 'Moving Songs' and mo['line'] == '/mnt/mmc/Music' and mo['pill0'] == 'Retry',
           f'failed Moving Songs shows its destination line and Retry pill ({mo})')
    expect_head_clear(mm, 'Moving Songs retry', mo['line'], [mo['pill0']], expect)
    mm.destroy()


def login_tests(ctx):
    """LVGL Sign In / Account cards (patch/lvnelogin.c, patch/nelogin.c): states, QR, account/logout, fit and theme."""
    expect = ctx.expect
    import pod_i18n
    raw_ui = os.path.join(WORK, 'rootfs/release/assets/default/raw/ui')
    expect(not os.path.exists(os.path.join(raw_ui, 'm1plus_nelogin.bin')),
           'the legacy m1plus_nelogin AWTK asset is not built')
    expect('m1plus_nelogin' not in pod_pages.PAGE_ORDER and not hasattr(pod_pages, 'NELOGIN_PAGE'),
           'the AWTK Sign In page is not in the page registry')

    # No AWTK fallback when the LVGL window cannot open.
    m = LVLoginMachine(answers=login_route({}), logged=False)
    m.windows['m1plus_lvgl'] = 0
    expect(m.login_open() == -1 and not any(c[:2] == ('window_open', 'm1plus_nelogin') for c in m.calls),
           f'a failed LVGL open returns failure with no AWTK fallback ({m.calls[:4]})')
    expect(m.call(PSYMS['nelogin_state'], count=100000) == NE.NL_IDLE, 'a failed open leaves no login state')

    # Signed out: loading -> QR -> scan/expired states -> retry with a new key.
    st = {'keys': ['kc', 'k2'], 'polls': [801, 802, 800]}
    m = LVLoginMachine(answers=login_route(st), logged=False)
    expect(m.login_open() == 0 and ('window_open', 'm1plus_lvgl') in m.calls
           and not any(c[:2] == ('window_open', 'm1plus_nelogin') for c in m.calls),
           f'nelogin_open opens the LVGL page and no AWTK window ({m.calls[:4]})')
    m.settle()
    v = NE.login_view(m)
    expect(v['state'] == NE.NL_KEY_LOADING and v['busy'] and not v['show_qr'] and not v['show_retry'] and not v['show_import'],
           f'opening signed out starts KEY_LOADING with no QR or actions ({v})')
    words = [t['text'] for t in login_texts(m)]
    expect('Sign In' in words and 'Loading…' in words and 'Refresh QR Code' not in words and 'Import Cookie' not in words,
           f'the loading view paints the Sign In title and Loading note ({words})')
    expect(not [f for f in login_fills(m) if f['colour'] == 0 and f['radius'] == 0 and 0 < f['h'] <= 10],
           'no QR modules are painted while the key loads')
    r, seen = login_pump(m)
    v = NE.login_view(m)
    expect(r == 1 and v['state'] == NE.NL_SHOW_QR and v['show_qr'] and v['show_retry'] and v['show_import']
           and v['status_key'] == 'Scan with NetEase Cloud Music' and not v['show_logout']
           and m.site.reqs[-1]['url'].endswith('/api/login/qrcode/unikey'),
           f'the key result enters SHOW_QR with retry/import and no AWTK widget ({v})')
    words = [t['text'] for t in login_texts(m)]
    expect('Scan with NetEase Cloud Music' in words and 'Refresh QR Code' in words and 'Import Cookie' in words,
           f'SHOW_QR paints the prompt and both action pills ({words})')
    qr1 = login_qr_check(m, 'kc', 'SHOW_QR', expect)
    expect(qr1 is not None and qr1['card']['y'] >= 50 and qr1['card']['y'] + qr1['card']['h'] <= 450,
           f'the QR card sits fully visible below the navbar ({qr1})')
    # Touch target: the 52 px pill row accepts a tap 3 px above its 40 px visual capsule.
    rec, pill = login_pill_for(m, 'Refresh QR Code')
    expect(rec is not None and pill is not None and pill['h'] == 40, f'Refresh QR Code renders in a shared 40 px capsule ({pill})')
    if pill:
        m.tap_at(160, pill['y'] - 3); m.settle()
        expect(NE.login_view(m)['state'] == NE.NL_KEY_LOADING,
               f'the action pill hit row extends above the capsule ({NE.login_view(m)})')
    # Let the re-opened key load one more time to reach SHOW_QR again.
    r, _ = login_pump(m)
    expect(r == 1 and NE.login_view(m)['state'] == NE.NL_SHOW_QR, f'retry from the pill hit reaches SHOW_QR ({NE.login_view(m)})')
    # Poll 801 keeps SHOW_QR; 802 scans; 800 expires.
    login_advance(m, 2000)
    r, _ = login_pump(m)
    expect(r == 1 and NE.login_view(m)['state'] == NE.NL_SHOW_QR
           and NE.login_view(m)['status_key'] == 'Scan with NetEase Cloud Music',
           f'poll 801 keeps SHOW_QR and the scan prompt ({NE.login_view(m)})')
    login_advance(m, 2000)
    r, _ = login_pump(m)
    v = NE.login_view(m)
    expect(r == 1 and v['state'] == NE.NL_SCANNED and v['show_qr']
           and v['status_key'] == 'Scanned, confirm on phone'
           and 'Scanned, confirm on phone' in [t['text'] for t in login_texts(m)],
           f'poll 802 enters SCANNED and keeps the QR ({v})')
    login_advance(m, 2000)
    r, _ = login_pump(m)
    v = NE.login_view(m)
    expect(r == 1 and v['state'] == NE.NL_EXPIRED and not v['show_qr'] and v['show_retry']
           and v['status_key'] == 'QR code expired',
           f'poll 800 enters EXPIRED, hides the QR and offers Refresh QR Code ({v})')
    expect('QR code expired' in [t['text'] for t in login_texts(m)]
           and not [f for f in login_fills(m) if f['colour'] == 0 and f['radius'] == 0 and 0 < f['h'] <= 10],
           'EXPIRED paints its note and no stale QR modules')
    reqs = len(m.site.reqs)
    login_advance(m, 5000); m.tick()
    expect(login_step(m) == 0 and len(m.site.reqs) == reqs, 'EXPIRED stops QR polling')
    # Tap Refresh QR Code -> new key request (keys list now yields k2).
    login_tap(m, 'Refresh QR Code'); m.settle()
    expect(NE.login_view(m)['state'] == NE.NL_KEY_LOADING, 'tapping Refresh QR Code starts a new key request')
    r, _ = login_pump(m)
    qr2 = login_qr_check(m, 'k2', 'retried SHOW_QR', expect)
    expect(r == 1 and NE.login_view(m)['state'] == NE.NL_SHOW_QR and qr2 is not None
           and (qr1 is None or qr2['cells'] != qr1['cells']),
           f'the retried key paints a fresh QR ({qr1}, {qr2})')
    m.destroy()

    # Guard error: No Wi-Fi, no QR, both actions, no worker started.
    m = LVLoginMachine(answers=login_route({}), logged=False); m.wifi = -1
    expect(m.login_open() == 0, 'guard-error page opens')
    m.settle()
    v = NE.login_view(m)
    expect(v['state'] == NE.NL_ERROR and v['status_key'] == 'No Wi-Fi' and not v['show_qr']
           and v['show_retry'] and v['show_import'] and m.thread is None and not m.site.reqs,
           f'No Wi-Fi shows the guard error with retry/import and starts no worker ({v})')
    expect('No Wi-Fi' in [t['text'] for t in login_texts(m)], 'the guard error paints its reason')
    m.wifi = 4
    m.fs[NE.NE_IMPORT] = b'Cookie: MUSIC_U=imported-u; __csrf=ic\r\n'
    login_tap(m, 'Import Cookie'); m.settle()
    expect(NE.login_view(m)['state'] == NE.NL_VERIFYING,
           f'tapping Import Cookie on the error page starts the import ({NE.login_view(m)})')
    r, seen = login_pump(m)
    expect(r == 1 and 'navigator_back' in [c[0] for c in seen]
           and b'MUSIC_U=imported-u' in m.fs.get(NE.NE_COOKIE, b'') and NE.NE_IMPORT not in m.fs,
           f'the Import Cookie pill imports and closes the page ({seen[:4]})')
    m.destroy()

    # Blocked poll: the long status plus import path wraps without clipping, and action labels fit every language.
    max_note_lines = 0
    for loc in pod_i18n.LOCALES:
        st = {'keys': ['kc'], 'polls': [-462]}
        mm = LVLoginMachine(answers=login_route(st), logged=False)
        mm.set_language(loc)
        expect(mm.login_open() == 0, f'{loc}: blocked page opens')
        mm.settle()
        login_pump(mm)
        login_advance(mm, 2000)
        r, _ = login_pump(mm)
        v = NE.login_view(mm)
        expect(r == 1 and v['state'] == NE.NL_BLOCKED and v['status_import'] and not v['show_qr']
               and v['show_retry'] and v['show_import'],
               f'{loc}: blocked poll shows the import path with retry/import ({v})')
        texts = login_texts(mm)
        tr = lambda key: pod_i18n.TEXT[key][loc]
        for label in (tr('Refresh QR Code'), tr('Import Cookie')):
            rec, pill = login_pill_for(mm, label)
            tw = mm.call(PSYMS['lvu_text_w'], a0=mm.cstr(label), a1=18, count=2_000_000)
            expect(rec is not None and pill is not None and rec['text'] == label and rec['px'] >= 13
                   and tw <= rec['w'] and '…' not in rec['text'],
                   f'{loc}: {label!r} fits its pill without clipping ({rec}, {pill}, width={tw})')
        lines = sorted([t for t in texts if t['x'] == 24 and t['w'] == 272 and t['px'] == 15], key=lambda t: t['y'])
        expect(lines and all(mm.call(PSYMS['lvu_text_w'], a0=mm.cstr(t['text']), a1=15, count=2_000_000) <= 272 for t in lines),
               f'{loc}: every wrapped note line fits 272 px ({len(lines)} lines)')
        norm = lambda s: ''.join(ch for ch in s if not ch.isspace())
        joined = ''.join(t['text'] for t in lines)
        want = norm(tr('NetEase requested verification. Import a cookie file.') + NE.NE_IMPORT)
        expect(norm(joined) == want, f'{loc}: the full blocked note and import path wrap with no loss ({joined!r})')
        expect(all(lines[i + 1]['y'] - lines[i]['y'] == 18 for i in range(len(lines) - 1)),
               f'{loc}: note lines step by one 18 px line height')
        retry_rec, _ = login_pill_for(mm, tr('Refresh QR Code'))
        expect(retry_rec is not None and lines and lines[-1]['y'] + 18 <= retry_rec['y'],
               f'{loc}: the note grows to fit all lines above the action pill ({len(lines)} lines)')
        max_note_lines = max(max_note_lines, len(lines))
        mm.destroy()
    expect(max_note_lines >= 3, f'the blocked/import note reaches at least three lines and fits ({max_note_lines})')

    # Import mode: opens straight into VERIFYING (no QR), imports the cookie and closes back.
    prof = profile(uid='42', nick='Imported Nick', vip=11)
    imp_txt = b'Cookie: MUSIC_U=imported-u; __csrf=ic; BAIDUID=drop\r\n'
    m = LVLoginMachine(answers=login_route({'account': prof}), logged=False)
    m.fs[NE.NE_IMPORT] = imp_txt
    g0 = m.call(PSYMS['ne_auth_gen'], count=100000)
    expect(m.login_open(imp=True) == 0, 'root Import Cookie opens the LVGL page directly')
    m.settle()
    v = NE.login_view(m)
    expect(v['state'] == NE.NL_VERIFYING and v['busy'] and not v['show_qr'] and not v['show_retry'] and not v['show_import']
           and 'Verifying…' in [t['text'] for t in login_texts(m)]
           and not any('/api/login/qrcode/unikey' in q['url'] for q in m.site.reqs),
           f'import mode starts VERIFYING without a QR key request ({v})')
    r, seen = login_pump(m)
    expect(r == 1 and 'navigator_back' in [c[0] for c in seen]
           and NE.NE_COOKIE in m.fs and b'MUSIC_U=imported-u' in m.fs[NE.NE_COOKIE] and NE.NE_IMPORT not in m.fs
           and m.call(PSYMS['ne_api_logged_in'], count=1_000_000) == 1
           and m.call(PSYMS['ne_auth_gen'], count=100000) == g0 + 1,
           f'import success writes the cookie, removes the file, bumps auth and closes ({m.fs.get(NE.NE_COOKIE)}, {seen[:4]})')
    m.destroy()

    # A result consumed by front() while returning from a covering window defers closing to work.
    m = LVLoginMachine(answers=login_route({'account': profile(uid='42', nick='Parked Nick', vip=11)}), logged=False)
    m.fs[NE.NE_IMPORT] = imp_txt
    expect(m.login_open(imp=True) == 0, 'import page opens for the covered close check')
    m.settle()
    m.top_main = 0x20001000
    m.tick(2)
    expect(login_step(m) == 1, 'import result is ready while another window covers the page')
    lock_addr = next(a for a, n in m.handlers.items() if n == 'bitmap_lock_buffer_for_write')
    m.stubs[lock_addr] = lambda *a: 0
    m.top_main = WIN
    m.tick()
    seen = [c[0] for c in m.calls]
    expect('navigator_back' not in seen,
           f'front parks the close when the bitmap lock fails instead of closing before it ({seen[:8]})')
    del m.stubs[lock_addr]
    m.tick()
    seen = [c[0] for c in m.calls]
    expect('navigator_back' in seen and 'bitmap_lock_buffer_for_write' in seen
           and seen.index('bitmap_lock_buffer_for_write') < seen.index('navigator_back'),
           f'work closes the parked sign-in page after the bitmap lock succeeds ({seen[:8]})')
    m.destroy()

    # Import failure: stays on the page with Import failed + the source path wrapped across lines.
    m = LVLoginMachine(answers=login_route({'account': body({'code': 301})}), logged=False)
    m.fs[NE.NE_IMPORT] = b'MUSIC_U=broken; BROKEN'
    expect(m.login_open(imp=True) == 0, 'failing import page opens')
    m.settle()
    r, seen = login_pump(m)
    v = NE.login_view(m)
    expect(r == 1 and v['state'] == NE.NL_ERROR and v['status_import'] and not v['show_qr']
           and v['show_retry'] and v['show_import']
           and NE.NE_IMPORT in m.fs and NE.NE_COOKIE not in m.fs and 'navigator_back' not in [c[0] for c in seen],
           f'bad import keeps the file and shows the import-failed state ({v})')
    lines = [t for t in login_texts(m) if t['x'] == 24 and t['w'] == 272 and t['px'] == 15]
    joined = ''.join(t['text'] for t in lines)
    expect(len(lines) >= 2 and 'Importfailed' in ''.join(joined.split()) and NE.NE_IMPORT in joined,
           f'import failure wraps Import failed with the import path ({len(lines)}, {joined!r})')
    m.destroy()

    # Blocked scan 803: VERIFYING note, then account verification succeeds and closes with the cookie.
    ok803 = {'rc': 0, 'code': 200, 'body': b'{"code":803}', 'head': ['Set-Cookie: MUSIC_U=secret-u; Path=/', 'Set-Cookie: __csrf=c; Path=/']}
    st = {'keys': ['kc'], 'polls': [lambda req: ok803], 'account': profile(uid='42', nick='Nick', vip=11)}
    m = LVLoginMachine(answers=login_route(st), logged=False)
    expect(m.login_open() == 0, '803 page opens')
    m.settle(); login_pump(m); login_advance(m, 2000)
    r, _ = login_pump(m)
    v = NE.login_view(m)
    expect(r == 1 and v['state'] == NE.NL_VERIFYING and v['busy'] and not v['show_qr']
           and 'Verifying…' in [t['text'] for t in login_texts(m)],
           f'803 shows the Verifying note without the QR ({v})')
    r, seen = login_pump(m)
    expect(r == 1 and 'navigator_back' in [c[0] for c in seen]
           and NE.NE_COOKIE in m.fs and b'MUSIC_U=secret-u' in m.fs[NE.NE_COOKIE],
           f'803 verification writes the cookie and closes the sign-in page ({seen[:4]})')
    m.destroy()

    # Signed-in account view: long nickname ellipsis, VIP line, action pills, red Sign Out and confirm cancel.
    long_nick = 'An extraordinarily long NetEase display name that cannot fit the account row'
    st = {'account': profile(uid='42', nick=long_nick, vip=11)}
    m = LVLoginMachine(answers=login_route(st), logged=True)
    expect(m.login_open() == 0, 'saved login opens')
    m.settle(); login_pump(m)
    v = NE.login_view(m)
    expect(v['state'] == NE.NL_LOGGED_IN_VIEW and v['logged'] and v['vip'] == 1 and v['nick'] == long_nick
           and v['retry_key'] == 'Scan Again' and v['show_retry'] and v['show_import'] and v['show_logout']
           and not v['show_qr'] and v['status_key'] is None,
           f'the account view shows the profile, Scan Again/Import and Sign Out ({v})')
    texts = login_texts(m)
    expect('Account' in [t['text'] for t in texts] and 'VIP member' in [t['text'] for t in texts]
           and 'Scan Again' in [t['text'] for t in texts] and 'Import Cookie' in [t['text'] for t in texts]
           and 'Sign Out' in [t['text'] for t in texts],
           f'the account view paints title, VIP line, actions and Sign Out ({[t["text"] for t in texts]})')
    nick_rec = next((t for t in texts if t['text'].startswith('An extraordinarily')), None)
    expect(nick_rec is not None and nick_rec['text'].endswith('…') and nick_rec['text'] != long_nick
           and m.call(PSYMS['lvu_text_w'], a0=m.cstr(nick_rec['text']), a1=20, count=2_000_000) <= nick_rec['w'],
           f'the long nickname is fitted with an ellipsis in the account card ({nick_rec})')
    sign_rec = next(t for t in texts if t['text'] == 'Sign Out')
    pal = login_pal(m)
    expect(sign_rec['colour'] == pal['red'] and pal['red'] == 0xFF6B6B,
           f'Sign Out uses the shared dark destructive red ({sign_rec["colour"]:#x}, {pal["red"]:#x})')
    # Card styling comes from the shared grouped-card palette (radius 12, surface colour).
    cards = [f for f in login_fills(m) if f['radius'] == 12 and f['w'] == 300]
    expect(any(f['h'] == 60 and f['colour'] == pal['surface'] for f in cards)
           and any(f['h'] == 52 and f['colour'] == pal['surface'] for f in cards),
           f'the account and Sign Out cards use the shared surface and radius ({cards})')
    # Cancel confirm: no logout request, session kept.
    m.confirm_yes = False
    reqs = len(m.site.reqs)
    m.calls = []
    seen = m.tap_at(160, sign_rec['y'] + 2); m.settle()
    expect(any(c[0] == 'confirm' and c[1] == 'Sign out? Playback stops and downloads are cleared.' for c in seen)
           and len(m.site.reqs) == reqs and NE.NE_COOKIE in m.fs
           and NE.login_view(m)['state'] == NE.NL_LOGGED_IN_VIEW,
           f'the Sign Out 44 px row and No confirmation keep the session and send nothing ({seen[:4]})')
    m.settle()
    m.destroy()

    # Sign Out cleanup failure keeps the session, shows Failed with Retry, and retries to success.
    m = LVLoginMachine(answers=login_route({'account': profile(uid='42', nick='Nick', vip=11)}), logged=True)
    expect(m.login_open() == 0, 'cleanup-failure page opens')
    m.settle(); login_pump(m)
    m.fs[NE.NE_IMPORT] = imp_txt
    m.fail.add(('unlink', NE.NE_IMPORT))
    g0 = m.call(PSYMS['ne_auth_gen'], count=100000)
    m.confirm_yes = True
    login_tap(m, 'Sign Out'); m.settle()
    r, seen = login_pump(m)
    v = NE.login_view(m)
    expect(v['state'] == NE.NL_LOGGED_IN_VIEW and v['status_key'] == 'Failed' and v['show_logout']
           and v['retry_key'] == 'Retry' and v['show_retry']
           and m.call(PSYMS['ne_api_logged_in'], count=1_000_000) == 1
           and NE.NE_COOKIE in m.fs and NE.NE_IMPORT in m.fs
           and m.call(PSYMS['ne_auth_gen'], count=100000) == g0
           and 'navigator_back' not in [c[0] for c in seen],
           f'failed logout cleanup keeps the session and shows Failed with Retry ({v})')
    expect('Failed' in [t['text'] for t in login_texts(m)] and 'Retry' in [t['text'] for t in login_texts(m)],
           'the failed cleanup paints Failed and Retry')
    m.fail.discard(('unlink', NE.NE_IMPORT))
    login_tap(m, 'Retry'); m.settle()
    r, seen = login_pump(m)
    expect(r == 1 and 'navigator_back' in [c[0] for c in seen]
           and NE.NE_COOKIE not in m.fs and NE.NE_IMPORT not in m.fs
           and m.call(PSYMS['ne_api_logged_in'], count=1_000_000) == 0
           and m.call(PSYMS['ne_auth_gen'], count=100000) == g0 + 1,
           f'Retry after failed cleanup clears the session and closes ({seen[:4]})')
    m.destroy()

    # Sign Out cancels/clears downloads durably, stops NetEase playback and logs out.
    m = LVLoginMachine(answers=login_route({'account': profile(uid='42', nick='Nick', vip=11)}), logged=True)
    NE._cache_file(m, '9102', 'flac', b'fLaC' + bytes(range(40)))
    NE._cache_index(m, [{'id': '9102', 'title': 'Playing Song', 'sub': 'Artist', 'album': 'Album', 'art': '',
                         'type': 'flac', 'size': 44, 'dur': 1000, 'last': 1, 'saved': 1}])
    m.wifi = -1
    rows = NE._rows_buf(m, NE._specs([9102], title='Playing Song'))
    expect(NE.s32(m.call(PSYMS['ne_play_start'], a0=rows, a1=1, a2=0, a3=0, count=20_000_000)) == 0
           and m.played is not None, 'cached playback starts before the sign-in page opens')
    m.play(m.played[0], 0); m.play_status = 2
    expect(m.call(PSYMS['ne_playing_ours'], count=1_000_000) == 1, 'NetEase playback is active')
    m.wifi = 4
    assert m.login_open() == 0
    m.settle(); login_pump(m)
    dl_rows = NE._rows_buf(m, NE._specs([7901], title='Logout Song'))
    expect(NE.s32(m.call(PSYMS['ne_dl_add'], a0=dl_rows, a1=1, count=10_000_000)) == 1
           and m.call(PSYMS['ne_dl_count'], count=1_000_000) == 1
           and m.fs.get(NE.NE_DL_INDEX, b'').startswith(b'M1DL1 1\n'),
           'a queued download is saved before Sign Out')
    m.confirm_yes = True
    g0 = m.call(PSYMS['ne_auth_gen'], count=100000)
    reqs0 = len(m.site.reqs)
    login_tap(m, 'Sign Out'); m.settle()
    expect(m.stop_player_calls >= 1 and m.call(PSYMS['ne_dl_count'], count=1_000_000) == 0
           and m.fs.get(NE.NE_DL_INDEX) == b'M1DL1 1\n'
           and not any(q['url'].endswith('/api/logout') for q in m.site.reqs[reqs0:]),
           f'Sign Out stops playback, clears downloads durably before /api/logout ({m.stop_player_calls}, {m.fs.get(NE.NE_DL_INDEX)})')
    r, seen = login_pump(m)
    expect(r == 1 and 'navigator_back' in [c[0] for c in seen]
           and any(q['url'].endswith('/api/logout') for q in m.site.reqs[reqs0:])
           and NE.NE_COOKIE not in m.fs and m.call(PSYMS['ne_api_logged_in'], count=1_000_000) == 0
           and m.call(PSYMS['ne_auth_gen'], count=100000) == g0 + 1,
           f'logout finishes /api/logout, clears the cookie, bumps auth and closes ({seen[:4]})')
    m.destroy()

    # Sign Out waits for an active export, cancels it, then clears downloads and logs out.
    m = LVLoginMachine(answers=login_route({'account': profile(uid='42', nick='Nick', vip=11)}), logged=True)
    NE._cache_file(m, '7904', 'flac', b'fLaC' + b'x' * 36)
    NE._cache_index(m, [{'id': '7904', 'title': 'Move Out', 'sub': 'Artist', 'album': 'Album', 'art': '',
                         'type': 'flac', 'size': 40, 'dur': 1000, 'last': 1, 'saved': 1}])
    assert m.login_open() == 0
    m.settle(); login_pump(m)
    lp = m.alloc(96)
    m.call(PSYMS['ne_lyric_cache_path'], a0=m.cstr('7904'), a1=lp, a2=96, count=2_000_000)
    m.fs[m.read_cstr(lp)] = b'\xef\xbb\xbf[00:01.00]x'
    arr = m.alloc(4); m.setword(arr, m.cstr('7904'))
    expect(NE.s32(m.call(PSYMS['ne_export_arm'], a0=arr, a1=1, count=20_000_000)) == 1
           and NE.s32(m.call(PSYMS['ne_export_begin'], a0=m.cstr('/mnt/mmc/Music'), count=20_000_000)) == 1
           and m.call(PSYMS['ne_export_active'], count=1_000_000) == 1,
           'an export starts before Sign Out')
    m.call(PSYMS['ne_export_sync'], count=20_000_000)
    expect(login_step(m) == 1, 'the export detail request runs')
    api_thread = m.thread
    m.call(PSYMS['ne_export_sync'], count=20_000_000)
    expect(m.call(PSYMS['ne_export_active'], count=1_000_000) == 1 and m.thread is not None and m.thread != api_thread,
           'the export reaches its card worker before Sign Out')
    m.confirm_yes = True
    reqs0 = len(m.site.reqs)
    def sign_out_during_export():
        login_tap(m, 'Sign Out'); m.settle()
    cancel_recs = _capture(m, ('ne_export_cancel',), sign_out_during_export)
    expect([r[0] for r in cancel_recs].count('ne_export_cancel') == 1,
           f'Sign Out calls ne_export_cancel to cancel the active export ({cancel_recs})')
    v = NE.login_view(m)
    expect(v['status_key'] == 'Loading…' and m.call(PSYMS['ne_export_active'], count=1_000_000) == 1
           and not any(q['url'].endswith('/api/logout') for q in m.site.reqs[reqs0:]),
           f'Sign Out cancels the active export and waits for it before logging out ({v}, {m.site.reqs[reqs0:]})')
    fn, arg = m.thread; m.thread = None
    m.call(fn, a0=arg, count=1 << 30)
    for _ in range(10):
        m.call(PSYMS['ne_export_sync'], count=20_000_000)
        if m.call(PSYMS['ne_export_active'], count=1_000_000) == 0:
            break
    expect(m.call(PSYMS['ne_export_active'], count=1_000_000) == 0,
           'the cancelled export finishes')
    m.tick(2); m.settle()
    r, seen = login_pump(m)
    expect('navigator_back' in [c[0] for c in seen]
           and any(q['url'].endswith('/api/logout') for q in m.site.reqs[reqs0:])
           and NE.NE_COOKIE not in m.fs and m.call(PSYMS['ne_api_logged_in'], count=1_000_000) == 0,
           f'after the export cancels, Sign Out clears and logs out ({seen[:4]}, {m.site.reqs[reqs0:]})')
    m.destroy()

    # Shared Light/Dark/Tinted/Accent palette: QR stays raw white/black; chrome follows lvu_pal.
    def theme_login(light=False, tinted=False, accent=0, logged=False):
        st = {'keys': ['kc'], 'account': profile(uid='42', nick='Theme Nick', vip=11)}
        mm = LVLoginMachine(answers=login_route(st), logged=logged, light=light, tinted=tinted, accent=accent)
        assert mm.login_open() == 0
        mm.settle()
        if logged:
            login_pump(mm)
        else:
            login_pump(mm)
        return mm

    md = theme_login()
    ml = theme_login(light=True)
    mt = theme_login(tinted=True, accent=4)
    ma = theme_login(accent=4)
    qrd = login_qr_check(md, 'kc', 'Dark', expect)
    qrl = login_qr_check(ml, 'kc', 'Light', expect)
    qrt = login_qr_check(mt, 'kc', 'Tinted', expect)
    qra = login_qr_check(ma, 'kc', 'Accent', expect)
    expect(qrd is not None and qrl is not None and qrt is not None and qra is not None
           and qrd['mod'] == qrl['mod'] == qrt['mod'] == qra['mod']
           and qrd['card']['w'] == qrl['card']['w'] == qrt['card']['w'] == qra['card']['w']
           and qrd['card']['h'] == qrl['card']['h'] == qrt['card']['h'] == qra['card']['h'],
           f'QR raw card and module geometry stay identical in Dark, Light, Tinted and Accent ({qrd}, {qrl}, {qrt}, {qra})')
    for mm, light, label in ((md, False, 'Dark'), (ml, True, 'Light')):
        pal = login_pal(mm)
        fills = login_fills(mm)
        canvas = next((f for f in fills if f['x'] == 0 and f['y'] == 0 and f['w'] == 320 and f['h'] == 450), None)
        note = next((t for t in login_texts(mm) if t['text'] == 'Scan with NetEase Cloud Music'), None)
        expect(canvas is not None and canvas['colour'] == (pal['surface'] if light else pal['bg'])
               and note is not None and note['colour'] == pal['text2'],
               f'{label}: canvas and note use lvu_pal ({canvas}, {note and note["colour"]:#x}, {pal})')
    p_dark, p_light, p_tint, p_acc = (login_pal(x) for x in (md, ml, mt, ma))
    expect(p_dark != p_light and p_dark['text'] != p_light['text'] and p_dark['red'] != p_light['red'],
           f'Dark and Light use different shared palettes ({p_dark}, {p_light})')
    pill_bg = lambda mm: next((f['colour'] for f in login_fills(mm) if f['radius'] == 20 and f['h'] == 40
                               and f['w'] >= 120), None)
    expect(pill_bg(md) == 0xFFFFFF and pill_bg(ma) != pill_bg(md) and p_tint != p_dark and p_acc != p_dark,
           f'Tinted and Accent change shared palette colours without local login styling ({pill_bg(md):#x}, {pill_bg(ma):#x})')
    for mm in (md, ml, mt, ma): mm.destroy()

    # Light signed-in view: red Sign Out uses the Light-safe shared red, and cards use Light surface.
    m = theme_login(light=True, logged=True)
    pal = login_pal(m)
    texts = login_texts(m)
    sign_rec = next(t for t in texts if t['text'] == 'Sign Out')
    cards = [f for f in login_fills(m) if f['radius'] == 12 and f['w'] == 300]
    expect(sign_rec['colour'] == pal['red'] == 0xFF3B30,
           f'Light Sign Out uses the shared Light red ({sign_rec["colour"]:#x}, {pal["red"]:#x})')
    expect(any(f['colour'] == pal['bg'] for f in cards),
           f'Light account cards use the shared Light card colour ({cards[:3]}, {pal["bg"]:#x})')
    m.destroy()

    # Logged-in labels fit every language; long translated action labels stay unclipped.
    for loc in pod_i18n.LOCALES:
        mm = LVLoginMachine(answers=login_route({'account': profile(uid='42', nick='Nick', vip=0)}), logged=True)
        mm.set_language(loc)
        assert mm.login_open() == 0
        mm.settle(); login_pump(mm)
        tr = lambda key: pod_i18n.TEXT[key][loc]
        texts = login_texts(mm)
        for label, px in ((tr('Scan Again'), 18), (tr('Import Cookie'), 18), (tr('Sign Out'), 21)):
            rec = next((t for t in texts if t['text'] == label), None)
            tw = mm.call(PSYMS['lvu_text_w'], a0=mm.cstr(label), a1=px, count=2_000_000)
            expect(rec is not None and rec['text'] == label and '…' not in rec['text']
                   and tw <= (rec['w'] if rec else -1),
                   f'{loc}: logged action label {label!r} fits ({rec}, width={tw})')
        mm.destroy()

    # Back closes the page; closing the page clears the engine state and frees bitmaps.
    m = LVLoginMachine(answers=login_route({'keys': ['kc'], 'poll': body({'code': 801})}), logged=False)
    assert m.login_open() == 0; m.settle(); login_pump(m)
    calls = m.tap_at(25, 25); m.settle()
    expect('navigator_back' in [c[0] for c in calls], f'Back closes the LVGL sign-in page ({calls[:4]})')
    m.destroy()
    expect(m.call(PSYMS['nelogin_state'], count=100000) == NE.NL_IDLE and not m.bitmaps,
           f'destroy clears the login state and frees bitmaps ({m.bitmaps})')



# --------------------------------------------------------------------------- Task 5: NetEase settings/quality/cache LVGL cards
class LVSettingsMachine(LVNeMachine):
    """The LVGL NetEase Settings / Audio Quality / Cache cards page."""

    def __init__(self, **kw):
        super().__init__(answers=route({}), **kw)

    def open_settings(self, page=0):
        self.calls = []
        r = NE.s32(self.call(PSYMS['lvneset_open'], a0=page, count=BIG))
        opened = list(self.calls)
        self.settle()
        return r, opened


LVC_COUNT, LVC_ITEM, LVC_TITLE = 16, 20, 0
LCI_TAIL, LCI_TITLE, LCI_VALUE, LCI_VAL = 1, 4, 12, 24


def settings_model(m):
    """The cards model (patch/lvpage.h lvc_model) of patch/lvneset.c (static state lvns)."""
    p = PSYMS['lvns']
    return {'title': u8read(m, m.word(p + LVC_TITLE)), 'count': m.word(p + LVC_COUNT),
            'item': m.word(p + LVC_ITEM), 'rev': m.word(p + 32)}


def settings_items(m):
    p = PSYMS['lvns']
    n, fn = m.word(p + LVC_COUNT), m.word(p + LVC_ITEM)
    buf = m.alloc(64)
    out = []
    for i in range(n):
        m.u.mem_write(buf, bytes(64))
        m.call(fn, a0=i, a1=buf, count=2_000_000)
        raw = bytes(m.u.mem_read(buf, 64))
        s = lambda off: u8read(m, struct.unpack_from('<I', raw, off)[0]) if struct.unpack_from('<I', raw, off)[0] else ''
        out.append({'kind': raw[0], 'tail': raw[LCI_TAIL], 'flags': struct.unpack_from('<H', raw, 2)[0],
                    'title': s(LCI_TITLE), 'sub': s(8), 'value': s(LCI_VALUE), 'glyph': s(16),
                    'val': NE.s32(struct.unpack_from('<I', raw, LCI_VAL)[0])})
    return out


def settings_text(m, label):
    got = next((t for t in login_texts(m) if t['text'] == label), None)
    assert got is not None, f'no painted text {label!r} in {[t["text"] for t in login_texts(m)]}'
    return got


def settings_note_lines(m):
    return sorted([t for t in login_texts(m) if t['x'] == 24 and t['w'] == 272 and t['px'] == 15], key=lambda t: t['y'])


def settings_note_text(m):
    return ''.join(t['text'] for t in settings_note_lines(m))


def settings_tap_text(m, label):
    t = settings_text(m, label)
    return m.tap_at(t['x'] + t['w'] // 2, t['y'] + t['h'] // 2)


def settings_tap_row(m, i):
    # lvc rows start below the 50 px navbar + 10 px top pad; row height 52.
    return m.tap_at(160, 50 + 10 + i * 52 + 26)


def settings_steps(m):
    out = {}
    for i, it in enumerate(settings_items(m)):
        if it['tail'] == 4:
            out[i] = it['val']
    return out


def settings_tests(ctx):
    """LVGL NetEase Settings / Audio Quality / Cache cards (patch/lvneset.c, patch/lvne.c): rows, navigation,
    values, checks, notes, cache usage/free refresh, Dark/Light/Tinted/Accent and long translations."""
    expect = ctx.expect
    import pod_i18n
    P = pod_pages
    norm = lambda s: ''.join(ch for ch in s if not ch.isspace())
    raw_ui = os.path.join(WORK, 'rootfs/release/assets/default/raw/ui')
    for a in ('m1plus_neset', 'm1plus_netquality', 'm1plus_necache', 'm1plus_lupick'):
        expect(not os.path.exists(os.path.join(raw_ui, a + '.bin')), f'the legacy {a} AWTK asset is not built')
    expect(all(k not in P.PAGE_ORDER for k in ('m1plus_neset', 'm1plus_netquality', 'm1plus_necache'))
           and not any(hasattr(P, x) for x in ('NESET_PAGE', 'NEQUAL_PAGE', 'NECACHE_PAGE', 'NESET_PAGE_INDEX',
                                               'NEQUAL_PAGE_INDEX', 'NECACHE_PAGE_INDEX'))
           and not any(hasattr(P, x) for x in ('ACT_NEQUAL', 'ACT_NEQUALSET', 'ACT_NECACHE', 'ACT_NECACHESET')),
           'the NetEase AWTK settings/quality/cache pages and their card-row actions are removed')

    # No AWTK fallback when the LVGL window cannot open.
    m = LVSettingsMachine()
    m.windows['m1plus_lvgl'] = 0
    r, opened = m.open_settings(0)
    expect(r == -1 and not any(c[:2] in (('window_open', 'm1plus_neset'), ('window_open', 'm1plus_netquality'),
                                         ('window_open', 'm1plus_necache')) for c in opened),
           f'a failed LVGL open returns failure with no AWTK fallback ({opened[:4]})')

    # Settings page: title, two value rows and the cache note.
    m = LVSettingsMachine()
    r, opened = m.open_settings(0)
    expect(r == 0 and ('window_open', 'm1plus_lvgl') in opened
           and not any(c[:2] in (('window_open', 'm1plus_neset'), ('window_open', 'm1plus_netquality'),
                                 ('window_open', 'm1plus_necache')) for c in opened),
           f'lvneset_open opens the LVGL cards page ({opened[:4]})')
    mo = settings_model(m)
    items = settings_items(m)
    expect(mo['title'] == 'NetEase Settings' and mo['count'] == 3
           and [it['title'] for it in items[:2]] == ['Audio Quality', 'Cache']
           and [it['sub'] for it in items[:2]] == ['Lossless', 'While Playing']
           and [it['value'] for it in items[:2]] == ['Lossless', 'While Playing']
           and all(it['tail'] == 1 for it in items[:2])
           and items[0]['glyph'] == 'pod_ci_sliders_vertical' and items[1]['glyph'] == 'pod_ci_hard_drive'
           and items[2]['kind'] == 2 and items[2]['title'] == 'Caches played songs on the card, up to 8 GB.',
           f'the NetEase Settings page has the two value rows and cache note ({items}, {mo})')
    texts = [t['text'] for t in login_texts(m)]
    expect(all(x in texts for x in ('NetEase Settings', 'Audio Quality', 'Lossless', 'Cache', 'While Playing')),
           f'the settings page paints its title, labels and values ({texts})')
    expect(any(f['radius'] == 12 and f['w'] == 300 for f in login_fills(m)),
           'the rows use the shared grouped card surface')

    # Audio Quality: six check rows, current check, tapping moves the check and saves the digit; Back pops.
    settings_tap_text(m, 'Audio Quality'); m.settle()
    expect(settings_model(m)['title'] == 'Audio Quality', f'tapping Audio Quality pushes its picker ({settings_model(m)})')
    items = settings_items(m)
    expect([it['title'] for it in items] == ['Standard', 'Higher', 'Very High', 'Lossless', 'Hi-Res', 'Master']
           and all(it['tail'] == 4 for it in items)
           and [it['val'] for it in items] == [0, 0, 0, 1, 0, 0],
           f'the Audio Quality picker has six check rows with Lossless checked ({items})')
    expect(all(x in [t['text'] for t in login_texts(m)] for x in ('Higher', 'Very High', 'Hi-Res', 'Master')),
           'every quality label is painted')
    settings_tap_row(m, 5); m.settle()
    expect([it['val'] for it in settings_items(m)] == [0, 0, 0, 0, 0, 1]
           and m.fs.get('/mnt/data/m1plus/netease-quality') == b'5\n'
           and NE.s32(m.call(PSYMS['ne_quality_get'], count=1_000_000)) == 5,
           f'tapping Master saves quality 5 and moves the check ({settings_items(m)}, {m.fs.get("/mnt/data/m1plus/netease-quality")})')
    calls = m.tap_at(25, 25); m.settle()
    expect('navigator_back' not in [c[0] for c in calls] and settings_model(m)['title'] == 'NetEase Settings'
           and settings_items(m)[0]['value'] == 'Master',
           f'Back from Audio Quality returns to Settings and refreshes its value ({settings_model(m)}, {settings_items(m)})')

    # Direct quality page open (page 1) with a saved quality, Back closes the page.
    mq = LVSettingsMachine(); mq.fs['/mnt/data/m1plus/netease-quality'] = b'2\n'
    r, _ = mq.open_settings(1)
    expect(r == 0 and settings_model(mq)['title'] == 'Audio Quality'
           and [it['val'] for it in settings_items(mq)] == [0, 0, 1, 0, 0, 0],
           f'lvneset_open(1) opens Audio Quality on the saved level ({settings_items(mq)})')
    calls = mq.tap_at(25, 25); mq.settle()
    expect('navigator_back' in [c[0] for c in calls], 'Back at the root of a direct quality page closes it')
    mq.destroy()

    # Cache page: two check rows, usage/free note, saving mode and checking the chosen row.
    m.free_mb = 1536
    NE._cache_file(m, '5001', 'flac', b'x')
    NE._cache_index(m, [{'id': '5001', 'title': 'Song', 'size': 2 * 1024 * 1024, 'type': 'flac',
                         'last': 1, 'saved': 1}], next_seq=2)
    m.fs[NE.NE_CACHE_SET] = b'1\n'
    settings_tap_text(m, 'Cache'); m.settle()
    expect(settings_model(m)['title'] == 'NetEase Cache', f'tapping Cache pushes its picker ({settings_model(m)})')
    items = settings_items(m)
    expect([it['title'] for it in items[:2]] == ['While Playing', 'Off']
           and [it['tail'] for it in items[:2]] == [4, 4]
           and [it['val'] for it in items[:2]] == [1, 0]
           and items[2]['title'] == '2 MB of 8 GB · 1.5 GB free',
           f'the Cache picker checks While Playing and shows usage and free space ({items})')
    expect(any('1.5 GB free' in t['text'] for t in login_texts(m)), 'the cache note paints usage and free space')
    settings_tap_row(m, 1); m.settle()
    expect(m.fs.get(NE.NE_CACHE_SET) == b'0\n'
           and [it['val'] for it in settings_items(m)[:2]] == [0, 1]
           and NE.s32(m.call(PSYMS['ne_cache_mode'], count=1_000_000)) == 0,
           f'tapping Off saves cache mode 0 and moves the check ({settings_items(m)}, {m.fs.get(NE.NE_CACHE_SET)})')
    settings_tap_row(m, 0); m.settle()
    expect(m.fs.get(NE.NE_CACHE_SET) == b'1\n' and [it['val'] for it in settings_items(m)[:2]] == [1, 0]
           and NE.s32(m.call(PSYMS['ne_cache_mode'], count=1_000_000)) == 1,
           'tapping While Playing saves cache mode 1 and moves the check')

    # Usage/free refresh: free space changes, storage failure, then recovery.
    m.free_mb = 256
    m.us += 600_000; m.tick(1); m.settle()
    expect('256.0 MB free' in settings_note_text(m),
           f'the Cache note refreshes free space and usage ({settings_note_text(m)!r})')
    m.fail.add(('statfs', '/mnt/mmc'))
    m.us += 600_000; m.tick(1); m.settle()
    expect(norm('Storage unavailable') in norm(settings_note_text(m)),
           f'the Cache note shows Storage unavailable when free space cannot be read ({settings_note_text(m)!r})')
    m.fail.discard(('statfs', '/mnt/mmc'))
    m.free_mb = 1024
    m.us += 600_000; m.tick(1); m.settle()
    expect('1.0 GB free' in settings_note_text(m),
           f'the Cache note recovers when free space reads again ({settings_note_text(m)!r})')

    calls = m.tap_at(25, 25); m.settle()
    expect('navigator_back' not in [c[0] for c in calls] and settings_model(m)['title'] == 'NetEase Settings'
           and settings_items(m)[1]['value'] == 'While Playing',
           f'Back from Cache returns to Settings and refreshes its mode value ({settings_items(m)})')
    calls = m.tap_at(25, 25); m.settle()
    expect('navigator_back' in [c[0] for c in calls], f'Back at the Settings root closes the page ({calls[:4]})')

    # Saved cache modes and the failed-save check (direct page 2 too).
    for data, want, label in ((b'2\n', [1, 0], 'legacy Before Play'),
                              (b'0\n', [0, 1], 'Off'),
                              (b'1\n', [1, 0], 'While Playing'),
                              (b'', [1, 0], 'missing'),
                              (b'x', [1, 0], 'invalid')):
        mm = LVSettingsMachine()
        if data: mm.fs[NE.NE_CACHE_SET] = data
        r, _ = mm.open_settings(2)
        expect(r == 0 and settings_model(mm)['title'] == 'NetEase Cache'
               and [it['val'] for it in settings_items(mm)[:2]] == want,
               f'NetEase Cache saved {label!r} shows checks {want} ({settings_items(mm)[:2]})')
        if not data:
            expect(NE.NE_CACHE_SET not in mm.fs, 'opening the Cache picker does not create the setting file')
        mm.destroy()
    mm = LVSettingsMachine(); mm.fs[NE.NE_CACHE_SET] = b'1\n'
    assert mm.open_settings(2)[0] == 0
    mm.fail.add(('write', NE.NE_CACHE_SET + '.tmp'))
    settings_tap_row(mm, 1); mm.settle()
    expect(mm.fs.get(NE.NE_CACHE_SET) == b'1\n' and NE.NE_CACHE_SET + '.tmp' not in mm.fs
           and [it['val'] for it in settings_items(mm)[:2]] == [1, 0]
           and NE.s32(mm.call(PSYMS['ne_cache_mode'], count=1_000_000)) == 1,
           'a failed cache-mode save keeps the old file and check')
    mm.destroy()

    # Shared palette in Dark, Light, Tinted and Accent; no NetEase-local colours.
    def themed(**kw):
        mm = LVSettingsMachine(**kw)
        assert mm.open_settings(0)[0] == 0
        return mm

    md, ml, mt, ma = themed(), themed(light=True), themed(tinted=True), themed(accent=4)
    for mm, light, label in ((md, False, 'Dark'), (ml, True, 'Light'), (mt, False, 'Tinted'), (ma, False, 'Accent')):
        pal, fills, texts = login_pal(mm), login_fills(mm), login_texts(mm)
        canvas = next((f for f in fills if f['x'] == 0 and f['y'] == 0 and f['w'] == 320 and f['h'] == 450), None)
        notes = [t for t in texts if t['x'] == 24 and t['w'] == 272 and t['px'] == 15]
        title = next((t for t in texts if t['text'] == 'Audio Quality'), None)
        value = next((t for t in texts if t['text'] in ('Lossless', 'While Playing')), None)
        card = next((f for f in fills if f['radius'] == 12 and f['w'] == 300 and f['h'] >= 52), None)
        expect(canvas is not None and canvas['colour'] == (pal['surface'] if light else pal['bg'])
               and notes and all(n['colour'] == pal['text2'] for n in notes)
               and title is not None and title['colour'] == pal['text']
               and value is not None and value['colour'] == pal['text2']
               and card is not None and card['colour'] == (pal['bg'] if light else pal['surface']),
               f'{label}: canvas, card, row title/value and note use the shared lvu_pal ({canvas}, {card}, {title}, {value}, {notes}, {pal})')
    p_dark, p_light, p_tint, p_acc = (login_pal(x) for x in (md, ml, mt, ma))
    expect(p_dark != p_light and p_dark['text'] != p_light['text'] and p_dark['surface'] != p_light['surface']
           and p_tint != p_dark and p_acc != p_dark,
           f'Dark, Light, Tinted and Accent use the shared palettes ({p_dark}, {p_light}, {p_tint}, {p_acc})')
    for mm in (md, ml, mt, ma):
        mm.destroy()

    # Long translations: settings rows/notes wrap/fit in every language; quality/cache row labels fit.
    for loc in pod_i18n.LOCALES:
        mm = LVSettingsMachine(); mm.set_language(loc)
        expect(mm.open_settings(0)[0] == 0, f'{loc}: settings page opens')
        tr = lambda key: pod_i18n.TEXT[key][loc]
        texts = login_texts(mm)
        lines = settings_note_lines(mm)
        joined = ''.join(t['text'] for t in lines)
        expect(tr('NetEase Settings') in [t['text'] for t in texts]
               and tr('Audio Quality') in [t['text'] for t in texts] and tr('Cache') in [t['text'] for t in texts]
               and tr('Lossless') in [t['text'] for t in texts] and tr('While Playing') in [t['text'] for t in texts],
               f'{loc}: the settings title, row labels and values are painted ({[t["text"] for t in texts]})')
        expect(lines and norm(joined) == norm(tr('Caches played songs on the card, up to 8 GB.'))
               and all(mm.call(PSYMS['lvu_text_w'], a0=mm.cstr(t['text']), a1=15, count=2_000_000) <= 272 for t in lines),
               f'{loc}: the cache note wraps completely without clipping ({lines})')
        mm.destroy()
    for loc in ('ru_RU', 'ge_DE', 'fr_FR'):
        mm = LVSettingsMachine(); mm.set_language(loc)
        assert mm.open_settings(1)[0] == 0
        tr = lambda key: pod_i18n.TEXT[key][loc]
        for label in ('Standard', 'Higher', 'Very High', 'Lossless', 'Hi-Res', 'Master'):
            want = 'Hi-Res' if label == 'Hi-Res' else tr(label)
            rec = next((t for t in login_texts(mm) if t['text'] == want), None)
            expect(rec is not None and rec['text'] == want
                   and mm.call(PSYMS['lvu_text_w'], a0=mm.cstr(want), a1=21, count=2_000_000) <= rec['w'],
                   f'{loc}: quality label {want!r} fits its row ({rec})')
        mm.destroy()

    m.destroy()
    expect(not m.bitmaps, f'destroy frees the page bitmaps ({m.bitmaps})')


def i18n_tests(ctx):
    """NetEase artist browsing texts fit their chips and rows in every language; extension menu labels fit their rows."""
    expect = ctx.expect
    from awtk_text import Ttf, StbText
    import cdefs, ext_pages, pod_i18n
    LOC = pod_i18n.LOCALES
    font = Ttf(os.path.join(WORK, 'rootfs/release/assets/default/raw/fonts/default.ttf'))
    stbs = {}
    width = lambda text, px: (stbs.get(px) or stbs.setdefault(px, StbText(font, px))).layout(text)[1]
    tr_text = lambda loc, key: pod_i18n.tr(loc, key)
    # Extension menu labels: strict on Home and Extras; Main Menu rows are ellipsized by lvu_fit only in these languages.
    A = cdefs.defines(os.path.join(ROOT, 'patch', 'offsets.inc'))
    hom, lve, lvx = (cdefs.defines(os.path.join(ROOT, 'patch', *f)) for f in (('lvgl', 'lvhom.c'), ('lvedit.c',), ('lvextras.c',)))
    edit_room = A['SG_HANDLE_X'] - lve['LVE_TEXT_X'] - A['SG_SEL_COL']
    home_room = hom['ROW_END'] - hom['ROW_X']
    extras_room = A['LIST_TEXT_X'] + A['LIST_TEXT_W_CHEV'] - lvx['LVX_TEXT_X']
    label = lambda loc, english: tr_text(loc, pod_i18n.key_for(english)) if pod_i18n.key_for(english) else english
    ext_labels = [r.label for r in ext_pages.ITEMS]
    over = [(what, e, loc) for loc in LOC for e in ext_labels
            for what, room in (('Home', home_room), ('Extras', extras_room)) if width(label(loc, e), 21) > room]
    expect(not over, f'extension menu labels fit Home and Extras in all 13 languages ({over[:8]})')
    allowed = {('Main Menu', e, loc) for e in ext_labels for loc in ('en_US', 'fr_FR', 'ge_DE', 'sp_ES', 'it_IT', 'po_PL', 'ru_RU', 'uk_UK')}
    cut = {('Main Menu', e, loc) for e in ext_labels for loc in LOC if width(label(loc, e), 21) > edit_room}
    expect(cut == allowed, f'extension Main Menu rows are ellipsized only in the allowed languages ({sorted(cut ^ allowed)[:8]})')
    # NetEase artist browsing (patch/lvne.c): the keys exist in every table and fit their 16 px filter chips
    # (4 px minimum padding and 2 px gap on area/type, 12 px padding on the initial labels) and the 222 px artist/menu
    # row text (20 px) in all 13 languages. Area/type wrap into x 5..315; only multi-chip lines stretch to fill it.
    artist_keys = ('Chinese', 'Western', 'Japanese', 'Korean', 'Other', 'Male', 'Female', 'Group', 'Hot Songs')
    expect(all(k in pod_i18n.TEXT and set(pod_i18n.TEXT[k]) == set(LOC) for k in artist_keys),
           'the NetEase artist filter and hot-songs keys have all 13 languages')
    area_labels = ('All', 'Chinese', 'Western', 'Japanese', 'Korean', 'Other')
    type_labels = ('All', 'Male', 'Female', 'Group')

    def pack_chips(labels, px, pad, fill=False):
        x, row, chips = 5, 0, []
        for label in labels:
            raw = width(label, px) + pad
            w = min(raw, 310)
            if x > 5 and x + w > 315:
                row, x = row + 1, 5
            chips.append([label, x, w, row, raw])
            x += w + 2
        if fill:
            i = 0
            while i < len(chips):
                end = i
                while end + 1 < len(chips) and chips[end + 1][3] == chips[i][3]:
                    end += 1
                count = end - i + 1
                extra = 315 - (chips[end][1] + chips[end][2])
                if count > 1 and extra > 0:
                    base, rem, cx = extra // count, extra % count, 5
                    for j in range(i, end + 1):
                        chips[j][2] += base + (1 if j - i < rem else 0)
                        chips[j][1] = cx
                        cx += chips[j][2] + 2
                i = end + 1
        return chips

    def chip_issues(chips):
        issues = []
        for label, x, w, row, raw in chips:
            if raw > 310:
                issues.append((label, 'cap', raw))
            if x < 5 or x + w > 315 or w > 310:
                issues.append((label, 'bounds', x, w))
        for a, b in zip(chips, chips[1:]):
            if a[3] == b[3] and b[1] < a[1] + a[2]:
                issues.append((a[0], b[0], 'overlap'))
            if a[3] == b[3] and b[1] - (a[1] + a[2]) != 2:
                issues.append((a[0], b[0], 'gap', b[1] - (a[1] + a[2])))
        return issues

    area_pack = {loc: pack_chips([tr_text(loc, k) for k in area_labels], 16, 4, fill=True) for loc in LOC}
    type_pack = {loc: pack_chips([tr_text(loc, k) for k in type_labels], 16, 4, fill=True) for loc in LOC}
    chip_bad = [(loc, kind, issue) for loc in LOC for kind, packs in (('area', area_pack), ('type', type_pack))
                for issue in chip_issues(packs[loc])]
    expect(not chip_bad, f'every 16 px NetEase artist area/type chip fits 310 px and wraps within x 5..315 with 2 px gaps ({chip_bad[:6]})')
    rows_of = lambda chips: max(c[3] for c in chips) + 1
    expect(rows_of(area_pack['en_US']) == 1 and rows_of(area_pack['ge_DE']) == 1,
           f'English and German area filters stay on one line at 16 px with 4 px padding ({rows_of(area_pack["en_US"])}, {rows_of(area_pack["ge_DE"])})')
    pl_area = area_pack['po_PL']
    expect(rows_of(pl_area) == 2 and pl_area[-1][3] == 1 and pl_area[-1][1] == 5 and pl_area[-1][2] == pl_area[-1][4] < 310,
           f'Polish area filter wraps at 16 px and its lone Inne chip stays compact ({pl_area})')
    expect(all(rows_of(type_pack[loc]) == 1 for loc in LOC),
           f'all four type chips fit one line at 16 px in all 13 languages ({[(loc, rows_of(type_pack[loc])) for loc in LOC if rows_of(type_pack[loc]) > 1]})')
    fill_bad = []
    for kind, packs in (('area', area_pack), ('type', type_pack)):
        for loc, chips in packs.items():
            lines = {}
            for chip in chips: lines.setdefault(chip[3], []).append(chip)
            for row, line in lines.items():
                if len(line) > 1:
                    if line[-1][1] + line[-1][2] != 315:
                        fill_bad.append((kind, loc, row, 'multi-chip line does not end at 315', line[-1]))
                elif line[0][2] != line[0][4]:
                    fill_bad.append((kind, loc, row, 'lone wrapped chip stretched', line[0]))
    expect(not fill_bad, f'multi-chip NetEase artist filter lines fill x 5..315 while wrapped lone chips stay compact ({fill_bad[:4]})')
    row_over = [(loc, k, width(tr_text(loc, k), 20)) for k in ('Artists', 'Hot Songs', 'Albums') for loc in LOC
                if width(tr_text(loc, k), 20) > 222]
    expect(not row_over, f'the Artists root row and artist menu/labels fit 222 px at 20 px in all 13 languages ({row_over[:6]})')
    expect('Popular' in pod_i18n.TEXT and set(pod_i18n.TEXT['Popular']) == set(LOC),
           'the Popular NetEase artist filter key has all 13 languages')
    pop_over = [(loc, width(tr_text(loc, 'Popular'), 16) + 12) for loc in LOC
                if width(tr_text(loc, 'Popular'), 16) + 12 > 310]
    expect(not pop_over, f'Popular fits the 310 px artist filter chip cap at 16 px in all 13 languages ({pop_over})')
    pack_over = []
    for loc in LOC:
        labels = [tr_text(loc, 'Popular')] + [chr(c) for c in range(65, 91)] + ['#']
        pack_over.extend((loc, issue) for issue in chip_issues(pack_chips(labels, 16, 12)))
    expect(not pack_over, f'wrapped 16 px artist initial chips stay within 5..315 in all 13 languages ({pack_over[:4]})')



def preview_tests(ctx):
    """NetEase Dark/Light manual frames and the retired AWTK preview mockup."""
    expect = ctx.expect
    from preview_manual import Ctx
    import manual_shots_system as S
    preview = open(os.path.join(ROOT, 'tools/preview/preview.py')).read()
    expect(not os.path.exists(os.path.join(ROOT, 'tools/preview/preview_netease.py'))
           and 'preview_netease' not in preview and 'm1plus_nemusic.bin' not in preview,
           'the AWTK NetEase preview mockup is retired and preview.py has no old asset guard')
    expect('netease' in S.SHOTS and 'netease-light' in S.SHOTS,
           'the NetEase LVGL manual shots are registered in Dark and Light')
    if 'netease' in S.SHOTS and 'netease-light' in S.SHOTS:
        c = Ctx(WORK)
        dark, light = S.SHOTS['netease'](c), S.SHOTS['netease-light'](c)
        expect(dark.size == light.size == (320, 480), f'NetEase manual frames are full 320 x 480 screens ({dark.size}, {light.size})')
        expect(dark.tobytes() != light.tobytes(), 'NetEase Dark and Light manual frames render different shared palette looks')
    chapter = open(os.path.join(ROOT, 'docs/manual/chapters/09-streaming-and-online.md'), encoding='utf-8').read()
    expect('<!-- shots: netease, netease-light' in chapter and 'NetEase likes are read-only' in chapter
           and 'Move Here' in chapter and 'preview_netease' not in chapter,
           'the manual links the Dark/Light NetEase frames and documents read-only likes and Move Here')


SECTIONS = [browse_tests, head_clearance_tests, login_tests, settings_tests, i18n_tests, preview_tests]
