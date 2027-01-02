# NetEase Upstream Isolation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Move NetEase Cloud Music behind a small neutral extension boundary and fork-owned build/content manifests so future upstream merges touch only a few stable seam lines and keep existing behaviour.

**Architecture:** Shared/upstream files call a fork-owned neutral `ext_*` API in `patch/ext.h`/`patch/ext.c`; NetEase code, UI, hooks, strings, icons, pages, settings files and tests stay in existing/fork-owned files. Build/test tools load fork-owned extension manifests through one narrow loader seam each. Generic shared LVGL/network/JSON/palette additions stay neutral; pre-existing upstream online-art mentions of the NetEase service stay untouched.

**Tech Stack:** MIPS C payload compiled by `tools/pod.py`; Python build/tools (`tools/pod*.py`, `check.py`, preview); Unicorn emulator tests (`test/pod`); LVGL pages; `make test`, `make dev`, `make test TEST=docs`.

**Spec:** `docs/superpowers/specs/2027-01-02-netease-extension-seams-design.md`

## Global Constraints

- Follow `AGENTS.md`: work on branch/worktree; feature branch leaves `VERSION`, goldens and history unchanged; no new AWTK pages; pinned binary edits; stock fallback; crash guard/kill switch intact; no paint/main-loop widening; no new binary hooks.
- Preserve all user-visible behaviour, cache formats, API contracts, read-only collections, Dark/Light UI and existing NetEase hook 51.
- Shared/upstream files contain no fork-owned NetEase headers, symbols, branches, page/hook registrations or strings; only neutral `ext_*` capability calls and generic UI/network/JSON/palette additions remain.
- Do not touch unrelated fork changes (Folders expansion, zoneinfo/space, VERSION/releases, `mod_player` generic docstrings, etc.).
- Pre-existing upstream online-art/lyrics NetEase provider code (`pcnet.c`, `pcjson.c`, `lvonlineart.c`, its translations and tests) is upstream-owned and allowed.
- Each commit is a focused step; run targeted sections during work and `make dev PERF=1` once at branch completion.

## Review Focus

- Local/Subsonic/TIDAL records must behave identically through neutral extension defaults (source classification, favourite/covers/lyrics/lookup, boot work). Pin in Tasks 4/5 with existing shared playback tests plus an explicit non-extension sentinel test.
- Saved `/mnt/data/m1plus/home-menu` containing `'q'` (current NetEase saved character) must still select NetEase after its internal id moves; invalid/duplicate/off parsing and Extras order must stay unchanged. Pin in Task 3.
- Boot ordering around crash guard/kill switch: early stream cleanup runs before guard marker logic, download restore only after marker is ready, kill switch still refuses NetEase boot work. Pin in Task 4.
- NetEase read-only likes/cache-path isolation must still toast/no-op without writing local favourites/history/scrobble/queue persistence/online-art. Pin in Task 5 with `lvp_fav`, Queue/Control Center and `qsave`/scrobble tests.
- Manifest collisions (action id, hook site, menu id/char) must fail the build; a new violation in a shared file must fail the boundary test. Pin in Tasks 1/2/3 with synthetic duplicate/violation cases.

---

### Task 1: Boundary guard and temporary allow-list

**Files:**
- Create: `tools/ext_boundary.py`
- Create: `tools/ext_allowlist.py`
- Modify: `test/tools.py` (one seam importing/calling `ext_boundary.tests()`)

**Interfaces:**
- Produces: `ext_boundary.SHARED_FILES` (iterable of shared/upstream-owned source/tool/test paths), `ext_boundary.FORK_PATTERNS` (regexes for fork NetEase integration symbols/headers/strings), `ext_boundary.violations(root='.') -> list[(path, line, text)]`, `ext_boundary.tests()` (self-tests).
- `ext_allowlist.ALLOWED = {relative_path: rationale}` (temporary; emptied by Task 6).

- [ ] **Step 1: Write the failing test.** Add to `test/tools.py` near its other suite calls:
  `import ext_boundary; ext_boundary.tests()`. In `ext_boundary.tests()` assert: a temp tree containing `patch/lvplay.c` with `ne_rec_ours(rec)` reports a violation; a temp tree containing only upstream `patch/pcnet.c` comments about NetEase's online-art service and `tools/pod_i18n.py` `_t('NetEase', ...)` reports no violation; a path present in a temporary allow-list suppresses its violation; the live repo currently has zero violations outside `ext_allowlist.ALLOWED`.
- [ ] **Step 2: Run it and verify it fails.** Run: `uv run python -I test/tools.py`. Expected: import/module failure (`ext_boundary` missing).
- [ ] **Step 3: Implement `tools/ext_boundary.py` and `tools/ext_allowlist.py`.** Scan `.c`, `.h`, `.py` (and `.md` only for fork-owned UI strings) excluding fork-owned paths (`patch/ne*.c/h`, `patch/lvne*`, `patch/ext*`, `patch/nestream*`, `patch/streamtap*`, `tools/ext_*.py`, `tools/necode.py`, NetEase tests/docs/specs/plans, assets). Flag fork extension patterns only: `\b(?:neapi|neaudio|necode|necover|nedl|neexport|nelist|nelogin|nelyric|neparse|neplay|nequal|nestream|netag)\b`, `\bne_(?:rec|cache|likes|lyric|play|api|stream|dl|export|quality|queue|start_playqueue|cover)_?\w*`, `\bnemusic_\w*`, `\blvne\w*`, `\bACT_NEMUSIC\b`, `\bpod_open_ne\w*`, `\bNE_(?:CACHE|LYRIC|ROWS|ID|KIND|QUALITY|ROW|KEEP|ExportING)\w*`, and fork UI string keys (`NetEase Cloud Music`, `NetEase likes are read-only`, `Scan with NetEase Cloud Music`, `NetEase Settings`, `NetEase Cache`). Initialize `ext_allowlist.ALLOWED` from the current tree's violations, one path each, so the live check passes while tasks migrate files; remove each path from the allow-list in its task. Print a sorted list of remaining allowed paths with `--list`.
- [ ] **Step 4: Verify pass.** Run: `uv run python -I test/tools.py`. Expected: 0 failed; live boundary check passes with allow-list.
- [ ] **Step 5: Commit.** `git add tools/ext_boundary.py tools/ext_allowlist.py test/tools.py && git commit -m "Tools: add extension boundary guard"`

---

### Task 2: Build, content and test manifests with narrow loader seams

**Files:**
- Create: `tools/ext_pod.py`, `tools/ext_pages.py`, `tools/ext_i18n.py`, `tools/ext_assets.py`, `tools/ext_preview.py`, `tools/ext_player.py`
- Modify: `tools/pod.py`, `tools/pod_pages.py`, `tools/pod_i18n.py`, `tools/mod_icons.py`, `tools/mod_player.py`, `tools/preview/manual_shots_system.py`, `tools/pod_pins.py` (restore to upstream tag contents), `test/demo_diff.py`, `test/pod/rows.py`, `test/pod/lyrics.py`, `test/pod/harness.py`
- Modify shared tests to move NetEase-specific expectations: `test/pod/menu.py`, `test/pod/i18n.py`, `test/pod/home.py`, `test/pod/playmore.py`, `test/pod/qsave.py`, `test/pod/nowplaying.py`, `test/pod/shared.py` (audit boundary violations list)
- Modify docs in same commit: `docs/recipes.md` (new manifest loader recipes), `docs/modules/payload.md`, `docs/modules/i18n.md` if owner lines change
- Modify `tools/ext_allowlist.py` removing migrated tool paths

**Interfaces:**
- `ext_pod`: `SOURCES: list[str]`, `KEEP: list[str]`, `FUNCTIONS: dict`, `DATA: dict`, `LIBC: dict`, `STOCK_H: list[str]`, `HOOKS: list[dict]` (keys `key`, `addr`, `prologue`, `target`, `trampoline`, `resume`), `gen_asm(gp) -> list[str]`, `install_hooks(patched, ps, payload_len, pod_module) -> list[dict]`, `pin_skipped(addr) -> bool`, `harness_handlers() -> dict[str,str]`, `manifest_hooks(ps) -> dict`.
- `ext_pages`: `ACTIONS: dict[str,int]`, `ITEMS: list[Row]` (label/action/arg), `EXTRAS_ADDITIONS: dict[str, tuple[str,...]]`, `SETTING_FILES: tuple[str,...]`, `INFO_COUNTS: dict[str,int]`; `check()` asserts unique action ids and no collision with upstream.
- `ext_i18n`: `specs(_t) -> list`.
- `ext_assets`: `CARD_GLYPHS: dict`, `POD_ROWS: dict`, `selbar_pieces(mod_icons) -> dict`.
- `ext_preview`: `build(g) -> dict` (returns `{'netease': ..., 'netease-light': ...}` using globals passed by `manual_shots_system`).
- `ext_player`: `SOURCES: list[str]`, `PINS: tuple`, `CALL_EDITS: tuple`, `LIBC: dict`, `KEEP: list[str]`, `check_stock(raw, pod)`, `patch(image, syms, pod)`, `include_manifest_symbol(name) -> bool`, `manifest(syms)`.

- [ ] **Step 1: Write failing tool tests.** Create fork-owned `tools/ext_manifest_tests.py` with `tests()` asserting: `ext_pages.check()` rejects an injected duplicate action id; `ext_pod` contains the `ne_start_playqueue` hook and all NetEase sources; upstream `pod_pins.py` byte-equals tag `1.15.0`; `pod_pages` merged menu includes the NetEase label via `ext_pages`; `pod_i18n.TEXT` still has every migrated NetEase key. Add one `import ext_manifest_tests; ext_manifest_tests.tests()` seam to `test/tools.py`; run `uv run python -I test/tools.py` and see it fail before the manifests exist.
- [ ] **Step 2: Move registries into manifests.** Extract from current `tools/pod.py`: NetEase sources, `NE_KEEP`, NetEase stock `FUNCTIONS`/`DATA` entries, `pthread_self` libc entry, `stock_start_playqueue_trampoline` header/asm, hook 51 install, manifest hook entry, row-edit hook exclusion. Extract from `pod_pages.py`: `ACT_NEMUSIC`, NetEase `ITEMS` row, Extras Streaming membership, NetEase setting files and derived `INFO_SFOLD`/`INFO_DUR` count (compute from merged `SETTING_FILES` length instead of literals). Extract from `pod_i18n.py` all fork-added NetEase translations (leave upstream `NetEase` online-art key). Extract from `mod_icons.py`: NetEase card glyphs, `POD_ROWS` entry and select-bar pieces. Extract from `manual_shots_system.py`: NetEase root shot functions/entry. Extract streamtap additions from `mod_player.py` (sources, pins, call edits, libc, keep, manifest symbol filter). Restore `pod_pins.py` to upstream 1.15.0 content; `pod.py`'s `check_pins` skips addresses in `ext_pod.HOOKS` after extension hook prologue validation; `patch_demo` calls `ext_pod.install_hooks` and manifest includes returned hook entries plus `ext_pod.harness_handlers()`.
- [ ] **Step 3: Add one loader seam per upstream tool.**
  - `pod.py`: `import ext_pod`; append `ext_pod.SOURCES`; merge dicts before `compile_payload`; `keep += ext_pod.KEEP`; add `STOCK_H`/`gen_asm`; call `install_hooks`; manifest merge; test hook exclusions use `ext_pod.pin_skipped`.
  - `pod_pages.py`: `import ext_pages`; merge actions before `_ACTS`; append items/info overflow/setting files; merge extras groups; call `ext_pages.check()`.
  - `pod_i18n.py`: `TEXT.update(dict(ext_i18n.specs(_t)))` after existing `TEXT` definition (assert no duplicate keys).
  - `mod_icons.py`: update manifest dicts after `POD_ROWS`/`SELBAR_PIECES` definitions, before derived names.
  - `mod_player.py`: append `ext_player.SOURCES`, merge `PINS`/`LIBC`/`KEEP`, call `check_stock`/`patch`/`manifest`/symbol filter seam.
  - `manual_shots_system.py`: `SHOTS.update(ext_preview.build(globals()))` after its `SHOTS` definition.
  - `test/demo_diff.py`, `test/pod/rows.py`, `test/pod/lyrics.py`, `test/pod/harness.py`: read extension hook sites/symbols/manifest from `ext_pod` or built `manifest.json` (`harness` registers `MANIFEST['ext_hook_handlers']` resume handlers) instead of inline NetEase lines/constants.
- [ ] **Step 4: Move shared-test NetEase expectations.** Run `uv run python -I tools/ext_boundary.py --list`; for each test module with fork-added NetEase expectations, either derive expected labels/counts/ids from the merged `pod_pages`/`ext_pages` registry or move the NetEase-specific assertion into `test/pod/netease.py`/`test/pod/lvne.py`; keep upstream online-art NetEase provider tests (allowed baseline). Update `ext_allowlist.py` for all tool/test paths now clean.
- [ ] **Step 5: Run targeted tests.** `uv run python -I test/tools.py`; then `make test TEST=tools,patch:netease/registry_tests,patch:lvne/preview_tests,patch:i18n,patch:assets,patch:demo_diff,patch:streamtap`. Expected: PASS.
- [ ] **Step 6: Update docs/recipes and commit.** Add recipes for extension manifest entries/loaders; update payload doc owner lines if needed. Commit all explicit paths with message `Tools: load NetEase registries from extension manifests`.

---

### Task 3: Stable extension menu IDs and saved-menu compatibility

**Files:**
- Modify: `tools/ext_pages.py`, `tools/pod_pages.py`, `tools/pod.py`, `patch/menu.c`, `patch/lvedit.c`, `patch/lvhome.h`, `patch/m1plus.c` (menu word guard), `tools/ext_manifest_tests.py`
- Modify tests: `test/pod/menu.py`, `test/pod/bkpage.py`, `test/pod/radio.py`, `test/pod/netease.py` (menu integration), new assertions in `tools/ext_manifest_tests.py`
- Update docs: `docs/modules/menu.md`, `docs/modules/settings-files.md` (menu ID/char ownership)

**Interfaces:**
- `ext_pages.ITEMS` items carry `id: int` and `char: str`; NetEase item fixed `id=63`, `char='q'` (preserves released saved-menu character; build asserts id in `0..63`, char unused by upstream, and unique).
- `pod_pages.py`: generic registry exposes `MENU_ITEMS` (ordered actual items), `ITEM_BY_ID`, `ID_TO_CHAR`, `CHAR_TO_ID`, `MENU_ID_MAX=64`; `ITEMS`/`ITEM_IDS` remain available to existing callers in manifest display order; `parse_menu_full`/`format_menu` translate via `CHAR_TO_ID`/`ID_TO_CHAR`; `MENU_FILE_MAX` stays `len(ITEMS)+3`.
- Generated `stock.h` symbols: `POD_MENU_ITEMS` (actual count), `POD_MENU_ID_MAX`, `POD_MENU_ALL_IDS`, `POD_MENU_ID_CHARS` (length ID_MAX, 0 unused), `POD_MENU_CHAR_IDS` (128 entries, 255 unused), `POD_MENU_WORDS`/`POD_MENU_ICONS` padded to ID_MAX with empty strings; `lvhome.h`/`m1plus.c` `pod_menu_word` bounds-check id and ignores gaps.
- `menu.c`/`lvedit.c`: off bitsets become 64-bit (`unsigned long long`), all item enumeration loops iterate `POD_MENU_ALL_IDS`, parse maps char→id through generated table and rejects unused ids, save maps id→char through generated table; Settings can still never be off.

- [ ] **Step 1: Write failing tests.** In `tools/ext_manifest_tests.py`, assert: `ext_pages` NetEase item id==63 char=='q'; injected duplicate id/char raises; `parse_menu_full(b'q\n') == ([63], [])`; `format_menu([63]) == 'q\n'`; `parse_menu(b'012345678abcdefghijklmnopq\n')` returns upstream ids `0..24` plus `63`; `POD_MENU_ID_CHARS[25] == 0`; `POD_MENU_CHAR_IDS[ord('q')] == 63`. Run before implementation: fails (current q is id 25, char map absent).
- [ ] **Step 2: Implement manifest/registry mapping.** Add stable id/char to `ext_pages`; replace `pod_pages` index-based `ID_CHARS` logic with char/id maps and merged item list; update `pod.py` generation as in Interfaces; update `menu.c`/`lvedit.c` parse/save/enumeration and `m1plus.c` guard. Keep `EXTRAS_ORDER`/`EXTRAS_GROUP_OF` keyed by id via manifest model; preserve current default menu and Extras display order.
- [ ] **Step 3: Update tests and docs.** Update shared menu tests to use `ext_pages`/merged registry expectations and add assertions that invalid/duplicate/off/Settings-never-off behavior is unchanged and old saved `'q'`/longest saved file parse still works; update `bkpage.py`/`radio.py` hardcoded item ids where they refer to NetEase. Document in `docs/modules/menu.md`/`settings-files.md` that extension items use manifest-assigned reserved IDs/chars and `'q'` preserves NetEase saved lists.
- [ ] **Step 4: Run targeted tests.** `uv run python -I test/tools.py`; `make test TEST=tools,patch:menu,patch:bkpage,patch:radio,patch:netease/menu_integration_tests,patch:lvne/browse_tests`. Expected: PASS.
- [ ] **Step 5: Commit.** `git add ... && git commit -m "Menu: give extension items stable ids and saved characters"`

---

### Task 4: Neutral extension API and shared source/isolation/navigation seams

**Files:**
- Create: `patch/ext.h`, `patch/ext.c` (add `ext.c` to `ext_pod.SOURCES`)
- Modify shared C: `patch/libsrc.c`, `patch/sbsrc.c`, `patch/recent.c`, `patch/scrobble.c`, `patch/qsave.c`, `patch/onlineart.c`, `patch/lvcc.c`, `patch/nowplaying.c`, `patch/lyrics.c`, `patch/playmore.c`, `patch/lvinfo.c`, `patch/lvlyr.c`, `patch/lvgl/lvlyr.c`, `patch/lvhost.c`, `patch/home.c`, `patch/m1plus.c`, `patch/lvedit.c`, `patch/setfiles.c`, `patch/entries.h`, `patch/home.h`, `patch/lvpage.h`
- Move declarations/entry points: `patch/neplay.h` (`ne_start_playqueue`), `patch/lvne.h`/`patch/lvneset.h` (`pod_open_nemusic`, `pod_open_neset`, `nemusic_*`), new/fork `patch/nequeue.h` if needed
- Update fork tests that stub `ne_*` symbols: `test/pod/neplay_audit.py`, `test/pod/netease.py`, `test/pod/lvne.py`, `test/pod/shared.py`, `test/pod/qsave.py`, `test/pod/playmore.py`, `test/pod/nowplaying.py`, `test/pod/lyrics.py`, `test/pod/lvinfo` tests, etc.
- Update docs: `docs/modules/netease.md`, `docs/architecture.md` (new extension boundary module/index), `docs/modules/lvgl.md`/`payload.md` if ownership/symbol references change, new `docs/modules/extension.md` (owner of boundary contract/recipes)
- Update `tools/ext_allowlist.py` removing all shared files migrated here

**Interfaces:** Add `patch/ext.h` with exact neutral API implemented by `ext.c` delegating to existing NetEase functions:
```c
int ext_rec_owned(void *rec);
int ext_path_owned(const char *path);
int ext_rec_remote(void *rec);                 /* ext_rec_owned(rec) || ext_path_owned(REC_PATH) */
int ext_rec_server(void *rec);                 /* extension record or cache path classified as server/read-only */
int ext_rec_fav(void *rec);                    /* -2 not extension, -1 hidden, 0/1 state */
int ext_path_fav(const char *path);            /* -2 not extension, -1 hidden */
unsigned ext_rec_fav_gen(void *rec);           /* 0 when not extension */
int ext_rec_likes_needed(void *rec);           /* 1 when this record's like state should be loaded */
void ext_likes_sync(void);                     /* trigger account like-state load once */
unsigned ext_likes_gen(void);                  /* generation of the extension's like state */
void ext_rec_likes_sync(void *rec);            /* convenience no-op unless extension wants it */
int ext_rec_fav_toggle(void *rec);             /* 1 handled (toast/no write) */
int ext_rec_lookup(void *rec, int artist);     /* -1 not extension, 0 handled RET_OK, 1 handled RET_STOP */
int ext_rec_lookup_available(void *rec);
int ext_rec_cover(void *rec, char *path, unsigned cap);
const char *ext_rec_now_cover(void *rec);
int ext_rec_thumb(void *rec, char *path, unsigned cap);
unsigned ext_cover_gen(void);
unsigned ext_rec_cover_ver(void *rec);
int ext_rec_song_id(void *rec, char *out, unsigned cap);
int ext_rec_size(void *rec);
int ext_rec_level(void *rec, char *out, unsigned cap);
const char *ext_level_label(const char *level);
unsigned ext_rec_info_ver(void *rec);
int ext_rec_info_place(void *rec, char *out, unsigned cap);
enum { EXT_LYRIC_NONE = 0, EXT_LYRIC_LOADING = 1, EXT_LYRIC_READY = 2, EXT_LYRIC_FAILED = 3 };
int ext_lyric_state(void);                     /* -1 not extension, else EXT_LYRIC_* */
void ext_lyric_request(void);
int ext_lyric_retry(void);
int ext_lyric_resolve(void *rec, char *path, unsigned cap, int *handled);
void ext_boot_early(void);
void ext_boot_ready(void);
void ext_play_retime(void);
int ext_open_row(int action);
void ext_destination_closed(void);
int ext_setting_file_count(void);
const char *ext_setting_file_path(int i);
```
For non-extension inputs every query returns the neutral default (mostly 0/-2/-1/no-op), preserving upstream paths.

- [ ] **Step 1: Write failing tests for neutral defaults + call sites.** Add a test in `test/pod/neplay_audit.py` (or existing `shared_playback_ui_tests`) that calls `ext_rec_owned(0)`, `ext_path_owned('/mnt/mmc/song.mp3')`, `ext_rec_fav(0)` (== -2), `ext_path_fav` (== -2), `ext_rec_lookup` (== -1), `ext_lyric_state` (== -1), `ext_open_row(-1)` (== 0); assert an ordinary local record remains `ls_rec_server==0`, `lvp_fav` uses local favourite, `onlineart_can` allowed, `lvinfo` local rows unchanged; assert boot order with a stub ordering recorder: `home_boot` calls `ext_boot_early` before guard marker path and `ext_boot_ready` only in `hm_ready` after marker, kill switch keeps stock behavior. Run targeted test; fails (`ext_*` undefined / old direct calls).
- [ ] **Step 2: Implement `ext.h`/`ext.c`** delegating to `ne_*`/`lvne*`/`ne_export*`/`nestream`/`nedl` exactly as called today. Move NetEase declarations out of `entries.h`/`home.h`; move `pod_open_nemusic`/`pod_open_neset` definitions to `lvne.c`/`lvneset.c`; remove `lvne.h`/`lvneset.h` includes from `m1plus.c`; `m1plus.c` calls `ext_open_row(row->action)`. Move NetEase settings file paths behind `ext_setting_file_count/path` and make `setfiles.c` table access generic (no `NE_CACHE_FILE`/`NEQUAL_FILE` includes) while preserving `INFO_SF` row order/indices; update `pod_pages` derived counts accordingly (already manifest count in Task 2).
- [ ] **Step 3: Replace shared call sites with neutral calls.**
  - Source/history/isolation: `libsrc.c` `ext_rec_owned`/`ext_rec_cover`/`ext_rec_now_cover`; `sbsrc.c` `ext_rec_owned`/`ext_path_owned`; `recent.c` `ext_rec_owned`/`ext_path_owned`; `scrobble.c` `ext_path_owned`/`ext_rec_owned`; `qsave.c` `ext_path_owned`; `onlineart.c` `ext_path_owned`; `lvcc.c` `ext_rec_server`; `nowplaying.c` `ext_rec_owned`/`ext_rec_now_cover`; `lyrics.c` `ext_lyric_resolve`; `playmore.c` `ext_rec_lookup`; `lvinfo.c` `ext_rec_owned`/`ext_rec_info_ver`/`ext_rec_info_place`/`ext_rec_size`; `lvedit.c` `ext_destination_closed`; `lvhost.c` `ext_play_retime`; `home.c` `ext_boot_early`/`ext_boot_ready`; `lvlyr.c`/`lvgl/lvlyr.c` use `EXT_LYRIC_*` via `ext_lyric_state/request/retry`; `lvpage.h` `lvn_lyrics.status` comment/neutral enum, no NetEase names.
  - Ensure no NetEase header remains included in shared files (keep generic `sbnet.h`/`ne` only in fork files).
- [ ] **Step 4: Update fork tests to stub/query `ext_*`** instead of direct `ne_*` where the test is exercising shared UI/isolation (`neplay_audit`, `netease` shared sections, `shared`, `qsave`, `playmore`, `nowplaying`, `lyrics`, `lvcc`, `lvinfo`). Update `test/pod/harness.py` only if new common stubs needed (generic `ext_*` defaults can run real ext.c with `ne_*` stubs).
- [ ] **Step 5: Update docs and allow-list.** Create `docs/modules/extension.md` describing boundary API ownership/shared-vs-extension policy and add to `docs/architecture.md`; update `docs/recipes.md`; update `docs/modules/netease.md` source/ownership lines; remove migrated files from `tools/ext_allowlist.py` (keep only Task 5 playback files).
- [ ] **Step 6: Run targeted tests and commit.** `uv run python -I test/tools.py`; `make test TEST=tools,patch:libsrc,patch:netease/isolation_tests,patch:netease/lookup_tests,patch:netease/cover_tests,patch:netease/lyric_tests,patch:neplay_audit,patch:nowplaying,patch:playmore,patch:qsave,patch:lyrics,patch:lvcc,patch:onlineart,patch:menu/entry_tests,patch:lvne/login_tests,patch:netease/menu_integration_tests`. Commit `Refactor: route shared source and navigation seams through extension API`.

---

### Task 5: Shared playback UI and queue seam

**Files:**
- Modify: `patch/lvplay.c`, `patch/lvqueue.c`, `patch/lvlyr.c`, `patch/lvgl/lvlyr.c`, `patch/shuffle.c`
- Create: `patch/nequeue.c`, `patch/nequeue.h` (move NetEase queue helpers from `shuffle.c`; add `nequeue.c` to `ext_pod.SOURCES`)
- Modify: `patch/neplay.c`/`patch/neplay.h`/`patch/neexport.c` callers of queue helpers/refresh; rename `queuepage_netease_jump_complete` to neutral `queuepage_refresh` in `lvqueue.c` and callers/tests
- Modify shared declarations `patch/home.h` (remove NetEase queue helper declarations; declare in `nequeue.h`/`neplay.h`)
- Update tests: `test/pod/neplay_audit.py`, `test/pod/netease.py`, `test/pod/lvne.py`, `test/pod/lvqueue`/`lvgl.py` tests, `test/pod/neexport.py`, `test/pod/streamtap.py` if shared symbols changed
- Update docs: `docs/modules/netease.md`, `docs/modules/lvgl-player.md`/`lvqueue` module docs, `docs/modules/extension.md`, `tools/ext_allowlist.py` (empty after this task)

**Interfaces:**
- `shuffle.c` keeps/exposes only neutral queue primitives needed by the adapter: existing `pod_queue_lock()`/`pod_queue_unlock()`, plus `void pod_queue_fix_after_replace(unsigned idx, int pos);` and `void pod_queue_fix_after_remove(unsigned idx, unsigned old_size, int pos);` (update Shuffle order/preload invariants under lock). All NetEase-specific search/replace/remove/id-at logic moves to `nequeue.c`; declarations in `nequeue.h` keep existing names `pod_queue_replace_path`, `pod_queue_replace_netease`, `pod_queue_replace_cache_path`, `pod_queue_remove_netease`, `pod_queue_id_at` (fork-owned API, called only by fork files/tests).
- `lvqueue.c`: neutral `void queuepage_refresh(void);` declared in `lvhome.h` or `lvqueue` header; `lvk` likes tracking uses `ext_rec_likes_needed(rec)`, `ext_likes_sync()`, `ext_likes_gen()`, `ext_rec_fav`, `ext_rec_fav_toggle`, `ext_rec_remote`, `ext_rec_thumb`, `ext_rec_lookup_available`, `ext_path_owned`; no `ne_*` symbols.
- `lvplay.c`: generic cover cache fields renamed `ext_path[128]`, `ext_gen`, `ext_ver`, `ext_ready`; uses `ext_rec_remote`/`ext_rec_fav`/`ext_path_fav`/`ext_rec_fav_gen`/`ext_rec_likes_sync`/`ext_rec_fav_toggle`/`ext_cover_gen`/`ext_rec_cover_ver`/`ext_rec_now_cover`/`ext_lyric_state`/`ext_lyric_retry`/`ext_rec_lookup_available`; no NetEase names/headers.
- Shared `lvlyr` calls `ext_lyric_*` and `EXT_LYRIC_*`; no `nelyric.h` include.

- [ ] **Step 1: Write failing tests.** Add assertions in `test/pod/neplay_audit.py`/`test/pod/netease.py`:
  - `lvp_fav` on a NetEase record returns hidden/ready state via ext defaults; `lvp_star` on record/cache path triggers `ext_rec_fav_toggle` (stub) and no local fav write; `onlineart_can` false for cache path.
  - Queue/Now Playing likes sync calls `ext_rec_likes_needed`/`ext_likes_sync`; cache-path queue row has no local write actions; `queuepage_refresh` called after jump.
  - NetEase queue replace/remove tests (`neplay_audit/queue_replace_tests`) still pass via `nequeue.c`; `shuffle.c` generic invariants unchanged (existing queue tests).
  - Search source/binary for `ne_`, `neaudio.h`, `neplay.h`, `necover.h`, `nelyric.h` in `lvplay.c`, `lvqueue.c`, `lvlyr.c`, `lvgl/lvlyr.c`, `shuffle.c` returns none.
  Run failing before implementation.
- [ ] **Step 2: Move queue helpers** from `shuffle.c` to `nequeue.c` using the neutral primitives; keep lock ordering, `home_off`/`dlna_running` guards, preload cancellation, Shuffle order fix and `qsave_mark_dirty` behavior identical. Update fork callers/tests; remove NetEase code/comments/declarations from `shuffle.c`/`home.h`.
- [ ] **Step 3: Refactor `lvplay.c` and `lvqueue.c`** to use neutral `ext_*` API and generic field/function names; preserve cover caching semantics (now playing cover generation/version), sheet disabled actions, read-only like toast, lookup availability, queue likes repaint and post-jump refresh. Update `lvlyr.c`/`lvgl/lvlyr.c` generic lyric status.
- [ ] **Step 4: Verify no direct NetEase references remain.** Clear `tools/ext_allowlist.ALLOWED` (except any justified upstream baseline entries, expected none) and run `uv run python -I tools/ext_boundary.py --list`; assert empty.
- [ ] **Step 5: Run targeted tests.** `uv run python -I test/tools.py`; `make test TEST=tools,patch:neplay_audit,patch:netease,patch:lvne,patch:neexport,patch:streamtap,patch:lvgl,patch:shuffle,patch:queue,patch:lvnow,patch:lvcc,patch:nowplaying`. Fix regressions.
- [ ] **Step 6: Update docs and commit.** Update NetEase/LVGL/extension docs present-tense ownership; commit `Refactor: isolate shared playback UI behind extension API`.

---

### Task 6: Final documentation, strict boundary and full verification

**Files:**
- Modify: `docs/modules/extension.md`, `docs/modules/netease.md`, `docs/recipes.md`, `docs/modules/payload.md` (hook owner/description), `docs/modules/lvgl.md` (page ownership), `docs/modules/settings-files.md` if source/order notes changed
- Modify: `tools/ext_boundary.py` / `tools/ext_allowlist.py` final strict check
- No product code unless verification reveals a defect

- [ ] **Step 1: Tighten boundary check.** Remove temp allow-list entries (file may stay empty or be deleted; update `test/tools.py` seam accordingly). Add assertion in `ext_boundary.tests()` that the repo has zero violations with no allow-list and that a synthetic upstream online-art NetEase comment/key still passes.
- [ ] **Step 2: Update docs/recipes** for recurring steps: adding extension capability, manifest registries, menu IDs/chars, hooks/settings files, tests. Ensure `docs/modules/extension.md` names owners/symbols not constants/lists; update module index in `architecture.md`; keep user manual unchanged unless verification finds a user-visible change.
- [ ] **Step 3: Run docs test.** `make test TEST=docs`. Expected: PASS (budgets, links, anchors, module index, symbol names).
- [ ] **Step 4: Run full targeted regression set.** `make test TEST=tools,netease,neplay_audit,neexport,lvne,streamtap,nequality,nepower,menu,bkpage,radio,lvgl,shuffle,qsave,playmore,nowplaying,lyrics,lvinfo,libsrc,onlineart,lvcc,recent` (or exact section names from `uv run python -I tools/check.py --list`; include every section touching changed shared files). Expected: PASS.
- [ ] **Step 5: Full build and perf/stress verification.** `make dev PERF=1` once at branch completion. Expected: full suite PASS, package verified, payload size/instruction budgets pass (review net change: no hot-path growth; report numbers). Fix any budget/stress failures in owning task code and rerun.
- [ ] **Step 6: Final commit/status check.** `git status --short` clean after commit; `git log --oneline -10` shows focused commits; `VERSION`, `test/golden.sha256`, history unchanged. Commit `Docs: document extension boundary and verify isolation`.
