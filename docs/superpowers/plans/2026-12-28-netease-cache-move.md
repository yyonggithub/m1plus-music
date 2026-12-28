# 网易云缓存歌曲批量导出（移动到文件夹） Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 在 NetEase Cached Songs 三层多选歌曲，按 `歌手/专辑/歌名.ext` 写出带完整网易云标签、封面图与同名 `.lrc` 的本地文件，成功后从离线缓存剪切移除。

**Architecture:** UI 线程负责多选、单选目标文件夹、API 详情/歌词请求与封面缓存、缓存快照/保护/移除；独立后台导出 worker 线程只做目录创建、流式拷贝、容器标签重写和临时文件提交；`neexport` 自己的定时器驱动整个会话并在后台持续运行。

**Tech Stack:** C payload (MIPS32r2, freestanding, fixed-address) + Python test/build tools; Unicorn-based `test/pod/` harness with mocked libc; AWTK page assets built by `tools/pod_ui.py`; i18n by `tools/pod_i18n.py`.

**Spec:** `docs/superpowers/specs/2026-12-28-netease-cache-move-design.md`

## Global Constraints

- 只在完成全部输出并提交音频文件后才 `ne_cache_remove`；失败保留缓存和索引，绝不覆盖已有歌曲或同名 `.lrc`。
- 缓存路径/索引格式/8 GiB 配额/LRU/缓存模式/播放隔离规则不变；未完成导出歌曲受 LRU 保护；Clear All/退出登录先取消导出。
- 不修改 `VERSION`、`test/golden.sha256`、`docs/history.md`。
- 新文案进 `tools/pod_i18n.py` 并补齐 13 种语言；复用已有 key 优先。
- 所有命令在仓库根运行；直接跑 Python 用 `uv run python -I`；C 改动后 `make format`；测试只跑聚焦 `TEST=` 节，完成后由主会话跑一次 `make dev`；执行 `make dev/check` 前先等 `pgrep -f '[t]ools/check.py --dev'` 无输出。
- `docs/modules/netease.md` 保持 ≤ 40,000 字节；新增行为主要写 `docs/modules/neexport.md` 并挂到 `docs/architecture.md`。

## Review Focus

- 崩溃/中断发生在 `.lrc`/封面 rename 后、音频 rename 前：重试必须因 `File exists` 安全失败、缓存仍在、不覆盖也不丢歌。测试在 Task 8。
- 路径组件为空、`.`/`..`、前导点（`.m1plus`）、非法字符、超长 UTF-8、批内同名：必须落到 `Unknown`/`_` 且不越界、不写隐藏目录。测试在 Task 7。
- 导出期间源文件被用户 Remove/清理或已缺失：该曲失败 `Try Again`、其它曲继续、缓存索引与剩余文件一致。测试在 Task 8。
- 熄屏/切到 Now Playing/其它页面时导出继续并完成 toast；进度页 Back 只切后台不取消导出；
  Cancel 只停在块边界并清理当前临时文件，已完成曲保持移除；根页面 `导出中...` 文件夹入口随会话
  显示/消失。测试在 Task 8 与 Task 10。
- 损坏/未知格式、M4A `moov` 在 `mdat` 前导致 `stco` 偏移变化、FLAC 前有旧 ID3v2：不得写出坏文件，标签可被独立解析，音频字节保留。测试在 Task 1–3。

---

### Task 1: `netag` 接口与 MP3 (ID3v2.4) 写入

**Files:**
- Create: `patch/netag.h`, `patch/netag.c`
- Create: `test/pod/neexport.py`
- Modify: `tools/pod.py` (`SOURCES` 加 `netag.c`；`NE_KEEP` 加 `nt_write`, `nt_type_of`)

**Interfaces:**
- Produces:
```c
/* patch/netag.h */
#define NT_OK 0
#define NT_EFORMAT (-1)
#define NT_EIO (-2)
#define NT_ENOSPC (-3)
typedef struct {
    const char *src;          /* 源缓存音频 */
    const char *dst;          /* 目标临时文件，由本函数创建并 fsync */
    int type;                 /* nt_type_of() 结果 */
    const char *title, *artist, *album_artist, *album, *lyrics; /* UTF-8, NULL 省略 */
    unsigned track, disc, year; /* 0 省略 */
    const char *cover_path;   /* JPEG 路径或 NULL */
} nt_job_t;
int nt_type_of(const char *type); /* "mp3"->1, "flac"->2, "m4a"->3, 其它 0 */
int nt_write(const nt_job_t *j);  /* NT_OK 或负错误码；失败删除 dst */
```
- `nt_job_t` 在 32 位 MIPS 上布局固定（供 Python 测试打包）：`src@0,dst@4,type@8,title@12,artist@16,album_artist@20,album@24,lyrics@28,track@32,disc@36,year@40,cover_path@44`，共 48 字节。
- 测试可在 `test/pod/neexport.py` 用 `from harness import *`，用 `m.alloc`/`m.cstr`/`m.fs` 与 `PSYMS['nt_write']`；`SECTIONS = [tag_tests, ...]` 随任务递增。

- [ ] **Step 1: Write the failing MP3 test (`tag_tests`)**

在 `test/pod/neexport.py` 增加 `_nt_job(m, ...)` 打包 `nt_job_t` 和 `tag_tests(ctx)`：源文件 `b'ID3\x03\x00\x00\x00\x00\x00\x00OLD' + b'\xff\xfb' + b'A'*64`、Title=`歌 Song`、Artist=`Artist`、Album=`Album`、Track=3、Disc=1、Year=2020、封面 JPEG（`jpeg_header(16)+b'X'*8`）、歌词 `[00:01.00]你好`；调用 `nt_write` 后断言：
```python
expect(r == 0 and dst not in m.fail, 'nt_write returns NT_OK for an mp3 job')
data = bytes(m.fs[dst])
expect(data.startswith(b'ID3\x04\x00\x00') and b'\x00' in data[6:10], 'mp3 output starts with an ID3v2.4 header')
expect(b'TIT2' in data and '歌 Song'.encode() in data and b'TPE1' in data and b'TPE2' in data and b'TALB' in data, 'ID3 text frames are written in UTF-8')
expect(b'TRCK' in data and b'3/0' in data and b'TPOS' in data and b'1/0' in data and b'TDRC' in data and b'2020' in data, 'track/disc/year frames are written')
expect(b'USLT' in data and b'APIC' in data and b'image/jpeg' in data and cover in data, 'USLT lyrics and APIC JPEG cover are written')
expect(data.endswith(b'\xff\xfb' + b'A'*64) and b'OLD' not in data, 'the old ID3v2 tag is skipped and audio bytes are copied unchanged')
```
再加一条未知类型返回 `NT_EFORMAT` 且不创建 `dst`。

- [ ] **Step 2: Run test to verify it fails**

Run: `make test TEST=neexport/tag_tests`
Expected: 构建/测试失败，`nt_write` 不存在。

- [ ] **Step 3: Implement `patch/netag.h` + MP3 path in `patch/netag.c`**

`nt_type_of` 小写比较三类型。`nt_write` 按 type 分发；MP3 打开 src/dst，跳过开头 `ID3` header（syncsafe 长度 + 10 字节，边界校验），构造 ID3v2.4 tag：编码字节 `3` 的 UTF-8 文本帧（`TIT2/TPE1/TPE2/TALB/TRCK/TPOS/TDRC`，缺失字段不写）、`USLT`（`3 lang(3) desc\0 text`，歌词文件去 BOM）、`APIC`（`0` + `image/jpeg\0` + `3` + `\0` + 图片字节），syncsafe size 写头；先写 tag 再按 64 KiB 块拷贝源音频，`fsync` 并关闭；任何错误 `unlink(dst)` 返回 `NT_EIO`/`NT_ENOSPC`（`errno == ENOSPC`）。

- [ ] **Step 4: Run test to verify it passes**

Run: `make test TEST=neexport/tag_tests`
Expected: PASS。

- [ ] **Step 5: Commit**

```bash
git add patch/netag.h patch/netag.c test/pod/neexport.py tools/pod.py docs/superpowers/specs/2026-12-28-netease-cache-move-design.md docs/superpowers/plans/2026-12-28-netease-cache-move.md
git commit -m "feat(neexport): add netag MP3 ID3v2.4 writer"
```

---

### Task 2: `netag` FLAC 写入

**Files:**
- Modify: `patch/netag.c`
- Modify: `test/pod/neexport.py`

**Interfaces:**
- Consumes: Task 1 的 `nt_job_t`, `nt_write`。
- Produces: `type == NT_TYPE_FLAC` 分支（`nt_type_of("flac") == 2`）。

- [ ] **Step 1: Write the failing FLAC test**

在 `tag_tests` 增加：源文件 `b'ID3\x03\x00\x00\x00\x00\x00\x00JUNK'` + 最小 FLAC：`fLaC` + `STREAMINFO(34 bytes, type 0, last=0)` + `VORBIS_COMMENT(type 4, last=1, 含 TITLE=Old)` + 假音频帧 bytes `b'\xff\xf8' + b'F'*64`。调用 `nt_write` 后断言：
```python
expect(not data.startswith(b'ID3') and data.startswith(b'fLaC'), 'leading ID3v2 before FLAC is dropped')
blocks = _flac_blocks(data)  # helper 返回 [(type, payload, last)]
expect([b[0] for b in blocks][:2] == [0, 4] and blocks[-1][2] == 1 and blocks[1][2] == 1, 'metadata layout ends with the last flag')
vc = blocks[1][1]
expect(b'TITLE=\xe6\xad\x8c Song' in vc and b'ARTIST=Artist' in vc and b'ALBUM=Album' in vc and b'TRACKNUMBER=3' in vc and b'DATE=2020' in vc and b'LYRICS=[00:01.00]' in vc, 'Vorbis comments carry UTF-8 tags and lyrics')
expect(any(b[0] == 6 for b in blocks) and b'\x03' in blocks[-1][1] and b'image/jpeg' in blocks[-1][1] and cover in blocks[-1][1], 'a front-cover PICTURE block is written')
expect(data.endswith(b'\xff\xf8' + b'F'*64) and b'Old' not in data, 'old VORBIS_COMMENT is replaced and audio frames are unchanged')
```

- [ ] **Step 2: Run test to verify it fails**

Run: `make test TEST=neexport/tag_tests`
Expected: FAIL（FLAC 返回 `NT_EFORMAT` 或输出不对）。

- [ ] **Step 3: Implement FLAC path**

在 `netag.c` 增加解析/重写：跳过可能的前导 ID3v2（Task 1 helper 复用）；校验 `fLaC`、遍历 metadata block header（type + 24 位长度 + last 位），保留除 type 4/旧 type 6 封面以外的块，生成一个新 `VORBIS_COMMENT`（little-endian vendor len/string 与 count，字段按 `TITLE/ARTIST/ALBUM/ALBUMARTIST/TRACKNUMBER/DISCNUMBER/DATE/LYRICS`）和一个 `PICTURE`（type 3，MIME `image/jpeg`，描述空，宽/高从 JPEG SOF 读或 0，深度 24，颜色 0，图片 bytes）；重算 last 位后写回，随后流式复制音频帧；错误清理 `dst`。

- [ ] **Step 4: Run test to verify it passes**

Run: `make test TEST=neexport/tag_tests`
Expected: PASS。

- [ ] **Step 5: Commit**

```bash
git add patch/netag.c test/pod/neexport.py
git commit -m "feat(neexport): write FLAC Vorbis comments and cover"
```

---

### Task 3: `netag` M4A/MP4 写入

**Files:**
- Modify: `patch/netag.c`
- Modify: `test/pod/neexport.py`

**Interfaces:**
- Consumes: Task 1 的 `nt_write`。
- Produces: `type == NT_TYPE_M4A` 分支（`nt_type_of("m4a") == 3`）。

- [ ] **Step 1: Write the failing M4A test**

`tag_tests` 增加最小 M4A fixture（helper `_mp4_fixture(moov_first=True)`）：`ftyp`、`mdat`（含音频 bytes）、含 `mvhd`/一个 `trak/mdia/minf/stbl/stco`（1 个 chunk offset 指向 mdat 数据起点）和可选空 `udta` 的 `moov`；另建一个 `moov` 在 `mdat` 后的 fixture。对两者调用 `nt_write` 后断言：
```python
expect(data[:4] in (struct.pack('>I', 24),) or b'ftyp' in data[:40], 'M4A output keeps ftyp')
atoms = _mp4_atoms(data)
ilst = _mp4_ilst(data)
expect(b'\xa9nam' in ilst and '歌 Song'.encode() in ilst and b'\xa9ART' in ilst and b'aART' in ilst and b'\xa9alb' in ilst, 'iTunes ilst text atoms are written')
expect(b'trkn' in ilst and b'\x00\x03\x00\x00' in ilst and b'disk' in ilst and b'\xa9day' in ilst, 'trkn/disk/year atoms are written')
expect(b'covr' in ilst and cover in ilst and b'\xa9lyr' in ilst and '你好'.encode() in ilst, 'covr JPEG and lyrics atoms are written')
expect(_mp4_mdat(data) == audio and _mp4_stco_offsets(data)[0] == data.index(b'mdat') + 4, 'mdat bytes preserved and stco offset still points at the audio')
```
另断言未知类型/非 MP4 数据返回 `NT_EFORMAT` 且无残留 `dst`。

- [ ] **Step 2: Run test to verify it fails**

Run: `make test TEST=neexport/tag_tests`
Expected: FAIL。

- [ ] **Step 3: Implement M4A path**

解析顶层 box（支持 32/64 位 size 与 size==0 到文件尾），保留 `ftyp`/`free`/`mdat` 等；重建 `moov`：深拷贝原有 box 树，在 `moov` 下建/替换 `udta/meta`（`hdlr` = `mdir`/`appl`）`/ilst`，写 `©nam/©ART/aART/©alb/©lyr`（data type 1 UTF-8）、`trkn`（type 0，`\0\0 + track(2) + total(2)`）、`disk`、`©day`（type 1）、`covr`（type 13 JPEG）；输出顺序保持/改为 `ftyp` + `mdat` + 新 `moov`，若 `moov` 相对原位置移动导致 `mdat` 起点变化，遍历所有 `stco`/`co64` 按差值修正 offset；流式复制数据，出错删 `dst`。

- [ ] **Step 4: Run test to verify it passes**

Run: `make test TEST=neexport/tag_tests`
Expected: PASS。

- [ ] **Step 5: Commit**

```bash
git add patch/netag.c test/pod/neexport.py
git commit -m "feat(neexport): write M4A iTunes metadata and cover atoms"
```

---

### Task 4: 导出期缓存保护

**Files:**
- Modify: `patch/neaudio.h`, `patch/neaudio.c`
- Modify: `test/pod/neexport.py`, `tools/pod.py` (`NE_KEEP` 加新函数)

**Interfaces:**
- Produces:
```c
void ne_cache_export_protect(const char *const *ids, int n); /* 替换导出保护集（NULL/0 表示清空） */
void ne_cache_export_clear(void);
```
- 内部 `cache_make_room` 的保护判定 = 当前播放/队列保护集 **或** 导出保护集；`ne_cache_protect_set` 只替换播放保护集，不影响导出保护。

- [ ] **Step 1: Write the failing protection test**

在 `test/pod/neexport.py` 增加 `protect_tests(ctx)`：用 `_ne_cache_m()`/`_cache_index`/`_cache_file`（可 `sibling('netease')` 取 helper 或复制等价小函数）造 3 首缓存（大小各 3000），`ne_cache_protect_set` 只保护 `101`，再 `ne_cache_export_protect(['102'], 1)`；模拟下载要求 3000 空间（`ne_cache_download_cap(3000,&cap)`）后断言只淘汰了未保护的 `103`；然后播放保护集变成 `103`（`ne_cache_protect_set('103',NULL,0)`），导出仍保护 `102`；`ne_cache_export_clear()` 后再请求空间淘汰 `102`。

- [ ] **Step 2: Run test to verify it fails**

Run: `make test TEST=neexport/protect_tests`
Expected: 编译失败/未定义或 102 被错误淘汰。

- [ ] **Step 3: Implement protection set**

`patch/neaudio.c` 静态增加导出保护数组（按 `NE_AUDIO_MAX_ENTRIES` 或 id 字符串集合，堆上按需分配；`ne_cache_export_protect` 深拷贝 ids，`clear` 释放并清空）；`cache_make_room`/淘汰候选判断同时检查两个集合；UI/导出会话调用均在 UI 线程。

- [ ] **Step 4: Run test to verify it passes**

Run: `make test TEST=neexport/protect_tests`
Expected: PASS。

- [ ] **Step 5: Commit**

```bash
git add patch/neaudio.h patch/neaudio.c test/pod/neexport.py tools/pod.py
git commit -m "feat(neaudio): protect exporting songs from LRU eviction"
```

---

### Task 5: API 歌曲/专辑详情与独立歌词请求

**Files:**
- Modify: `patch/neparse.h`, `patch/neparse.c`, `patch/neapi.h`, `patch/neapi.c`
- Modify: `test/pod/netease.py`（`RES_SIZE` 284 → 284 + `sizeof(ne_meta_t)`，保持已有字段偏移不变）
- Modify: `test/pod/neexport.py`, `tools/pod.py` (`NE_KEEP` 加新 API/parser 函数)

**Interfaces:**
- Produces:
```c
/* neparse.h */
#define NE_ARTISTS_MAX 256
typedef struct {
    char title[NE_TITLE], artist[NE_ARTISTS_MAX], album[NE_SUB], album_artist[NE_SUB], album_id[NE_ID], cover_url[NE_ART];
    unsigned track, disc, year;
} ne_meta_t;
int ne_parse_song_meta(const char *j, unsigned n, const char *song_id, ne_meta_t *out);
int ne_parse_album_meta(const char *j, unsigned n, const char *song_id, ne_meta_t *out); /* 补 track/disc/year/album_artist */
/* neapi.h */
enum { NE_KIND_DETAIL = ..., NE_KIND_ALBUM_META = ..., NE_KIND_XLYRIC = ... }; /* 追加在 NE_KIND_PLAYLIST_EDIT 后 */
int ne_api_song_detail(const char *id, unsigned gen);
int ne_api_album_detail(const char *album_id, const char *song_id, unsigned gen);
int ne_api_export_lyric(const char *id, unsigned gen); /* 复用歌词解析/缓存写入，结果 kind NE_KIND_XLYRIC */
```
- `ne_result_t` 在末尾追加 `ne_meta_t meta;`；已有字段偏移不变；`ne_result_free` 不变（无堆字段）。测试 `RES_SIZE` 同步改为新结构大小（`284 + sizeof(ne_meta_t)`，在报告里记录实际值）。

- [ ] **Step 1: Write the failing API tests**

在 `test/pod/neexport.py` 增加 `api_export_tests(ctx)`：用 `sibling('netease').api_m`/`ApiSite` 脚本化请求：
- `/api/v3/song/detail` 返回 `{'code':200,'songs':[{'id':77,'name':'歌','ar':[{'name':'A'},{'name':'B'}],'al':{'id':55,'name':'Album','picUrl':'https://p1.music.126.net/c'},'dt':1000,'no':4,'publishTime':1577836800000}]}`；调用 `ne_api_song_detail('77',9)`、运行 worker (`m.call(m.thread[0], a0=m.thread[1])`)、`ne_api_take_match` 断言 kind/code 和 `meta.title=='歌'`、`artist=='A/B'`（按现有多歌手连接格式，若实现依赖现有 `sub` 格式则取一致格式并在测试固定）、`album=='Album'`、`album_id=='55'`、`cover_url`、`track==4`、`year==2020`（毫秒转 UTC 年或直接 2020，固定实现）。
- `/api/v1/album/55` 返回 `{'code':200,'album':{'id':55,'artist':{'name':'Album Artist'},'publishTime':1577836800000},'songs':[{'id':77,'no':4}]}`；断言 `NE_KIND_ALBUM_META` 填 `album_artist/track/disc/year`。
- `ne_api_export_lyric('77',10)` 用 `/api/song/lyric` 返回 `{'code':200,'lrc':{'lyric':'[00:01.00]Hi'}}`；断言结果 kind 为 `NE_KIND_XLYRIC`、`code==NE_OK`、`ne_lyric_cache_exists('77')` 为真；再测无歌词返回 `NE_NOLYRICS`；并断言同时进行的 `NE_KIND_LYRIC` 队列不会被该结果吞掉/反向亦然。
- 请求失败/业务码 500 返回错误码，不写坏 meta。

- [ ] **Step 2: Run test to verify it fails**

Run: `make test TEST=neexport/api_export_tests`
Expected: 编译/符号失败。

- [ ] **Step 3: Implement parsers and jobs**

`neparse.c` 复用已有 JSON helper，从 `songs[0]`/匹配 id 解析字段；多歌手按现有 `ne_parse_rows` 的连接分隔符；毫秒 `publishTime` 转 UTC 年。`neapi.c` 加三种 job：song detail 用 `ne_build_c_form` 传单个 id 请求 `/api/v3/song/detail`；album detail 请求 `/api/v1/album/<id>`；export lyric 走与 `ne_run_lyric` 相同请求/解析/落缓存但 kind 为 `NE_KIND_XLYRIC`（拆公共 helper，不改变播放歌词 `NE_KIND_LYRIC` 行为）。

- [ ] **Step 4: Run test to verify it passes**

Run: `make test TEST=neexport/api_export_tests`
Expected: PASS；另跑 `make test TEST=netease/lyric_tests,netease/api_tests` 无回归。

- [ ] **Step 5: Commit**

```bash
git add patch/neparse.h patch/neparse.c patch/neapi.h patch/neapi.c test/pod/neexport.py tools/pod.py
git commit -m "feat(neexport): fetch song/album detail and explicit lyrics"
```

---

### Task 6: 文件夹选择器单选目标模式

**Files:**
- Modify: `patch/lupick.c`, `patch/lupick.h`（新建，声明 `int lupick_open_move(void);`）
- Create: `patch/neexport.h`, `patch/neexport.c`（本任务先放 `ne_export_begin`/`ne_export_disarm` 空桩以满足链接，Task 7/8 充实）
- Modify: `test/pod/neexport.py`（或 `test/pod/libupdate.py` 复用 `PM`/picker helper）
- Modify: `tools/pod.py`（`SOURCES` 加 `neexport.c`；`NE_KEEP` 加 `lupick_open_move`, `ne_export_begin`, `ne_export_disarm`）

**Interfaces:**
- Consumes: 现有 `lp_*` 列表/绘制/返回逻辑。
- Produces: `int lupick_open_move(void);` — 用同一 `m1plus_lupick` window 以移动模式打开：无 Select All/勾选圈/选中状态；点击任意文件夹行都进入该目录（含不含子文件夹的空目录/叶子目录）；标题根 `Choose Folders`/当前目录名；底部 pill 文本改 `Move Here`、有卡时始终可点；点击 pill 调 `ne_export_begin(lp.path)` 后 `navigator_back()` 且标记 `lp.chosen=1`；根目录 Back/硬件 Back 直接 `navigator_back()`；window destroy 时若 `!lp.chosen` 调 `ne_export_disarm()`。

- [ ] **Step 1: Write the failing picker-move test**

在 `test/pod/neexport.py` 增加 `move_picker_tests(ctx)`：复用 `sibling('libupdate').picker` 的机器构造（或仿照其 `PM`/`lp_paint`/`lp_tap`/`lp_back` 写本地 fixture），trap `ne_export_begin`/`ne_export_disarm` 记录参数（`m.traps`/`m.handlers` 机制，测试机器须继承 `PageMachine` 或实现 trap hook）：
```python
# 打开移动模式后：根目录标题/列表正常，btn_selall 隐藏，pill 文案 Move Here 且 enable
# 点击任意行进入对应目录（含空目录/叶子目录），空目录显示 No folders 且 Move Here 可用
# 点 pill：ne_export_begin 收到当前完整路径，navigator_back 被调，不调 ne_export_disarm
# 根目录按 Back：直接回退，不调 ne_export_begin，destroy 时调 ne_export_disarm
# 原有 lupick_open 多选扫描行为不变（现有 libupdate/picker_tests 通过）
```

- [ ] **Step 2: Run test to verify it fails**

Run: `make test TEST=neexport/move_picker_tests`
Expected: FAIL（`lupick_open_move` 不存在）。

- [ ] **Step 3: Implement move mode**

给 `lp` 静态状态加 `move, chosen`；`lupick_open` 抽公共打开 helper `lp_open(int move)`；绘制分支不画圈/不画 mark、行文字用 title 样式；tap 分支只进入；pill 处理按模式分流（scan vs begin）；`lp_title_update`/`lp_pill` 文案按模式切换（`TR("Move Here")`，用 i18n 现有接口）；destroy 按 `!chosen && move` 调 `ne_export_disarm`。新函数加入 `NE_KEEP` 供测试直接调用。

- [ ] **Step 4: Run test to verify it passes**

Run: `make test TEST=neexport/move_picker_tests,libupdate/picker_tests`
Expected: PASS。

- [ ] **Step 5: Commit**

```bash
git add patch/lupick.c patch/lupick.h patch/neexport.h patch/neexport.c test/pod/neexport.py tools/pod.py
git commit -m "feat(lupick): single-folder move destination mode"
```

---

### Task 7: 导出路径清洗与目录构造

**Files:**
- Modify: `patch/neexport.h`, `patch/neexport.c`
- Modify: `tools/pod.py` (`NE_KEEP` 加 `ne_export_component`, `ne_export_paths`)
- Modify: `test/pod/neexport.py`

**Interfaces:**
- Produces:
```c
#define NE_EXPORT_PATH 512
#define NE_EXPORT_NAME 192
/* 清洗一个路径组件：非法/控制字符与前导点换 '_'，去首尾空白和尾点，空或 "."/".." 用 "Unknown"，UTF-8 边界截断到 cap-1 */
void ne_export_component(const char *in, char *out, unsigned cap);
/* 组合目标根目录与歌手/专辑/歌名/扩展名：音频、同名 .lrc、cover.jpg 路径；cb 返回根路径 */
int ne_export_paths(const char *root, const char *artist, const char *album, const char *title, const char *type,
                    char *audio, char *lrc, char *cover, unsigned cap);
```
- 音频 = `<root>/<artist>/<album>/<title>.<type>`，`lrc` = 同目录 `<title>.lrc`，`cover` = `<root>/<artist>/<album>/cover.jpg`；总长或 `root` 不是以 `/mnt/mmc` 开头/含 `..` 时返回 0。

- [ ] **Step 1: Write the failing path tests**

在 `test/pod/neexport.py` 增加 `path_tests(ctx)`：直接调 `ne_export_component`/`ne_export_paths`，断言：
```python
comp('A/B:C*D?E"F<G>H|I', 'A_B_C_D_E_F_G_H_I')
comp('  ..song.  ', '_song')
comp('.m1plus', '_m1plus')
comp('', 'Unknown') and comp('..', 'Unknown') and comp('Unknown', 'Unknown')
# 非法 UTF-8 或 300 字节歌名不截断多字节字符、长度 < cap 且结果可解码
# paths('/mnt/mmc/Music', '歌手', '专辑', '歌名', 'flac') 得到 /mnt/mmc/Music/歌手/专辑/歌名.flac/.lrc/cover.jpg
# paths('/mnt/mmc', '.m1plus', '', 'X', 'mp3') -> /mnt/mmc/_m1plus/Unknown/X.mp3
# paths('/tmp/x', ...) == 0, root 含 '..' == 0, 超长返回 0, 未知 type 返回 0
```

- [ ] **Step 2: Run test to verify it fails**

Run: `make test TEST=neexport/path_tests`
Expected: FAIL（新源文件未编）。

- [ ] **Step 3: Implement helpers**

`neexport.c` 先只实现上述两个函数 + 头文件（含后文 API 声明，可先留声明不实现，后续任务填）。UTF-8 截断从后扫描 continuation bytes 保证不切半字符；非法/截断序列替换 `_`。保留 `Unknown` 作为组件名。

- [ ] **Step 4: Run test to verify it passes**

Run: `make test TEST=neexport/path_tests`
Expected: PASS。

- [ ] **Step 5: Commit**

```bash
git add patch/neexport.h patch/neexport.c test/pod/neexport.py tools/pod.py
git commit -m "feat(neexport): sanitized destination path builder"
```

---

### Task 8: 导出会话与后台 worker 流水线

**Files:**
- Modify: `patch/neexport.h`, `patch/neexport.c`
- Modify: `tools/pod.py` (`NE_KEEP` 加 `ne_export_arm`, `ne_export_begin`, `ne_export_disarm`, `ne_export_active`, `ne_export_count`, `ne_export_row`, `ne_export_fail_count`, `ne_export_warn_count`, `ne_export_cancel`, `ne_export_close`, `ne_export_err_key`)
- Modify: `test/pod/neexport.py`

**Interfaces:**
- Consumes: Task 1–5, 7；`ne_cache_lookup/ne_cache_rows/ne_cache_remove`, `ne_cached_cover_get`, `ne_lyric_cache_exists/ne_lyric_cache_path`, `ne_api_song_detail/ne_api_album_detail/ne_api_export_lyric`, `nt_write`。
- Produces:
```c
enum { NE_XE_OK=0, NE_XE_EXISTS=1, NE_XE_FORMAT=2, NE_XE_CARD=3, NE_XE_IO=4, NE_XE_TRY=5, NE_XE_CANCEL=6 };
typedef struct { char id[NE_ID], title[NE_TITLE]; int state; unsigned pct; int err; } ne_export_row_t; /* state 0 wait,1 moving,2 done,3 failed */
int ne_export_arm(const char *const *ids, int n);     /* UI 线程快照缓存条目并保护，返回首曲数 */
int ne_export_begin(const char *target);              /* 启动会话与自己的 timer */
void ne_export_disarm(void);                          /* 取消已 arm 未 begin */
int ne_export_active(void);                           /* 会话运行中 */
int ne_export_count(void);
int ne_export_row(int i, ne_export_row_t *out);       /* 1 有效 */
unsigned ne_export_fail_count(void), ne_export_warn_count(void);
void ne_export_cancel(void);                          /* 请求取消当前/未开始 */
void ne_export_close(void);                           /* 释放完成后的结果 */
const char *ne_export_err_key(int err);               /* "File exists"/"Unsupported format"/"Card is full"/"Try Again" 等 key，供 i18n */
```
- 会话使用 `timer_add` 自有定时器（类似 `nedl.c` 的 `dl_update_timer`），不从页面定时器调用；`home_off()`/kill switch、登录态代数 `ne_auth_gen()` 变化（退出登录/重置）都触发取消；完成/取消停止并释放 timer。
- Clear All 与退出登录的调用点先 `ne_export_cancel()` 再清缓存/登出（`nepage.c` 的 Clear All 分支与登出入口；确认取消清理临时文件后才允许清空）。
- 每曲步骤：详情请求（失败退回缓存字段，仍可继续封面/歌词）→ 封面等待/获取（失败警告）→ 歌词（缓存命中直接复制，否则 `ne_api_export_lyric`；失败/无歌词警告）→ worker 写文件；成功后 UI 调 `ne_cache_remove(id)`（沿用现有 Remove 对正在播放/队列记录的 `ne_play_cache_dropped` 语义，不回填本地文件）。worker 经互斥量交回结果；取消置原子标志，worker 在 64 KiB 块边界停下并清理临时文件。
- worker：`mkdir -p` 歌手/专辑目录；已有最终音频或同名 `.lrc` → `NE_XE_EXISTS`（不动任何文件）；写 `cover.jpg.m1tmp`（仅当 cover 不存在且可用）、`<name>.ext.m1tmp`（`nt_write` 完成并 fsync）、`<name>.lrc.m1tmp`（复制缓存 .lrc 字节并 fsync）；先 rename `.lrc` 与 `cover.jpg`，最后 rename 音频；任何提交前失败删除临时文件与本曲新建的附加文件；源缺失 → `NE_XE_TRY`。

- [ ] **Step 1: Write the failing worker/session tests**

在 `test/pod/neexport.py` 增加 `flow_tests(ctx)`：用 `page_m` 风格机器 + 脚本化 `ApiSite`（`/api/v3/song/detail`、`/api/v1/album/<id>`、`/api/song/lyric`）+ 缓存 fixture（`_cache_index`/`_cache_file` 写入真实最小 MP3/FLAC/M4A 字节）+ 封面缓存（`_add_cache_cover` 或直接写 `NE_CACHE_ART_DIR/<hash>.jpg`）；
- 触发 `ne_export_arm(['1','2'],2)`、`ne_export_begin('/mnt/mmc/Music')`，交替运行 API worker（`m.call(m.thread[0],...)`）和导出 timer（找到新增 timer 调用；测试 helper `exp_tick(m)` 反复推进直到无请求/完成）与文件 worker（`m.call(m.thread[0], m.thread[1])`）。断言：
  - 最终文件在 `/mnt/mmc/Music/<歌手>/<专辑>/<歌名>.<ext>`、`<歌名>.lrc`、`cover.jpg`；用 `_nt_parse`/原始字节断言标签、歌词和封面；源音频字节保留；无 `.m1tmp` 残留；`m.fs` 里缓存文件和 index 条目已移除；`ne_cache_total()` 降为 0；`ne_export_row` 状态 Done。
  - 无缓存歌词时发出一次 `/api/song/lyric`；详情成功用详情标题/歌手（缓存标题不同的歌最终文件名用详情名）；详情 500 时退回缓存字段仍移动完成；封面缺失/歌词无结果时仍完成、`.lrc`/cover 省略、warn 计数 1。
  - 目标已有同名音频或 `.lrc`：该曲 Failed `File exists`，缓存和 index 原样保留，目标旧文件未改；另一曲继续完成。
  - 源缓存文件在 arm 后被手动 `ne_cache_remove`：轮到它 Failed `Try Again`，不删其它缓存。
  - 取消：第一首完成后对第二首请求 cancel（可在 worker 块之间注入），第二首缓存保留且无临时文件，第一首已移除，结果为取消后的稳定状态。
  - 导出 timer 不依赖 NetEase 页面：页面 tick 不推进导出，导出 timer 推进并最终完成；kill switch（`home_off` mock）与登录态代数变化都触发取消并保留未完成缓存；Clear All 路径先取消导出再清空。
  - MP3/FLAC/M4A 各至少一例走完整写入；正在播放/队列中的缓存歌允许移动且移除后队列行为与现有 Remove 一致（沿用 `ne_play_cache_dropped` 断言）；未知类型失败 `Unsupported format` 保留缓存；写失败（`m.fail.add(('rename', path))` 模拟提交前中断）清理临时文件且缓存保留，重试因 `File exists` 安全失败（覆盖 Review Focus 崩溃场景）。

- [ ] **Step 2: Run test to verify it fails**

Run: `make test TEST=neexport/flow_tests`
Expected: FAIL。

- [ ] **Step 3: Implement session + worker**

按 Interfaces 实现；worker 只调用文件接口与 `nt_write`，不访问缓存索引/API；UI 定时器检查 `home_off()`、取消、API 结果（`ne_api_take_match` 按 gen 精确匹配）、封面状态、worker done 标志；所有字符串在快照时拷贝，避免引用缓存索引内存；错误码映射 `errno == ENOSPC` 到 `NE_XE_CARD`；完成/取消清理保护集 `ne_cache_export_clear()`。

- [ ] **Step 4: Run test to verify it passes**

Run: `make test TEST=neexport/flow_tests`
Expected: PASS；另跑 `make test TEST=netease/cache_tests` 无回归。

- [ ] **Step 5: Commit**

```bash
git add patch/neexport.h patch/neexport.c test/pod/neexport.py tools/pod.py
git commit -m "feat(neexport): background export session and file worker"
```

---

### Task 9: Cached Songs 三层多选与「Move to Folder」入口

**Files:**
- Modify: `patch/nepage.c`, `patch/nepage.h`（如需）
- Modify: `patch/offsets.inc`（`RM_POPUP_ROWS` 5 → 6，`vs_glass6` 已存在）、`patch/rowmenu.c`（如需弹窗布局适配 6 行）
- Modify: `tools/pod_ui.py`（nemusic 页 `popup_menu` 增加第 6 行 `rp_item5/rp_label5/rp_icon5`；新增隐藏文本胶囊 `ne_move` 于底部操作栏，复用 Scan/Folders pill 样式，选中 Cached Songs 行时显示）、`tools/pod_i18n.py`
- Modify: `test/pod/netease.py`（现有 Cached Songs 弹窗断言从固定 5 项改为 `range(6)`/`O['RM_POPUP_ROWS']`，检查新增 Select 行）
- Modify: `test/pod/neexport.py`

**Interfaces:**
- Consumes: Task 6/8 的 `lupick_open_move`, `ne_export_arm/v1`；现有 `m1_sel_t`, `ne_bar` slots, `rp_*` popup。
- Produces: Cached Songs (`NP_CACHED`, `NP_CACHED_ALBUMS`, `NP_CACHED_TRACKS`) 进入 `m1_sel`：popup 增加 `Select` 行（6 行布局：Select | Settings | Clear All | Recent | Most Played | A-Z 视层级非空/排序项而定，保留现有分组逻辑，新增行放首组）；三层行可标记；歌手/专辑行展开为当前排序下全部歌曲 id（去重保序）；底部 `ne_bar` 只显示新胶囊按钮 `ne_move`（文案 `Move to Folder`，无 mark 时按现有 disable 规则变暗）；点击时：收集 ids（上限 2048）→ `ne_export_arm(ids,n)` → `lupick_open_move()`，**保持选择模式不变**（取消文件夹选择器后回到原标记状态；选好目录 `ne_export_begin` 后页面同步检测 `ne_export_active()` 再退出选择并推入进度页）。
- 不改变云列表选择模式（Downloads 仍不支持）；选择期间隐藏排序/`...`/Now Playing/Play/Shuffle 遵循现有 select 规则。

- [ ] **Step 1: Write the failing cached-select test**

在 `test/pod/neexport.py` 增加 `cached_select_tests(ctx)`：复用 `sibling('netease').page_m` 造缓存条目（多歌手/专辑/歌）打开 Cached Songs：
- `...` 弹窗三层层级都有 `Select`；点击进入后 `btn_selall` 可见、标题 `Select Items`，标记一行后标题 `%d Selected` 且 `ne_move` 从 disabled 变 enabled；`Select All` 切换 `Deselect All`；Back/× 退出恢复原布局。
- 根页标记一个歌手（含 2 首）后 trap `ne_export_arm` 收到展开后的 2 个歌曲 id 顺序；在专辑页标记单曲只收该 id；重复歌手/专辑选择去重。
- 点击 `Move to Folder` 后 trap `ne_export_arm` 收到当前展开 id 且 trap `lupick_open_move` 被调一次、选择模式保持；picker 取消（`ne_export_disarm`）后原标记仍在，picker 选好启动（`ne_export_active` 为真）后页面退出选择并进进度页。

- [ ] **Step 2: Run test to verify it fails**

Run: `make test TEST=neexport/cached_select_tests`
Expected: FAIL。

- [ ] **Step 3: Implement selection integration**

扩展 `np_sel_kind`/`np_sel_can`/`np_select_available` 允许三个 cache kind；`np_sel_sync_actions` 为 cache kind 只启用 `ne_move` 并按 `np_cache_make_groups` 展开；`np_sel_song_ids` 增加 cache 分支；新增 popup Select 行动作；在 `tools/pod_ui.py` 的 nemusic page 增加隐藏单槽按钮 `ne_move`（复用 `sg_bar_one`/对应 label 样式，必要时新 asset 与 page 注册由现有 `build_nemusic_page` 生成）及对应 `tools/pod_i18n.py` 文案 `Move to Folder`。

- [ ] **Step 4: Run test to verify it passes**

Run: `make test TEST=neexport/cached_select_tests,netease/cached_group_tests,netease/selection_tests`
Expected: PASS。

- [ ] **Step 5: Commit**

```bash
git add patch/nepage.c patch/nepage.h patch/offsets.inc patch/rowmenu.c test/pod/neexport.py test/pod/netease.py tools/pod_ui.py tools/pod_i18n.py
git commit -m "feat(nepage): multi-select and move action on Cached Songs"
```

---

### Task 10: 导出进度页与完成/后台行为

**Files:**
- Modify: `patch/nepage.c`, `patch/neexport.c`
- Modify: `test/pod/neexport.py`

**Interfaces:**
- Consumes: Task 8 会话状态接口；`ne_export_active/count/row/fail_count/warn_count/err_key/cancel/close`。
- Produces: `NP_MOVE` 页帧（`np_push`/页面状态）；标题 `Moving Songs`；行显示歌名 + `Waiting`/`Moving N%`/`Done`/`Failed: <err_key>`；活动时底部 `Cancel` 胶囊（复用底部 pill 样式）；页面挂在 NetEase 栈内，进度页 Back/硬件 Back 只退出进度页并切到后台，不调 `ne_export_cancel()`，只有 `Cancel` 调 `ne_export_cancel()`；若页面不在前台（切到 Now Playing/其它页/后台）导出继续，回到 NetEase 时若会话仍活动/刚结束同步到 `NP_MOVE`；NetEase 根页面底部在 `ne_export_active()` 时显示 `导出中...` 文件夹入口（i18n key `Exporting...`），点击进入 `NP_MOVE`，会话结束（完成/失败/取消清理结束）后隐藏并刷新根页面；完成后弹 toast（`Moved %d song(s)` 或单数，有失败/警告附计数）并在 `ne_export_close()` 前保留结果直到离开/重建缓存列表。Clear All 与登出入口在 `nepage.c` 先调 `ne_export_cancel()` 再执行清理/登出。

- [ ] **Step 1: Write the failing progress/UI test**

在 `test/pod/neexport.py` 增加 `ui_flow_tests(ctx)`：
- 从 Cached Songs 选择并开始导出后，NetEase 页出现 `Moving Songs` 帧；初始每行 `Waiting`，推进一首次 worker 后行变 `Done`，`Cancel` 可见；失败曲行含 `Failed: File exists`；
- 会话结束出现 `Moved 2 songs` toast（用 `toasts(m)` helper），返回 Cached Songs 后列表只剩失败/未选歌曲且 footer 用量更新；
- 模拟切走页面（切到 Now Playing 或 `EVT_WINDOW_TO_BG`）再跑导出 timer，完成后仍弹 toast；回到 NetEase 页显示完成结果或缓存页；
- 按 Back/硬件 Back 只退出进度页并切到后台，不调 `ne_export_cancel`，导出继续完成；硬件 Back 销毁并重新打开 NetEase 窗口后仍保留活动导出并在根页面显示 `导出中...` 入口；按 Cancel 调 `ne_export_cancel`，当前曲保留缓存、无临时文件、页面退出；
- 导出期间 NetEase 根页面底部显示 `导出中...` 文件夹入口，点击回到正在进行的 `NP_MOVE`；完成后（以及取消清理完成后）入口不再显示；
- 进度页隐藏 Play/Shuffle/Now Playing，保持 navbar Back 与现有滚动/行样式；`ne_export_err_key` 映射四类错误文案。

- [ ] **Step 2: Run test to verify it fails**

Run: `make test TEST=neexport/ui_flow_tests`
Expected: FAIL。

- [ ] **Step 3: Implement `NP_MOVE` frame**

`nepage.c` 增加 `NP_MOVE` 到 frame kinds（不要加入 selection 支持列表）；`np_paint` 绘制行/清空态，`np_tap` 处理行/滚动，底部 `Cancel` 用现有 `ne_bar`/pill 控件或新隐藏 pill；`ne_export_step` 状态变更触发当前页面重绘；`np_on_fg`/page timer 同步会话状态并启动进度页；进度页 Back/硬件 Back 只返回后台、不取消导出，仅在根页面导出活动时绘制 `导出中...` 文件夹入口并在会话结束后移除；结束 toast 与 `ne_export_close` 时机按设计；`tools/pod_ui.py`/`pod_i18n.py` 补齐 `Moving Songs`、`Moving %d%%`、`Moved %d song(s)`/`Moved 1 song`、`File exists`、`Unsupported format`、`Card is full`、`Exporting...`（`导出中...`）等 key 的 13 语言。

- [ ] **Step 4: Run test to verify it passes**

Run: `make test TEST=neexport/ui_flow_tests`
Expected: PASS。

- [ ] **Step 5: Commit**

```bash
git add patch/nepage.c patch/neexport.c test/pod/neexport.py tools/pod_ui.py tools/pod_i18n.py
git commit -m "feat(nepage): export progress page and completion feedback"
```

---

### Task 11: 文档、i18n 与集成验证

**Files:**
- Create: `docs/modules/neexport.md`
- Modify: `docs/architecture.md`（模块索引加入 neexport）
- Modify: `docs/modules/netease.md`（≤40,000 字节内只加简短指针/选择模式例外说明）
- Modify: `docs/recipes.md` / `docs/guide.md`（若新注册的构建/测试触点为重复步骤需要记录，只更新必要行）

**Interfaces:**
- Consumes: 前 10 个任务完成的功能与测试。
- Produces: 与当前行为一致的模块文档（含行为、接口、约束、来源、已知差距与简短 possible improvements，不写计划/测试清单/阶段/设备测试状态）。

- [ ] **Step 1: Write module doc and update indexes**

`docs/modules/neexport.md` 覆盖：多选与入口、单选文件夹模式、路径/命名/清洗规则、标签/封面/歌词写入与三格式容器细节、后台 session/worker/定时器/保护/取消、错误码与不覆盖提交策略、限制与已知差距；`docs/architecture.md` 链接该文档；`netease.md` 仅在 Cached Songs/Selection/Lyrics/Offline cache 相关处加指向 `neexport.md` 的简短引用，若超 40,000 字节则压缩同段旧表述（不删有效规则）。

- [ ] **Step 2: Run docs and tooling checks**

Run: `make test TEST=docs,tools,awtk_fill`
Expected: 全部 PASS（模块索引、链接、字节预算、i18n 表、页面资源检查通过）。

- [ ] **Step 3: Format and run targeted sections**

Run: `make format && make test TEST=neexport,netease/cached_group_tests,netease/selection_tests,netease/cache_tests,libupdate/picker_tests`
Expected: 格式化只由工具产出，所有测试 PASS。

- [ ] **Step 4: Final integration build**

Run: `pgrep -f '[t]ools/check.py --dev'`（应无输出），然后 `make dev`
Expected: PASS；不改 `VERSION`、goldens、`docs/history.md`。

- [ ] **Step 5: Commit**

```bash
git add docs/modules/neexport.md docs/architecture.md docs/modules/netease.md docs/recipes.md docs/guide.md
git commit -m "docs(neexport): document cache move-out feature"
```
