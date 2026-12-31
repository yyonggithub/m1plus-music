# NetEase Cloud Music Read-Only Implementation Plan

**Goal:** Remove all NetEase Cloud Music account-collection write UI, state, API jobs and code while keeping sign-in, browsing, playback, read-only liked state, local cache/downloads/export and play reporting.

**Architecture:** Delete write paths vertically from `patch/nepage.c` and `patch/lvplay.c`, then `patch/neplay.c`, then `patch/neapi.c`/`patch/neparse.c`, with generated assets/strings/icons and tests updated in the same task so the payload always builds and passes. Keep read endpoints, `/api/song/like/get`, `/api/feedback/weblog`, auth, caches and downloads.

**Spec:** `docs/superpowers/specs/2026-12-31-netease-read-only-design.md`

## Global Constraints

- Work in the `netease-read-only` worktree at `/home/deploy/Workspace/m1plus-music-readonly`; never on `main`.
- Run `make setup` once in that worktree before tests. Do not borrow another checkout's `.venv` or `work/`.
- Leave `VERSION`, goldens and history unchanged; integration owns them.
- No compatibility flags, no new AWTK/LVGL pages, no stock widget renames/deletions; hidden widgets stay insensitive.
- Keep sign-in/cookie import/logout, read-only liked state via `/api/song/like/get`, play reporting via `/api/feedback/weblog`, local caches, downloads, export and cache removal.
- Delete only files/symbols listed in the spec. Run `make format` after C edits; never run `ruff format`. Stage explicit paths; never `-A`.

## Review Focus

- Tapping a NetEase star (Now Playing or queue) or the liked row must never send `/api/radio/like`, change the liked set optimistically, or write stock Favorites; the liked display still updates from `/api/song/like/get`.
- Playback crossing 30 s must still send `/api/feedback/weblog` startplay/play reports; cleaning `neplay.c` must not drop them.
- Removing write state must leave read-only Created/Subscribed playlists, My Albums, Favorites and playlist track ordering navigable and playable.
- Download, queue, selection download/move/export, local cached-song removal and page widget bindings must keep working after widgets are removed; a missing bound widget fails page open.
- Sign-in/logout/auth changes and likes fetch still work after removing write endpoints and adapting test route handlers, without leaving fixture handlers for deleted write paths.

---

### Task 1: Remove playlist write UI, assets, strings, icons and tests

**Files:**
- Modify: `patch/nepage.c` (playlist write state, modes, row-sheet actions, selection actions, bindings)
- Modify: `tools/pod_ui.py`, `tools/pod_i18n.py`, `tools/mod_icons.py` (write-only NetEase widgets/strings/icons)
- Modify: `test/pod/netease.py` (asset/UI/selection tests; delete playlist write sections)
- Test: `test/pod/netease.py`, `test/pod/i18n.py` (only if a removed key is still referenced), `test/pod/assets.py` (only if asset registry changed)

**Interfaces:**
- Consumes: existing read/play/queue/download/select/export functions in `patch/nepage.c`.
- Produces: `m1plus_nemusic` without `btn_listplus`, `ne_manage_bar`, `ne_manage_act`, `ne_edit_bar`, `ne_edit_del`, `ne_edit_add`, `ne_pladd`, `ne_pldel`, `vs_item8`, `vs_item9` and without playlist create/manage/edit/info/sort/collect/delete/add/remove states or callbacks. Selection keeps Download, Play Next/After, Move to Folder and Cancel; view-sort keeps read-only view/list sort.

- [ ] **Step 1: Write the failing read-only playlist UI test.** In `test/pod/netease.py`, make `playlist_ui_asset_tests` assert the removed widgets (`btn_listplus`, `vs_item8`/`vs_item9` and their labels/glyphs, `ne_manage_bar`, `ne_manage_act`, `ne_edit_bar`, `ne_edit_del`, `ne_edit_add`, `ne_pladd`, `ne_pldel`) are absent from `m1plus_nemusic.bin` and that `patch/nepage.c` contains no playlist write text (New Playlist, Manage Playlists, Edit Playlist Info, Change Song Sort, Add/Remove from Playlist, Delete Playlist, Uncollect Playlist?). Also drop the removed names from `PAGE_NAMES`; delete `playlist_info_tests`, `playlist_songs_tests`, `playlist_manage_tests` and `playlist_sort_tests` and their `SECTIONS` entries; strip selection add/remove assertions from `selection_tests` (keep download/queue/move); update `view_sort_tests` to the read-only view/list-sort controls; keep a `ui_tests` smoke navigation (My Music > Created/Subscribed Playlists > a playlist detail, tap a track, confirm playback with no write request); and fix track-sheet index assertions whose order changes.

- [ ] **Step 2: Run the failing test.**

Run: `make test TEST=netease/playlist_ui_asset_tests`
Expected: FAIL because the removed widgets and write text still exist.

- [ ] **Step 3: Remove the playlist write path from `patch/nepage.c`.** Delete the spec'd playlist write functions/state/bindings: `np_create_*`, `np_manage_*`, `np_pick_*` playlist target picker, `np_edit_*`, `np_add_songs_*`, `np_info_*`, `np_collect_toggle`, `np_write_*`, `np_sort_*`/`NP_SORT_*`, playlist sort/info frames (`NP_PLAYLIST_INFO`, `NP_PLAYLIST_SORT`), `NP_CARD_PRIVACY`/write action modes, `ne_pladd`/`ne_pldel` selection actions, row-sheet `NP_RM_ADD`/`NP_RM_RM_PL`, and write invalidation/likes-forget calls. Keep browsing, playlist detail track reads/order, Favorites, read-only list/view sort, selection download/queue/move, row-sheet Play/Queue/Download/local Remove, and read-only liked state.

- [ ] **Step 4: Remove the dead asset controls and their strings/icons.** In `tools/pod_ui.py` remove the NetEase manage/edit bars and playlist action-card entries (`Edit`, `Sort`), list-plus button, and `ne_pladd`/`ne_pldel` select-bar children; keep Select/Add to My Albums (album remove is Task 2), Download, Play Next/After, Move to Folder and Cancel. In `tools/pod_i18n.py` and `tools/mod_icons.py` delete only keys/glyphs no longer referenced anywhere else (`grep` before removing each); keep shared strings/icons and all read-only/liked labels.

- [ ] **Step 5: Format and run focused tests.**

Run: `make format && make test TEST=netease/playlist_ui_asset_tests,netease/selection_tests,netease/ui_tests,netease/view_sort_tests,i18n,assets`
Expected: all PASS; fix any remaining references to deleted widgets/keys.

- [ ] **Step 6: Commit.**

```bash
git add patch/nepage.c tools/pod_ui.py tools/pod_i18n.py tools/mod_icons.py test/pod/netease.py test/pod/i18n.py test/pod/assets.py
git commit -m "refactor(netease): remove playlist write UI and actions"
```

### Task 2: Remove album and song-like write controls; make NetEase star read-only

**Files:**
- Modify: `patch/nepage.c` (album add/remove, Like/Unlike sheet action/toggle, Favorites prune pending check remains compilable)
- Modify: `patch/lvplay.c` (`lvp_star` NetEase branch)
- Modify: `tools/pod_ui.py`, `tools/pod_i18n.py`, `tools/mod_icons.py` (album action card slot and write-only strings/icons)
- Modify: `test/pod/netease.py` (favorites/album/isolation tests)
- Test: `test/pod/netease.py`

**Interfaces:**
- Consumes: read-only liked state API `ne_rec_liked`, `ne_likes_gen`, `ne_likes_need`; album/list read pages.
- Produces: NetEase track sheets have no Like/Unlike/Add to Playlist/Remove from Playlist; album pages have no Add to/Remove from My Albums action; tapping the LVGL Now Playing star on a NetEase record returns without request/state change, while the star still displays `ne_rec_liked`.

- [ ] **Step 1: Write failing read-only tests.** In `test/pod/netease.py`:
  - Rewrite `favorites_ui_tests` to keep the read-only star assertions (liked row has a star and narrowed title, unliked row has none, Cached Songs/search stars, long/badge titles) and assert the row sheet offers no Like/Unlike (read the visible `rm_label*` before closing), the account's liked set never changes after a tap, no `/api/radio/like` is sent, and `Add to Playlist`/`Remove from Playlist` are absent too.
  - Delete `album_add_tests` and `album_remove_tests` and their `SECTIONS` entries; in `isolation_tests` replace the "lvp_star toggles NetEase like" block with an assertion that tapping the star keeps the liked display/value and makes no `ne_like_toggle` or stock myfav call.
  - Assert the NetEase album page has no `Collect`/`Uncollect`/`Add to My Albums`/`Remove from My Albums` action text (existing helper can open an album page; source/asset text check is also acceptable).
  - Update every remaining NetEase test that opens the track sheet or reads sheet indices (`download_ui_tests`, `cache_tests`, `artist_ui_tests`, `charts_tests`, `search_tests`, `review_fix_tests`, `audit_fix_tests`, `audit2_fix_tests`, `upnext_tests`): remove Like/Collect/Add/Remove assertions and route handler branches for removed write endpoints, and use visible labels or the new Play/Queue/Download/local-Remove indices.

- [ ] **Step 2: Run the failing tests.**

Run: `make test TEST=netease/favorites_ui_tests,netease/isolation_tests`
Expected: FAIL on Like/album actions or star toggle side effects.

- [ ] **Step 3: Remove album and like write UI from `patch/nepage.c`.** Delete `np_add_album`, `np_remove_album`, album pending fields/branches, `np_is_addable_album_page`/`np_is_my_album_page`, row-sheet `NP_RM_LIKE` case and Like/Unlike rows, `np_toggle_like`, album add/remove card actions and their result handling. Keep read-only discovery of liked songs for stars and Favorites pruning; keep `np_row_liked`, `np_row_star_w`, `np_sync_likes`, `np_likes_step` and Favorites display.

- [ ] **Step 4: Make `lvp_star` read-only for NetEase.** In `patch/lvplay.c`, at the top of `lvp_star`, return immediately for `ne_rec_ours(rec)` (no `ne_like_toggle`, no state change, no toast); leave `lvp_fav` returning `ne_rec_liked(rec) != 0` and keep local/Subsonic behavior unchanged. Remove the album action-card slot/string/icon from `tools/pod_ui.py`, `tools/pod_i18n.py`, `tools/mod_icons.py` when no other caller uses it.

- [ ] **Step 5: Format and run focused tests.**

Run: `make format && make test TEST=netease/favorites_ui_tests,netease/favorites_queue_tests,netease/isolation_tests,netease/ui_tests,lvgl/np_touch_tests`
Expected: PASS; the read-only stars still render and no NetEase star tap mutates state.

- [ ] **Step 6: Commit.**

```bash
git add patch/nepage.c patch/lvplay.c tools/pod_ui.py tools/pod_i18n.py tools/mod_icons.py test/pod/netease.py
git commit -m "refactor(netease): remove album/like writes and make stars read-only"
```

### Task 3: Remove like-write state from `neplay`; keep read-only liked set and scrobble

**Files:**
- Modify: `patch/neplay.c`, `patch/neplay.h`
- Modify: `patch/nepage.c` (remove `ne_like_pending()` call in Favorites prune)
- Modify: `tools/pod.py` (remove `ne_like_toggle` from `NE_KEEP`)
- Modify: `test/pod/netease.py` (likes state/isolation/review tests)
- Test: `test/pod/netease.py`

**Interfaces:**
- Consumes: `NE_KIND_LIKES`, `ne_api_likes`, result processing, `ne_liked`, `ne_likes_ready`, `ne_likes_gen`, `ne_likes_need`, `ne_rec_liked`.
- Produces: no `ne_like_toggle`, `ne_like_pending`, `ne_like_quiet`, `ne_likes_forget`, optimistic like tables or rollback; scrobble remains (`NE_KIND_SCROBBLE`, `scrobble_tick`, `ne_api_scrobble`).

- [ ] **Step 1: Write the failing state/API test.** In `likes_state_tests`, assert `ne_like_toggle`, `ne_like_pending`, `ne_like_quiet` and `ne_likes_forget` are absent from the payload (`PSYMS`); keep the read-only fetch/retry/auth-reset checks and delete the optimistic/rollback cases. Keep tests that the fetch fills `ne_liked`/`ne_rec_liked`, retries/backs off, handles auth reset and leaves a stale fetch from overwriting newer state. Delete `ne_like_toggle` calls/stubs from `likes_state_tests`, `favorites_ui_tests`, `isolation_tests`, `review_fix_tests`, `audit_fix_tests` and `audit2_fix_tests`; keep scrobble assertions in `isolation_tests`/`api_tests`.

- [ ] **Step 2: Run the failing test.**

Run: `make test TEST=netease/likes_state_tests`
Expected: FAIL because `ne_like_toggle` is still exported/present.

- [ ] **Step 3: Simplify `patch/neplay.c`/`patch/neplay.h`.** Delete `ne_like_toggle`, `like_toggle_browse`, `ne_like_pending`, `ne_like_quiet`, `ne_likes_forget`, `like_quiet`, the `likes[]`/`blikes[]`/`browse[]` optimistic tables, `like_edit_seq` and pending-generation rollback branches. Keep `liked_set`, `like_key`/`like_set_*`, read-only `like_apply_locked` (or equivalent fetch application), `ne_liked`, `ne_likes_ready`, `ne_likes_gen`, `ne_likes_need`, `ne_rec_liked` (including `NE_LIKE_REC_ID` lookup) and all scrobble constants/fields/`scrobble_tick`/`ne_api_scrobble` calls. In `patch/nepage.c` simplify Favorites prune to wait only on `ne_likes_ready()`. Remove `ne_like_toggle` from `NE_KEEP` in `tools/pod.py`.

- [ ] **Step 4: Format and run focused tests.**

Run: `make format && make test TEST=netease/likes_api_tests,netease/likes_state_tests,netease/isolation_tests,netease/review_fix_tests,netease/favorites_ui_tests,netease/favorites_queue_tests`
Expected: PASS; scrobble assertions still pass.

- [ ] **Step 5: Commit.**

```bash
git add patch/neplay.c patch/neplay.h patch/nepage.c tools/pod.py test/pod/netease.py
git commit -m "refactor(netease): drop like writes and keep read-only likes"
```

### Task 4: Remove write API jobs, endpoints and parser helpers

**Files:**
- Modify: `patch/neapi.h`, `patch/neapi.c`
- Modify: `patch/neparse.h`, `patch/neparse.c`
- Modify: `tools/pod.py` (`NE_KEEP`)
- Modify: `test/pod/netease.py` (delete playlist API tests/removed parser assertions, add contract section)
- Test: `test/pod/netease.py`

**Interfaces:**
- Consumes: read job kinds and handlers (`NE_KIND_KEY`, `POLL`, `VERIFY`, `IMPORT`, `LOGOUT`, `ACCOUNT`, `ROWS`, `URLS`, `ACCOUNT_LOGIN`, `LYRIC`, `DL_URLS`, `LIKES`, `DETAIL`, `ALBUM_META`, `XLYRIC`, `SCROBBLE`).
- Produces: no collection-write kinds, handlers, public API functions, write-only job/result fields, helpers or endpoint literals; `/api/song/like/get` and `/api/feedback/weblog` remain.

- [ ] **Step 1: Write the failing contract test.** Add `readonly_contract_tests(ctx)` to `test/pod/netease.py` and `SECTIONS`: assert the write endpoints (`/api/radio/like`, `/api/album/sub`, `/api/album/unsub`, `/api/playlist/create`, `/api/playlist/delete`, `/api/playlist/update/`, `/api/playlist/desc/update`, `/api/playlist/tags/update`, `/api/playlist/subscribe`, `/api/playlist/unsubscribe`, `/api/playlist/order/update`, `/api/playlist/manipulate/tracks`) are absent from `patch/neapi.c`, that `/api/song/like/get` and `/api/feedback/weblog` remain, that the write API symbols (`ne_api_like`, `ne_api_album_sub`, `ne_api_album_unsub`, `ne_api_playlist_edit`, `ne_api_playlist_create`, `ne_api_playlist_delete`, `ne_api_playlist_meta`, `ne_api_playlist_sub`, `ne_api_playlist_order`, `ne_api_playlist_tracks_order`) are absent from `PSYMS`, and `ne_api_scrobble`/`ne_api_likes` are retained.

Delete `playlist_api_tests` and its `SECTIONS` entry; delete write-only cases from `api_tests` (like, album sub/unsub, playlist edit) while keeping likes/logout/scrobble/URLs; delete parser tests/assertions for `ne_parse_playlist_info`, `ne_playlist_info_free`, `ne_parse_playlist_create` and write fields in `parse_tests` while keeping row/id/likes/lyric/url/account parsers. Remove now-unused test route/answer branches for deleted write endpoints from the shared page/API fixtures (`_page_route` and helpers).

- [ ] **Step 2: Run the failing test.**

Run: `make test TEST=netease/readonly_contract_tests`
Expected: FAIL on the first write endpoint/symbol still present.

- [ ] **Step 3: Delete the API/parser write code.** In `patch/neapi.h`/`neapi.c` remove the write kinds, `NE_PL_META_*`, write-only job fields and `ne_result_t.id`/`pl` if unused, write runners/wrappers/execute cases, and endpoints listed in the spec; keep `NE_KIND_LIKES`, `NE_KIND_SCROBBLE`, all read runners and `ne_api_scrobble`/`ne_api_likes`. In `patch/neparse.h`/`neparse.c` remove `NE_ORDER_JSON_MAX`, `NE_DESC_MAX`, `NE_TAGS_MAX`, `ne_playlist_info_t` and its parser/free/create helpers if no read caller remains; keep `ne_parse_ids`, `ne_parse_rows*`, `ne_parse_likes` and all read parsers. Remove deleted symbols from `NE_KEEP` in `tools/pod.py`. Audit helper functions touched by the deleted code and delete only those with no remaining caller (spec lists the known write-only helpers).

- [ ] **Step 4: Format and run focused tests.**

Run: `make format && make test TEST=netease/readonly_contract_tests,netease/api_tests,netease/parse_tests,netease/likes_api_tests,netease/playlist_ui_asset_tests,i18n`
Expected: PASS. Fix any compile/test references to deleted fields/functions.

- [ ] **Step 5: Commit.**

```bash
git add patch/neapi.h patch/neapi.c patch/neparse.h patch/neparse.c tools/pod.py test/pod/netease.py
git commit -m "refactor(netease): remove collection-write API jobs and parsers"
```

### Task 5: Update docs and run the full branch verification

**Files:**
- Modify: `docs/modules/netease.md`
- Modify: `docs/architecture.md` (only if the NetEase row implies writes)
- Test: docs checks, targeted tests, full `make dev`

**Interfaces:**
- Consumes: final implemented read-only behavior.
- Produces: module docs describing present behavior (read-only collections, read-only liked state, retained sign-in/play reporting/local cache) with no playlist operations/write/scrobble-removal claims left.

- [ ] **Step 1: Update NetEase docs.** Remove "Playlist operations" and write/like-toggle descriptions from `docs/modules/netease.md`; describe read-only lists/albums/Favorites, read-only liked stars sourced from `/api/song/like/get`, no collection writes, retained auth, local cache/downloads/export and retained `/api/feedback/weblog` play reporting. Remove stale write fields/limits from "Limits and known limitations". Update the `docs/architecture.md` NetEase summary if needed. Check `docs/modules/neexport.md`, `streamtap.md`, `onlineart.md` and manual chapters for stale references to NetEase writes and update only real references.

- [ ] **Step 2: Run docs and test-suite checks.**

Run: `make test TEST=docs,i18n,assets,netease`
Expected: PASS with no missing links/anchors, translation keys, icon references or stack sections.

- [ ] **Step 3: Run the full branch check.** Run `make dev` from the `netease-read-only` worktree; if it is not the default output, run `make dev FRESH=1`. Expected: all tests pass, formatting/lint pass, package builds. Do not update goldens; leave them for integration.

- [ ] **Step 4: Commit docs and any remaining test fixes.**

```bash
git add docs/modules/netease.md docs/architecture.md test/pod/netease.py
git commit -m "docs(netease): document read-only collections and retained reporting"
```
