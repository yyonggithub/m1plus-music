# NetEase Playlist Operations Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add NetEase Cloud Music playlist management (create/edit/delete/collect/add/remove/reorder/sort) to the existing NetEase page stack, using only NetEase APIs and NetEase caches while matching m1+music's local playlist interaction patterns.

**Architecture:** Extend `neparse`/`neapi` with bounded playlist metadata, a complete track-id snapshot (`id`/`at`/`unavailable`), and serial write jobs (create/delete/meta/subscribe/playlist order/track order). Extend `nepage.c` with list action cards, Manage/Edit/Sort/Info/Add-Songs modes, NetEase-only callbacks, and `M1NL4` detail flags. Extend the existing `m1plus_nemusic` asset with list-plus, four action slots, and manage/edit bars; reuse `viewsort`, `selmode`, `lift`, `rowmenu`, `keyboard`, modal confirms/toasts, and painters.

**Tech Stack:** C payload (`patch/neapi.c`, `patch/neparse.c`, `patch/nelist.c`, `patch/nepage.c`), Python AWTK asset/i18n/icon tools (`tools/pod_ui.py`, `tools/pod_i18n.py`, `tools/mod_icons.py`), Unicorn tests (`test/pod/netease.py` and shared i18n/assets tests), PIL preview (`tools/preview/preview_netease.py`).

**Spec:** `docs/superpowers/specs/2026-12-30-netease-playlist-ops-design.md`

## Global Constraints

- All NetEase row/button callbacks call only `ne_api_*`, NetEase caches (`ne-lists`, `ne-art`, etc.) and page memory. Never read/write `/mnt/data/database.db`, local `playlists-*`/`playlists-meta`/`playlist-covers`, local Favorites/myfav, pins, local library, or local sort/view files. Never call `createPlayListItem`, `deletePlaylist`, `batch_delete_file`, `batch_add_file`, `deleteMusicFromPlaylist`, `so_remove_ids`, `so_reorder_rows`, `toolsUpdateDbTable`, `toolsInsertDbTable`, `sg_*`, `pl_*`, `picker_*`, `pins_*`, `plm_*`, `loadLocalClassList`, `stock_playlist_export`, local `playlist_page`/`songs_open_playlist`; never pass local records/`REC_ID` to rowmenu/selection/lift callbacks.
- Requests run only in the `patch/neapi.c` serial worker; the page receives results only through its timer and drops stale results on Back/close/auth/kill switch.
- One pending write per page at a time; repeated clicks are ignored; writes are not auto-retried. Write failure keeps old state and toasts `Try Again` (guard/auth/blocked mapped via `np_err_key`). Write business success (code 200/valid id) is accepted; refresh failure keeps the accepted state and never resends the write. Track/auto-sort order writes are the only exception: business 200/514/518 is not success until a fresh detail readback matches the complete submitted order; mismatch/failure restores the old order and toasts `Try Again`.
- Ownership guard: only ordinary owned playlists (`NE_ROW_OWNED` or detail `creator.userId == current uid && !subscribed`) expose Edit/Edit Info/Sort/Delete/Add Songs/Remove from Playlist/reorder; Favorites (`NE_ROW_LIKED`/`specialType == 5`) never edit/delete/collect/reorder/add/remove and are unmarkable with no drag handle in Created Manage mode; non-owned playlists only expose Collect/Uncollect (Uncollect confirmed) and read-only track operations.
- Complete-snapshot gate: trim/auto-sort execution requires detail `complete == 1` (`trackIds` valid, unique, count == `trackCount`, count ≤ `NE_ROWS_MAX` 1000); transient missing detail is fetched with Loading/retry; still incomplete/truncated shows `Playlist is too large` and no handles/plus/check markers.
- Numeric limits: playlist name 1..63 bytes trimmed, no control bytes; description and tags ≤255 bytes (`KB_LONG` keyboard limit); tags `;`-separated non-empty segments; playlist/track order IDs numeric, ≤1000 IDs, order JSON buffer ≤ `NE_ORDER_JSON_MAX` 24 KiB; `NE_BATCH` 32 for add/remove; list cache `M1NL4` ≤1 MiB/file, 256 files, 16 MiB total, old `M1NL3` miss+unlink.
- User-visible strings in `tools/pod_i18n.py` all 13 languages; icons in `tools/mod_icons.py`; no new hook/fixed-address pin; new widgets default hidden and insensitive; don't widen global paint/main-loop scope.
- Use `uv run python -I` directly; builds/tests pass `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`; feature branch leaves `VERSION`, `test/golden.sha256`, `docs/history.md` unchanged; module doc `docs/modules/netease.md` ≤40,000 bytes; update `docs/recipes.md` if new registries/touchpoints are added.
- Subagents run only targeted `TEST=` sections, never `make dev`/`make check`/full `make test`; caller runs `make dev` after hand-back and `make format` after C edits.

## Review Focus

1. **Write accepted but refresh/readback fails** — create/delete/meta/collect/list-order must retain accepted state and never resend/duplicate; track/auto-sort must restore old order and toast `Try Again`; stale results after Back/close/auth reset are dropped (Tasks 2, 5, 6, 7 tests).
2. **Incomplete or inconsistent snapshots** — missing/short/duplicate `trackIds`, `trackCount` mismatch, >1000 tracks, missing `privileges.st`/`trackIds.at` must be gated or defaulted without wrong membership markers or partial order submission (Tasks 1, 6, 7 tests).
3. **Ownership / Favorites / non-owned / Subscribed** — Favorites unmarkable/no handle/not in order payload; non-owned only Collect/Uncollect; Uncollect confirms; Subscribed manage only uncollects sequentially and has no handles (Tasks 4, 5, 7 tests).
4. **Malformed/oversized/control text and ID/memory safety** — whitespace/control bytes, over-63/255 byte UTF-8, empty joined tags, invalid/oversized/duplicate numeric ids, order JSON/alloc bounds, job buffers freed on cancel/drop (Tasks 1, 2, 6 tests).
5. **Local isolation** — row-menu Add/Remove from Playlist, picker New Playlist, Add Songs search, Manage/Edit/Sort/detail callbacks call only NetEase endpoints and never local SQLite/stock functions/files; asset/list-cache changes leave local pages unchanged (Tasks 0–8 assertions and shared tests).

---

### Task 0: Commit the approved design spec

**Files:**
- Add: `docs/superpowers/specs/2026-12-30-netease-playlist-ops-design.md`

- [ ] **Step 1: Stage and commit the spec**

```bash
git add docs/superpowers/specs/2026-12-30-netease-playlist-ops-design.md
git commit -m "docs(netease): add playlist operations design"
```

---

### Task 1: Playlist detail metadata parser and `M1NL4` cache

**Files:**
- Modify: `patch/neparse.h`, `patch/neparse.c`, `patch/nelist.h`, `patch/nelist.c`
- Tests: `test/pod/netease.py` (`parse_tests`, `list_cache_tests`, `list_cache_ui_tests`)

**Interfaces:**
- Consumes: existing bounded JSON helpers (`ne_obj`, `ne_arr`, `ne_str`, `ne_uint`, `ne_hex64`), `ne_parse_ids`, `nelist.c` `M1NL3` format.
- Produces:
  - In `patch/neparse.h`: `#define NE_DESC_MAX 255`, `#define NE_TAGS_MAX 255`, `#define NE_ORDER_JSON_MAX 24576`; `typedef struct { char name[NE_TITLE], description[NE_DESC_MAX+1], tags[NE_TAGS_MAX+1]; unsigned track_count; unsigned char owned, subscribed, privacy, complete; int nids; char (*ids)[NE_ID]; unsigned *added_at; unsigned char *unavailable; } ne_playlist_info_t;`
  - `int ne_parse_playlist_info(const char *j, unsigned n, const char *uid, ne_playlist_info_t *out);` (zeroes `*out` first; returns 1 when `playlist` object exists, fills fields/snapshot; allocates `ids`/`added_at`/`unavailable` only for valid snapshots, freeing on failure).
  - `void ne_playlist_info_free(ne_playlist_info_t *p);`
  - `int ne_parse_playlist_create(const char *j, unsigned n, char *id, unsigned cap);` (top-level `id` else `playlist.id`; valid id, 1/0).
  - In `patch/nelist.h`: `ne_list_cache_t` adds `int detail_flags;`; format magic `M1NL4` with header field `detail_flags` after `saved`/before key? Use exact header layout `M1NL4\t<first_n>\t<first_more>\t<more>\t<offset>\t<truncated>\t<row_count>\t<saved>\t<detail_flags>\t<key>\n`.

- [ ] **Step 1: Add failing parser/cache tests**

In `parse_tests`, parse a detail body with `playlist: {name:"Road", description:"desc", tags:["rock","90s"], privacy:10, creator:{userId:42}, subscribed:false, trackCount:2, trackIds:[{id:11,at:1700000000000},{id:12,at:1700000001000}], tracks:[...], privileges:[{id:11,st:-200},{id:12,st:0}]}` and uid `"42"`; assert `name=="Road"`, `description=="desc"`, `tags=="rock;90s"`, `privacy==10`, `owned==1`, `subscribed==0`, `track_count==2`, `complete==1`, `ids==["11","12"]`, `added_at==[1700000000,1700000001]`, `unavailable==[1,0]`, and `ne_playlist_info_free` zeroes/frees. Assert incomplete cases set `complete==0` (missing/duplicate `trackIds`, `trackCount != count`, `count > 1000`, invalid id), `subscribed:true` sets `owned==0`, missing `privileges`/`at` defaults `unavailable==0`/`added_at==0`, and `uid==NULL` sets `owned==0`. Assert `ne_parse_playlist_create` reads top-level `{"id":99}`, nested `{"playlist":{"id":"100"}}`, rejects missing/unsafe ids.

In `list_cache_tests`, update `_list_header` default magic to `M1NL4` with `detail_flags`; assert round-trip of `detail_flags` (bits owned/subscribed/private), header layout, malformed/negative flags rejected, and an old valid `M1NL3` file is a miss and unlinked. Add a `list_cache_ui_tests` expectation that detail cache hit restores flags and old `M1NL3` is rewritten/dropped per existing rule.

- [ ] **Step 2: Run failing tests**

Run: `make test TEST=netease/parse_tests,netease/list_cache_tests,netease/list_cache_ui_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: FAIL (missing functions/fields and old cache magic).

- [ ] **Step 3: Implement parser and cache changes**

Add bounded `ne_parse_playlist_info`, `ne_playlist_info_free`, and `ne_parse_playlist_create` in `neparse.c/.h` following existing bounded extraction; convert `trackIds[].at` ms→seconds (0 on missing/overflow), mark `unavailable` from matching `privileges[].id` with `st < 0`, join `tags[]` with `;` capped to `NE_TAGS_MAX`, copy/truncate description on UTF-8 boundary within `NE_DESC_MAX`. Update `patch/nelist.c` magic/header parse/write and `ne_list_free`/load zeroing for `detail_flags`; reject/unlink old `M1NL3` through existing miss path.

- [ ] **Step 4: Run passing tests**

Run: `make test TEST=netease/parse_tests,netease/list_cache_tests,netease/list_cache_ui_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add patch/neparse.h patch/neparse.c patch/nelist.h patch/nelist.c test/pod/netease.py
git commit -m "feat(netease): parse playlist detail metadata and M1NL4 cache"
```

---

### Task 2: Playlist write API jobs and detail uid plumbing

**Files:**
- Modify: `patch/neapi.h`, `patch/neapi.c`
- Tests: `test/pod/netease.py` (new `playlist_api_tests`, add to `SECTIONS`; extend `api_tests` detail case)

**Interfaces:**
- Consumes: Task 1 `ne_playlist_info_t`/`ne_parse_playlist_info`/`ne_parse_playlist_create`; existing `ne_fetch`, `ne_form_add`, `ne_parse_login_code`, `ne_biz_error`, `NE_KIND_*`/result queue.
- Produces:
  - New result kinds appended to the enum (existing values unchanged): `NE_KIND_PLAYLIST_CREATE`, `NE_KIND_PLAYLIST_DELETE`, `NE_KIND_PLAYLIST_UPDATE`, `NE_KIND_PLAYLIST_SUB`, `NE_KIND_PLAYLIST_ORDER`, `NE_KIND_PLAYLIST_TRACK_ORDER`.
  - `ne_result_t` adds `char id[NE_ID];` and `ne_playlist_info_t pl;`; `ne_result_free` frees `pl`.
  - Meta ops enum in `neapi.h`: `NE_PL_META_NAME = 1, NE_PL_META_DESC, NE_PL_META_TAGS, NE_PL_META_PRIVACY`.
  - Functions: `int ne_api_playlist_create(const char *name, int privacy, unsigned gen);`, `int ne_api_playlist_delete(const char *pid, unsigned gen);`, `int ne_api_playlist_meta(const char *pid, int op, const char *text, int privacy, unsigned gen);`, `int ne_api_playlist_sub(const char *pid, int collect, unsigned gen);`, `int ne_api_playlist_order(const char *const *ids, int nids, unsigned gen);`, `int ne_api_playlist_tracks_order(const char *pid, const char *const *ids, int nids, unsigned gen);`, `int ne_api_playlist_detail(const char *pid, const char *uid, unsigned gen);` (queues `NE_KIND_ROWS` scope `NE_SCOPE_PLAYLIST_TRACKS` with optional uid in job).
  - Worker cookie helper `ne_cookie_header_mode(jar,out,cap,with_os)` used only by `ne_api_playlist_sub` with `with_os=0`; existing `ne_cookie_header` delegates with `with_os=1`.

- [ ] **Step 1: Add failing API tests**

Add `playlist_api_tests` asserting via `api_m`/`run_job`:
- create posts `/api/playlist/create` with form `name`, `privacy` (`0`/`10`), `type=NORMAL`, `subType=NORMAL`, `csrf_token=csrf`, returns `id` from top-level/nested and maps non-200/missing id to `NE_ERR`/auth.
- delete posts `/api/playlist/delete/?pid=123` with empty form/no csrf; invalid pid refused (`NE_ERR`, not queued).
- meta posts the four exact URLs/fields with `csrf_token`; name >63 bytes/empty/control and desc/tags >255 bytes or control invalid refused before queueing; privacy only 0/10; empty desc/tags allowed.
- subscribe/unsubscribe post `/api/playlist/subscribe`/`/api/playlist/unsubscribe` with `id` and csrf; the request Cookie header contains `MUSIC_U` but no `os=pc`; 405 maps `NE_ERR`.
- list order posts `/api/playlist/order/update` with `ids=[1,2]` (numeric JSON) + csrf; non-numeric/duplicate/empty/>1000 ids refused; track order posts `/api/playlist/manipulate/tracks` with `op=update`, `pid`, `trackIds=[11,12]` numeric JSON, `imme=false`, `ex=false`, csrf; >1000 or duplicate/non-numeric refused.
- `ne_api_playlist_detail('999','42',gen)` fills `res->pl` via `ne_parse_playlist_info` (owned/complete/at/unavailable) and `ne_result_free` frees it; invalid pid/uid refused.
- Two pending track-order jobs: second refused `NE_ERR`; cancel/drop frees buffers (assert queued job dropped via `ne_api_cancel_all`/`ne_api_drop` leaves no stale result and a later order job succeeds).
- guard/kill switch refuse all writes before queueing; auth gen/queue full behavior follows existing results.

- [ ] **Step 2: Run failing tests**

Run: `make test TEST=netease/playlist_api_tests,netease/api_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: FAIL (missing symbols/kinds/cookie mode).

- [ ] **Step 3: Implement API jobs**

Append kinds and result fields; add `subop`, `privacy`, `text[512]`, `uid[NE_ID]`, and owned heap `char *order` to `ne_job_t`; add job cleanup helper called on dequeue/cancel/drop/completion; implement validation and job runners with exact forms above and csrf snapshot for all required endpoints. Run `ne_parse_playlist_info` in the playlist-detail row worker after `ne_refill_playlist`; store create id in `res->id`. Enforce ≤1 queued/active track-order job and list-order job bounds. Implement cookie-header mode without `os=pc` for subscribe/unsubscribe only.

- [ ] **Step 4: Run passing tests**

Run: `make test TEST=netease/playlist_api_tests,netease/api_tests,netease/login_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add patch/neapi.h patch/neapi.c test/pod/netease.py
git commit -m "feat(netease): add playlist write API jobs"
```

---

### Task 3: Asset, icons, strings, and shared card action slots

**Files:**
- Modify: `tools/pod_ui.py` (`build_nemusic_page`, helper for bottom action bars), `tools/pod_i18n.py`, `tools/mod_icons.py`
- Tests: `test/pod/netease.py` (new `playlist_ui_asset_tests`, add to `SECTIONS`), `i18n`, `assets`, `consts` if new constants are shared

**Interfaces:**
- Consumes: `navbar`, `view_sort_card` (supports 4 actions), `selall_button`, `select_bar`/glass assets, `azlist` patterns, `pod_i18n._t/_f`, `mod_icons` icon generation.
- Produces: `m1plus_nemusic` widgets:
  - navbar button `btn_listplus` at x 168 (same glass/capsule geometry as local Playlists list-plus; icon `pl_ic_new` or 24 px `pod_ic_vsnew`), hidden/insensitive initially.
  - shared view-sort card built with 4 action keys/glyphs (`Select`, `Add to My Albums`, plus slots 8/9 defaults hidden by payload): `act_keys=('Select','Add to My Albums','Edit','Sort')`, `act_glyphs=('pod_ic_vsselect','pod_ic_vsadd','pod_ic_vsedit','pod_ic_vssort')`.
  - hidden bottom bars: `ne_manage_bar` with one centered glass pill `ne_manage_act` (text set at runtime to Delete/Uncollect) and `ne_edit_bar` with two glass buttons `ne_edit_del` (red trash glyph) and `ne_edit_add` (plus glyph), matching local `pl_bar`/`sg_bar` geometry (64 px bar, content height add).
  - strings in all 13 languages: `Manage Playlists`, `Edit Playlist Info`, `Name`, `Description`, `Tags`, `Privacy`, `Public`, `Private`, `Add a description`, `None`, `Separate tags with ;`, `Collect`, `Uncollect`, `Collected`, `Uncollected`, `Delete Playlist?`, `Uncollect Playlist?`, `Uncollect %d playlists?`, `Delete %d playlists?`, `Playlists Deleted`, `Uncollected Playlists`, `Change Song Sort`, `Manual Sort`, `Added Newest First`, `Added Oldest First`, `By Song Title`, `By Album`, `By Artist`, `Keep Unavailable Songs Last`, `Playlist is too large`.
  - icons in `tools/mod_icons.py` (24 px for card actions): `pod_ic_vsnew` (`list-plus`), `pod_ic_vsmanage` (`list-checks`), `pod_ic_vsedit` (`pencil`), `pod_ic_vssort` (`arrow-up-down`), `pod_ic_vseditinfo` (`pencil-line`), `pod_ic_vscollect` (`heart`), plus manage/edit bar glyphs as needed (`pod_ic_vstrash`/existing `pod_ic_remove_red` may be reused).

- [ ] **Step 1: Add failing asset/i18n tests**

Add `playlist_ui_asset_tests`: parse built `m1plus_nemusic.bin`; assert `btn_listplus`, `vs_item8`, `vs_item9`, `vs_label8`, `vs_label9`, `vs_glyph8`, `vs_glyph9`, `ne_manage_bar`, `ne_manage_act`, `ne_edit_bar`, `ne_edit_del`, `ne_edit_add` exist, start `visible=false` and `sensitive=false`; assert `vs_card` action slots labels include the four NetEase actions. Assert new i18n keys exist for all 13 languages and icon images exist in built assets (or add to existing `i18n`/`assets` test expectations per their conventions; use `pod_i18n.text_prop` labels).

- [ ] **Step 2: Run failing tests**

Run: `make test TEST=netease/playlist_ui_asset_tests,i18n,assets LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: FAIL (missing widgets/strings/icons).

- [ ] **Step 3: Implement asset/i18n/icons**

Extend `build_nemusic_page` (keep existing names/geometry; no new window/page registry). Add `btn_listplus` to navbar in the capsule's left position without changing title-room geometry; change `view_sort_card` call to 4 action slots; add hidden manage/edit bars using existing local bar glass/skin builders and row geometry; if new offsets are shared with C, add them to `patch/offsets.inc`/`tools/cdefs.py`/`test/consts.py` only when C reads them. Add all strings with official-style translations in all 13 languages and icons to `tools/mod_icons.py` outputs/lists.

- [ ] **Step 4: Run passing tests**

Run: `make test TEST=netease/playlist_ui_asset_tests,netease/registry_tests,i18n,assets LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add tools/pod_ui.py tools/pod_i18n.py tools/mod_icons.py patch/offsets.inc test/consts.py test/pod/netease.py
git commit -m "feat(netease): add playlist operation UI assets and strings"
```
(Include `patch/offsets.inc`/`test/consts.py` only if offsets were added.)

---

### Task 4: List actions, New Playlist, picker row, and Manage mode

**Files:**
- Modify: `patch/nepage.c` (page state/helpers, list and picker flows), `patch/neapi.c` only if small helper bugfixes needed (keep API contracts from Task 2)
- Tests: `test/pod/netease.py` (new `playlist_manage_tests`, add to `SECTIONS`; update `ui_tests`/`view_sort_tests`/`selection_tests` affected expectations)

**Interfaces:**
- Consumes: Task 2 jobs `ne_api_playlist_create`, `ne_api_playlist_delete`, `ne_api_playlist_sub`, `ne_api_playlist_detail`; Task 3 widgets `btn_listplus`, `ne_manage_bar`, `ne_manage_act`; existing `keyboard_open`, `np_edit_start` (add flow), `pod_confirm`, `pod_toast`, `m1_sel_*`, `rowmenu_*`, `np_card_config`/`np_vs_action`, cache invalidation helpers.
- Produces in `nepage.c`:
  - `np.pl_pending` (or equivalent single-write state) fields for `write_kind/write_gen/write_deadline/write_op/write_pid/write_text`; helpers `np_write_busy()`, `np_write_fail()`, `np_write_done()`; `np_card_mode` (`0` closed, `1` view-sort, `2` list-plus actions, `3` privacy/create).
  - `np_open_list_actions()`, `np_create_start()`, `np_create_privacy(int privacy)`, `np_picker_new_row()`, `np_manage_enter(int kind_created)`, `np_manage_leave()`, `np_manage_act()`; list-plus and manage-mode callbacks bound to these NetEase-only handlers.
  - Picker `np.pick_ids` reused for New Playlist auto-add; synthetic New Playlist row at display index 0 in `pick=1` only (not in `np.rows`, not cached, not markable).
  - Cache invalidation helper covers playlist detail/Created/Subscribed/Recommended/Search Playlists keys per spec.

- [ ] **Step 1: Add failing list/picker/manage tests**

Add `playlist_manage_tests` using `_page_route` with `/api/user/playlist` created (`userId:42`, owned, including Favorites `specialType:5` first) and subscribed rows, `/api/v3/song/enhance/player/url/v1`, and new answer handlers for create/delete/unsubscribe:
- Created/Subscribed pages show `btn_listplus`; Created actions card lists `New Playlist` + `Manage Playlists`, Subscribed only `Manage Playlists`; local-only actions never appear. Tapping New Playlist opens keyboard with title/hint, Done non-empty opens Public/Private card with `Public` highlighted; choosing `Private` posts create form `privacy=10` + csrf; success refreshes Created list and opens the new empty detail page; failure toasts `Try Again` and stays; empty/whitespace/control/overlong names do not post; Back cancels.
- Picker (`selection Add to Playlist` on a song list) has synthetic `New Playlist` row first, no `btn_listplus`/`...`; tapping it runs create flow then posts `manipulate/tracks` add with picker song ids in 32-batches; success toasts `Added to Playlist` and closes picker; add failure leaves picker/new playlist present and toasts `Try Again`; row is not in cache.
- Created Manage mode: list-plus/`...` hidden, marks work in grid and list, Select All/Deselect All, Favorites row unmarkable/no handle/absent from order payload; bottom pill label `Delete`, dim at 0; confirm single/plural exact keys; delete posts one DELETE per marked id sequentially (assert request order and single in-flight), success refreshes list/toasts, partial failure toasts `Try Again` and retains remaining marks; Back/× restores.
- Subscribed Manage mode: same entry/no handles/no order request; bottom pill `Uncollect`; confirm `Uncollect Playlist?`/`Uncollect %d playlists?`; sequential `/api/playlist/unsubscribe` per marked id; success `Uncollected`/`Uncollected Playlists`, failure handling.
- Kill switch/Wi-Fi guard refuses create/delete/unsubscribe with `Try Again` and no requests; pending write ignores duplicate click; closing page drops stale result; after create success but list refresh failure, state does not resend create (assert one create request).

- [ ] **Step 2: Run failing tests**

Run: `make test TEST=netease/playlist_manage_tests,netease/ui_tests,netease/view_sort_tests,netease/selection_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: FAIL (missing handlers/widgets behavior).

- [ ] **Step 3: Implement list actions, create/picker, Manage**

Bind `btn_listplus`, extend `np_card_config`/`np_on_vs_item` for card mode actions (view-sort vs list-plus vs privacy/create; never local `pl_*` callbacks); implement keyboard continuation, privacy card highlight, create result handling and cache invalidation; implement picker synthetic row and auto-add loop reusing existing NetEase batch edit flow; implement Manage mode with `m1_sel_*` marks/Select All/chrome for grid/list, exact confirm strings/toasts, sequential delete/unsubscribe with single pending write, Favorites unmarkable, and cleanup on leave/auth/destroy. Keep layout/geometry helpers shared with existing NetEase rows; do not add local DB/files.

- [ ] **Step 4: Run passing tests**

Run: `make test TEST=netease/playlist_manage_tests,netease/ui_tests,netease/view_sort_tests,netease/selection_tests,netease/favorites_ui_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add patch/nepage.c test/pod/netease.py
git commit -m "feat(netease): add playlist list actions, creation, picker row, and manage mode"
```

---

### Task 5: Detail card, Collect/Uncollect, and Edit Info page

**Files:**
- Modify: `patch/nepage.c` (frame kind `NP_PLAYLIST_INFO`, detail metadata state, card config)
- Tests: `test/pod/netease.py` (new `playlist_info_tests`, add to `SECTIONS`; extend `api_tests`/`view_sort_tests` if needed)

**Interfaces:**
- Consumes: Task 2 `ne_api_playlist_detail`, `ne_api_playlist_meta`, `ne_api_playlist_sub`, `ne_api_playlist_delete`; Task 3 strings/icons/card actions; Task 1 `ne_playlist_info_t`; existing `keyboard_open`, `pod_confirm`, `np_load`, cache helpers, `np_err_key`.
- Produces in `nepage.c`:
  - `NP_PLAYLIST_INFO` frame kind in `np_frame_t` stack; page state holds current detail `ne_playlist_info_t`/flags and a `fresh` marker; helper `np_detail_need()` requests forced detail refresh with Loading when absent; `np_detail_take()` consumes `res->pl` and frees it; updates frame owned/subscribed/private flags and `M1NL4` `detail_flags`.
  - `np_info_open(pid,name)`, `np_info_row(int row)` (rows 0..4: Name/Description/Tags/Privacy/Delete Playlist), `np_info_edit(int row)`; `np_collect_toggle(int collect)`.
  - Card action config for playlist detail: owned `Select/Edit/Edit Info` (Sort added in Task 7) + non-owned `Select/Collect|Uncollect` + liked only `Select`; Delete moved to Info page bottom red row.

- [ ] **Step 1: Add failing detail/info tests**

Add `playlist_info_tests` with detail route returning metadata/`trackIds`/`privileges`/`tags`; assert:
- Detail response fills owned/subscribed/privacy and card action rows per state: owned shows `Select`, `Edit`, `Edit Info` (no `Collect`); non-owned unsubscribed shows `Select`+`Collect`; subscribed shows `Select`+`Uncollect`; liked/Favorites shows only `Select`; action rows call only NetEase endpoints. Cached detail without fresh metadata triggers forced detail request/Loading; failure shows retry; metadata flags saved to `M1NL4` and restored on cache hit.
- Collect posts subscribe and flips to `Uncollect`/toasts `Collected`, invalidates Subscribed cache; Uncollect shows confirm `Uncollect Playlist?`, No sends nothing, Yes posts unsubscribe/toasts `Uncollected`; failure keeps old state and toasts `Try Again`; single pending blocks repeats; stale result dropped on Back/close.
- Edit Info page: rows `Name`, `Description`, `Tags`, `Privacy`, red `Delete Playlist`; Name keyboard uses initial name, trims/validates 1..63 bytes (`KB_MAX`), same name no-op, success updates title/back-frame title/cache, failure keeps old value `Try Again`; Description/Tags use `KB_LONG` 255-byte cap, empty desc clears, tags trim/dedup empty segments/`;` join, failure keeps old; Privacy card highlights current value, tapping current is no-op, other posts `privacy=0|10`, updates row; Delete confirms `Delete Playlist?`, posts delete, success pops info+detail and refreshes list, failure stays `Try Again`; create with metadata missing shows Loading/retry; closing/auth reset clears page state.
- Assert no local `database.db` writes/stock playlist calls are reachable from any Info/card callback (inspect test machine writes/calls or mock absence).

- [ ] **Step 2: Run failing tests**

Run: `make test TEST=netease/playlist_info_tests,netease/api_tests,netease/ui_tests,netease/menu_integration_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: FAIL (missing page/frame/actions).

- [ ] **Step 3: Implement detail metadata, card actions, Info page**

Extend `np_load`/detail handling to call `ne_api_playlist_detail(pid, np.uid, gen)` and consume `res->pl`; store flags/cache; add frame kind and menu-row painter path (reuse existing row layout/chevron/text styles); implement NetEase-only keyboard/meta/delete callbacks and privacy card reuse; implement Collect/Uncollect with confirmation and cache invalidation; update `np_card_config` and visible action rows per state; keep Delete out of the card (Info page bottom row). Ensure Back/pop/destroy/auth cleanup.

- [ ] **Step 4: Run passing tests**

Run: `make test TEST=netease/playlist_info_tests,netease/api_tests,netease/ui_tests,netease/menu_integration_tests,netease/playlist_manage_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add patch/nepage.c test/pod/netease.py
git commit -m "feat(netease): add playlist detail actions, collect, and edit info page"
```

---

### Task 6: Edit mode, add/remove songs, Add Songs search, and row menu

**Files:**
- Modify: `patch/nepage.c` (Edit mode, Add Songs search mode, row menu, empty playlist row), `patch/rowmenu.c`/`patch/rowmenu.h` only if generic row-sheet API needs a NetEase-only callback hook (no local page behavior change)
- Tests: `test/pod/netease.py` (new `playlist_songs_tests`, add to `SECTIONS`; update `menu_integration_tests`/`selection_tests` affected expectations)

**Interfaces:**
- Consumes: Task 2 `ne_api_playlist_edit`, `ne_api_playlist_detail`; Task 3 `ne_edit_bar`/`ne_edit_del`/`ne_edit_add`/navbar check icon; Task 5 detail metadata state; Task 4 pending write pattern; existing `np_edit_*` batching, `m1_sel_*`, `rowmenu_*`, search page helpers.
- Produces in `nepage.c`:
  - Playlist detail Edit mode state (`np.edit_mode`, `np.edit_pid`, `np.edit_info`, `np.edit_snapshot`), `np_edit_mode_enter()`, `np_edit_mode_leave()`, `np_edit_delete_marked()`, `np_edit_add_open()`.
  - Owned empty playlist paints a synthetic **Add Songs** row (no selection/play; tap opens `np_add_songs_open`).
  - Add Songs search state: frame fields `add_pid[NE_ID]`, `add_name[NE_TITLE]`, plus `np.add_have`/`np.add_n` heap snapshot copied from detail for membership; `np_add_songs_open(pid,name)`; results use NetEase `/api/search/get` songs only, fixed Songs category, title `Add to <name>`, check/plus markers, tap adds via one-id `np_edit_start` add pending, back/✓ returns to Edit.
  - Row sheet additions on NetEase track rows: **Add to Playlist** opens picker with the row id; owned playlist tracks add red **Remove from Playlist** (no confirm, single-id del) using NetEase callbacks only (`rowmenu_open_rows` or `rowmenu_set_remove` replacement without local `sg_remove_one`/`so_remove_ids`).

- [ ] **Step 1: Add failing song-edit tests**

Add `playlist_songs_tests`:
- Entering Edit from owned detail hides pills/`...`/list-plus, shows edit bar Delete/+ and check disc, resets non-Default song display sort to Default, marks rows, Select All/Deselect; empty playlist shows Add Songs row and Edit works; non-owned/liked playlists never expose Edit/Remove/Add Songs.
- Delete: none marked inert; confirm single/plural exact keys; batch `op=del` ≤32 ids per request in order; success toast `Removed from Playlist`, reload keeps Edit with marks cleared; failure restores marks and toasts `Try Again`; pending ignores repeats; Back/destroy drops batches.
- Row sheet: track rows gain `Add to Playlist` opening picker with that row id and adding to target; owned playlist tracks add red `Remove from Playlist` last group (Favorites/non-owned/Downloads excluded); single remove posts del, success reloads scroll preserved, failure toasts `Try Again`; `+`/Add Songs search opens with `Add to <name>`, forced Songs category, only NetEase search requests, plus/check markers from snapshot (already-in-playlist inert), tap adds and flips to check + `Added to Playlist`, failure remains plus + `Try Again`; back restores detail with Edit/marks preserved; incomplete snapshot shows Loading then `Playlist is too large`/no markers.
- Assert rowmenu/picker/search callbacks never touch local stock calls/files (no `batch_add_file`/`sg_*`/local DB).

- [ ] **Step 2: Run failing tests**

Run: `make test TEST=netease/playlist_songs_tests,netease/menu_integration_tests,netease/selection_tests,netease/ui_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: FAIL (missing Edit/Add Songs/menu rows).

- [ ] **Step 3: Implement Edit mode, Add Songs, row menu**

Implement Edit mode using `m1_sel_*` chrome and `ne_edit_bar`/`ne_edit_del`/`ne_edit_add` with exact NetEase batch delete/restore semantics; copy detail snapshot ids into bounded `np.add_have` for Add Songs membership and free on leave/close/auth; extend search frame handling for add mode (title, forced songs, check disc, markers, one-id add pending, no play on tap, only NetEase search); add synthetic empty Add Songs row; add row-sheet rows with NetEase-only callbacks (never call local `rowmenu_set_remove`/`sg_remove_one` for NetEase rows); update existing menu expectations.

- [ ] **Step 4: Run passing tests**

Run: `make test TEST=netease/playlist_songs_tests,netease/menu_integration_tests,netease/selection_tests,netease/ui_tests,netease/paging_tests,netease/search_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add patch/nepage.c patch/rowmenu.c patch/rowmenu.h test/pod/netease.py
git commit -m "feat(netease): add playlist edit mode and song add/remove flows"
```

---

### Task 7: Drag reorder and Change Song Sort page

**Files:**
- Modify: `patch/nepage.c` (Manage Created handles/order, Edit handles/track order, `NP_PLAYLIST_SORT` frame and sorting computation, card Sort action)
- Tests: `test/pod/netease.py` (new `playlist_sort_tests`, add to `SECTIONS`; update `playlist_manage_tests`/`playlist_info_tests` card action expectations)

**Interfaces:**
- Consumes: Task 2 `ne_api_playlist_order`, `ne_api_playlist_tracks_order`; Task 4 Manage mode; Task 5 detail metadata/snapshot and frame pattern; Task 6 Edit mode; shared `lift.c` (`m1_lift_*`), name collation helpers used by NetEase sort (`cc_name_keys`/`cc_key_cmp` or existing NetEase comparator respecting missing last/API tie), `ne_playlist_info_t.added_at`/`unavailable`.
- Produces:
  - Manage Created drag handles when list+Default+complete loaded non-liked rows; `np_manage_reorder_drop(new_display_slot)` builds full non-liked ID list and sends `ne_api_playlist_order`; order snapshot preserved for rollback.
  - Edit mode drag handles using shared `lift.c`; `np_edit_reorder_drop()` sends full complete id list via `ne_api_playlist_tracks_order`, keeps pending until readback detail order matches; rollback old order/marks on failure.
  - `NP_PLAYLIST_SORT` frame kind; rows `Manual Sort`, `Added Newest First`, `Added Oldest First`, `By Song Title`, `By Album`, `By Artist`, `Keep Unavailable Songs Last`; `np_sort_open()`, `np_sort_pick(row)`, `np_sort_compute(row, old_ids, n, new_ids)`; card owned action now final `Select/Edit/Edit Info/Sort`.

- [ ] **Step 1: Add failing reorder/sort tests**

Add `playlist_sort_tests`:
- Manage Created drag (list, Default, complete paged list loaded): pressing handle + drop calls `ne_api_playlist_order` with full non-liked created numeric ID JSON order; optimistic local order updates and marks follow; failure restores old order + `Can't reorder playlist`; no handles in Grid, non-Default sort, Subscribed, truncated/>1000 or paging-incomplete (auto-load remaining pages; failure hides handles); Favorites not in payload; pending order blocks repeats.
- Edit drag: handle only when `complete==1` and not truncated; drop sends `op=update` numeric JSON full order; 200/514/518 not success until detail reload returns exact order; mismatch/readback failure restores old order/marks + `Try Again`; write failure restores immediately; no automatic resend; pending blocks drag.
- Sort page: owned card has `Sort`; page rows exact labels; missing snapshot Loading/retry, incomplete `Playlist is too large`; compute assertions: Added Newest/Oldest by `added_at` (missing last in both), Title/Album/Artist by name collation with missing last and API tie order, Keep Unavailable Last moves `privileges.st < 0` to bottom keeping relative order; same resulting order sends no request; sort posts full numeric JSON via same track-order job, readback confirm/rollback same as drag; Manual Sort closes page and opens Edit mode; non-owned/liked cannot open; stale results dropped on Back.
- Assert no local sort/DB files (`playlists-sort`, `plorder`, `database.db`) are written/read by any callback.

- [ ] **Step 2: Run failing tests**

Run: `make test TEST=netease/playlist_sort_tests,netease/playlist_manage_tests,netease/playlist_info_tests,netease/playlist_songs_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: FAIL (missing handles/sort page/actions).

- [ ] **Step 3: Implement reorder and Sort page**

Wire shared `lift.c` into Manage and Edit handles with geometry matching local handle (x 286, hot zone 262..310, text end 262) and edge scroll; implement full-order submission, readback compare for track order, rollback and cleanup; add `NP_PLAYLIST_SORT` frame using the Info page row style and computation helpers with stable/missing-last sorts and unavailable-last; update card action rows to include Sort and update tests; never call local reorder helpers/DB/files.

- [ ] **Step 4: Run passing tests**

Run: `make test TEST=netease/playlist_sort_tests,netease/playlist_manage_tests,netease/playlist_info_tests,netease/playlist_songs_tests,netease/selection_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: PASS.

- [ ] **Step 5: Commit**

```bash
git add patch/nepage.c test/pod/netease.py
git commit -m "feat(netease): add playlist and track reordering and song sort page"
```

---

### Task 8: Preview, module docs, recipes, and final targeted verification

**Files:**
- Modify: `tools/preview/preview_netease.py`, `docs/modules/netease.md`, `docs/recipes.md` (only if new registries/touchpoints/touchpoints in the change need recipe updates)
- Tests: all new/affected `netease/*` sections, `i18n`, `assets`, `consts`, `docs`

**Interfaces:**
- Consumes: all prior tasks.
- Produces: preview states/mockups for list action card, Subscribed manage, Edit Info, Sort, Edit mode, Add Songs search, picker New Playlist; module doc sections describing current behavior/API table/limits/known gaps; recipes entries if new touchpoints were registered.

- [ ] **Step 1: Add preview states and update docs**

Extend `tools/preview/preview_netease.py` with the new states (using shared layout/text mockups, no hardware-only visuals); update `docs/modules/netease.md`: API table incl. new endpoints/forms, playlist operations UI/modes/caches (`M1NL4`), ownership/write/readback rules, limits (1000 snapshots, 24 KiB order buffer, strings/limits), known gaps (cover/share/recycle bin excluded, real-account write verification needed); update `docs/recipes.md` if new page/frame/touchpoint registry entries or recurring steps were introduced. Check doc byte budget/link tests.

- [ ] **Step 2: Run docs and preview checks**

Run: `make test TEST=docs,i18n,assets LLVM_BIN=/usr/bin LLD_BIN=/usr/bin` and generate preview with `uv run python -I tools/preview/preview_netease.py work/check/release/work/mod-release` (or current build path); crop with `tools/peek.py` to inspect new preview images.
Expected: docs/assets/i18n PASS and previews rendered.

- [ ] **Step 3: Run focused NetEase tests**

Run: `make test TEST=netease/parse_tests,netease/list_cache_tests,netease/list_cache_ui_tests,netease/api_tests,netease/playlist_api_tests,netease/playlist_ui_asset_tests,netease/playlist_manage_tests,netease/playlist_info_tests,netease/playlist_songs_tests,netease/playlist_sort_tests,netease/ui_tests,netease/view_sort_tests,netease/selection_tests,netease/menu_integration_tests,netease/favorites_ui_tests,netease/paging_tests,netease/search_tests,netease/isolation_tests,netease/audit_fix_tests,netease/audit2_fix_tests LLVM_BIN=/usr/bin LLD_BIN=/usr/bin`
Expected: PASS.

- [ ] **Step 4: Commit**

```bash
git add tools/preview/preview_netease.py docs/modules/netease.md docs/recipes.md
git commit -m "docs(netease): document playlist operations and add previews"
```

- [ ] **Step 5: Hand back for caller verification**

Report changed files, focused test results and any deviations; leave `make dev`/`make check` to the caller (do not run them in a subagent), and do not modify `VERSION`, goldens, or `docs/history.md`.
