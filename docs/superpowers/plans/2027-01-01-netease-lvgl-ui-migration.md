# NetEase Cloud Music LVGL UI Migration Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Migrate every NetEase Cloud Music screen to LVGL/shared M1+ Music components, remove legacy NetEase-only AWTK UI, and fix shared theme/playback-surface defects found in the audit.

**Architecture:** Keep NetEase API/cache/playback modules as the data layer; one LVGL `lvh_page` with an internal 8-level stack drives all browsing/search/selection/download/export UI through `lvl_model`/`lvl_view`. Sign-in/account and NetEase settings/quality/cache use shared `lvc_view` cards; move destination uses the shared LVGL folder picker. Shared LVGL/AWTK fixes land first, then each screen switches atomically to LVGL and its legacy AWTK page/assets are removed (no AWTK fallback).

**Tech Stack:** C payload, LVGL v9.6.1 pages (`patch/lvgl/`), stock-side page modules (`patch/lv*.c`), Unicorn emulator tests (`test/pod/`), Python preview/asset builders (`tools/`), Markdown docs.

**Spec:** `docs/superpowers/specs/2027-01-01-netease-lvgl-ui-migration-design.md`

## Global Constraints

- Work on the feature branch/worktree; do not push or merge to `main`.
- Pin every binary edit; no new hooks, no stock widget renames/deletions.
- Keep NetEase collections read-only and isolated from local/Subsonic libraries, history and queue persistence.
- Keep crash guard and `/mnt/mmc/m1plus-off` kill switch; never write bootloader or recovery kernel.
- Two UIs only: stock pages and LVGL pages; failed LVGL NetEase open leaves the previous page, never opens AWTK NetEase UI.
- Stock and LVGL sides keep separate headers; no LVGL headers in stock-side files and no stock headers in LVGL files.
- Use shared `lvu`/`lvl`/`lvc`/`lvm` style primitives; no NetEase-local colors, glass rails or Light-mode logic.
- UI works in Dark, Light, Tinted and Accent; touch targets at least 44 px; user-visible text updates manual and translations.
- Each regression test fails before its fix and passes after.
- Use `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin` for builds/tests. Format C with `make format`; never `ruff format`.
- Stage explicit paths only and commit as `Area: subject` with `What:`/`Why:`/`How:` lines.

## Review Focus

- NetEase stream/cache covers must never use local album-art fallback or local same-name tone cache; Look up Album/Artist from Now Playing/Queue must route to NetEase lookup and preserve return state.
- Read-only star: hidden until likes ready, then liked/unliked read-only with a clear translated hint; Control Center keeps server-track hiding; Queue mixed long queue beyond 32 rows still syncs likes.
- Light/Tinted/Accent: destructive red, `...`/star bitmaps, A-Z active disc, grid/cover corners, filters/segments, cards and glass must match shared LVGL palette and survive live appearance changes.
- Search/filter/search-keyboard: shared glass rail, selected pill, text hierarchy, no hairline, 44 px touch rows, separated from list/action pills/Now Playing/clear hit boxes.
- Browse stack: one LVGL page internal 8-level stack, correct scroll/selection/Back/lookup return and async stale-result drops; no AWTK NetEase page remains.
- Long translations and empty/error/loading states fit without clipping or overlapping buttons/rows; QR stays scannable in both themes.

## Files

- Shared fixes: `patch/{lvplay.c,lvqueue.c,lvcc.c,palette.c,palette.h,nerowmenu.c,favset.c,necompat.c}`, `tools/{palette.py,pod_roles.py,pod_i18n.py}`.
- Shared LVGL model: `patch/{lvpage.h,lvgl/lvlist.c,lvgl/lvcore.c,lvgl/lvcore.h}`, `patch/{lvedit.c}`.
- NetEase UI: `patch/{lvne.c,lvne.h,lvnelogin.c,lvnelogin.h,lvneset.c}` and any minimal `patch/lvgl/lvne*.c` helper if a shared model field is insufficient.
- Legacy removal: `patch/{nepage.c,nepage.h,nelogin.c,nelogin.h,lupick.c,lupick.h,keyboard.c,keyboard.h}`, NetEase assets in `tools/{pod_ui.py,pod_pages.py}`, remove-only callers.
- Tests: `test/pod/{lvne.py,netease.py,neplay_audit.py,nepower.py,neexport.py,lvgl.py,keyboard.py,palette.py}` and previews under `tools/preview/`.
- Docs: `docs/modules/{netease,lvgl,search,rowmenu,keyboard,accent,theme}.md`, `docs/manual/chapters/09-streaming-and-online.md`.

---

### Task 1: Shared Playback UI, Read-only Star and Light Theme Fixes

**Files:** modify `patch/lvplay.c`, `patch/lvqueue.c`, `patch/lvcc.c`, `patch/nerowmenu.c`, `patch/favset.c`, `patch/necompat.c`, `patch/palette.c`, `patch/palette.h`, `tools/palette.py`, `tools/pod_roles.py`, `tools/pod_i18n.py`; tests `test/pod/neplay_audit.py`, `test/pod/palette.py`, `test/pod/netease.py`.

**Interfaces:** Consumes `ne_rec_ours`, `ne_cache_path_ours`, `ne_now_cover`, `ne_rec_liked`, `ne_likes_ready`, `ne_likes_gen`, `ne_likes_sync`, `pal_light`, `pal_map`, `ui_ink`. Produces `lvp_server()` recognizing NetEase stream records for cover/tone isolation; read-only hint translation key used by `lvp_star`/`lvk_fav_toggle`; Light destructive red mapping `#FF6B6B` → `#FF3B30` through palette; Light-safe `nerowmenu_make_bmp`/`fs_star_after`/A-Z disc/chevron rendering.

- [ ] **Step 1: Add failing shared tests**
  In `neplay_audit.py` / `netease.py` add tests: NetEase Now Playing does not take a local same-name album cover/tone and falls back to `GRID_PLACEHOLDER`/NetEase cover; Look up Album/Artist on NetEase calls NetEase lookup instead of closing Now Playing; unready NetEase star is hidden, ready star is liked/unliked read-only and tap shows the new read-only hint; mixed queue NetEase row beyond index 32 triggers likes sync. In `palette.py`/`netease.py` add Light tests for destructive red contrast/value, `rm_dots`/`sg_star` alpha/colour, A-Z selected disc/text contrast, and chevron mapping.
- [ ] **Step 2: Run tests to verify RED**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=neplay_audit,palette,netease/artist_ui_tests,netease/review_fix_tests,lvgl/np_way_tests`
  Expected: FAIL on local cover/tone reuse, streaming hint, missing Light palette mapping/star/disc/dots.
- [ ] **Step 3: Implement fixes**
  Route NetEase through server cover/tone paths (never `lvt_cover`/`lvt_home`/`cc_album_key`/`cc_album_rep_key`/local `lvh_tone` key for NetEase; use NetEase-scoped tone key or fresh cover tone). Guard `MORE_ALBUM` shortcut for NetEase. Make likes visibility/hint consistent across Now Playing/Queue and expand Queue sync scan to visible rows/all rows. Add read-only hint translation all languages. Fix `nerowmenu_make_bmp` to mirror `rowmenu_make_bmp` Light flip/box=3 and invalidate cached star/dots on look change; map `az_make_disc`/chevron through palette; map destructive red in Light in `pal_map` and `tools/palette.py`.
- [ ] **Step 4: Verify GREEN**
  Same focused command plus `test/pod/lvgl.py` relevant sections; PASS.
- [ ] **Step 5: Commit**
  `git add` only the Task 1 files; commit `NetEase: isolate playback covers and fix Light theme roles`.

### Task 2: Shared LVGL Model Extensions for Rails, Filters and Badges

**Files:** `patch/lvpage.h`, `patch/lvgl/lvlist.c`, `patch/lvgl/lvcore.c`, `patch/lvgl/lvcore.h`, `test/pod/lvgl.py`.

**Interfaces:** Append to `lvl_item`: `const char *badge[2]` (beside title/sub). Append to `lvl_model`: `const char *const *seg_labels; int seg_count; const lvl_filter_row *filters; int filter_count;` with `typedef struct { const char *text; short id; unsigned char selected; } lvl_chip; typedef struct { const lvl_chip *chips; int count; } lvl_filter_row;`. Define `LVL_FILTER` as a generic action (NetEase own actions start after it). `LVL_SEG` arg extends to 0..3. Existing `seg[2]` callers keep working (both paths render via `lvu_put_rail`/`lvu_put_rail_pill`/`lvu_put_rail_word`).

- [ ] **Step 1: Add failing LVGL tests**
  Add `test/pod/lvgl.py` assertions for 4-label segmented rail hit/action and glass/pill/text in Dark/Light, wrapped filter rows with 44 px hit rows and chip-id action, badge strings on rows, and no style mutation/regression for existing 2-segment pages.
- [ ] **Step 2: Run RED**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=lvgl/np_way_tests,lvgl/page_tests,lvsearch`
  Expected: FAIL until appended fields/actions are handled.
- [ ] **Step 3: Implement**
  Add fields/structs/actions, render new seg/filter rails through shared `lvu_put_rail*`, route taps by chip id; draw `badge[2]` in shared row layout without shifting existing offsets; keep existing fields appended-only.
- [ ] **Step 4: Verify GREEN**
  Same command plus `test/pod/lvgl.py` page/list sections; PASS.
- [ ] **Step 5: Commit**
  `NetEase: extend shared LVGL list rails and badges`.

### Task 3: Migrate NetEase Browse/Search/Selection/Download/Export to LVGL

**Files:** create `patch/lvne.c`, `patch/lvne.h` (and `patch/lvgl/lvne.c` only if a shared model field cannot express a required state); delete/replace `patch/nepage.c`/`.h` after callers move; modify `patch/{neplay.c,nedl.c,neexport.c,lvonlineart.c,playmore.c}` callers, `tools/{pod_ui.py,pod_pages.py,pod.py}`, `test/pod/lvne.py`, `test/pod/{netease.py,neexport.py,neplay_audit.py,nepower.py}`.

**Interfaces:** Preserve public entry points used by callers: `int nemusic_open(void); int nemusic_active(void); int nemusic_visible(void); int nemusic_open_lookup(const char *song_id, int artist, const char *fallback_title); void nemusic_export_changed(void);` implemented in `patch/lvne.c` via one `lvh_page`/`.view=&lvl_view` and internal 8-frame stack. Produces no AWTK `m1plus_nemusic` window/asset; failed LVGL open returns failure without fallback.

- [ ] **Step 1: Add failing LVGL page tests**
  Create `test/pod/lvne.py` with an LVGL page machine and sections covering: root signed-out/signed-in, account/refresh errors/loading/empty, Recommendations/Charts/Artists/My Music/Podcasts/Charts lists and grids, Back/scroll/stack cap, paging/footer/error retry, search with embedded `lvkb`/4-category rail/paging/cache, artist wrapped filters + 44 px hits, Cached Songs grouping/sort/selection, Downloads rows/pause/resume/cancel/progress, selection bar/select-all/stable keys, Move-to-Folder trigger and export modal/progress/retry/cancel, lookup from Now Playing/Queue, Light/Dark/Tinted/Accent geometry and cover corners, and absence of `m1plus_nemusic` AWTK asset. Keep non-UI API/cache tests in `netease.py` where they are.
- [ ] **Step 2: Run RED**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=lvne`
  Expected: FAIL because `lvne` modules/tests and LVGL page symbols do not exist.
- [ ] **Step 3: Implement stock-side `lvne` page and model adapters**
  Move view-neutral state/actions from `nepage.c` into `lvne.c`; build `lvl_model`/`lvl_item` per current frame, using `seg_labels`/filters/kb/modal/empty_box/select/bar/menus from Tasks 1-2; drive async API/cache/download/export via `work` and `lvh` front/dark/park/suspend/wake; keep read-only/search/page cache/selection semantics; call existing `neapi/neaudio/necover/neplay/nedl/neexport/nelist/nequal`.
- [ ] **Step 4: Switch callers and remove AWTK browse page**
  Update `neplay.c`/`nedl.c`/`neexport.c`/lookup callers to `lvne` symbols; remove `nepage.c/.h` and `m1plus_nemusic` asset/emit entries; update NetEase-only AWTK tests to new `lvne.py` and remove dead AWTK-specific helper branches only after caller scan.
- [ ] **Step 5: Verify GREEN**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=lvne,netease,neplay_audit,nepower,neexport`
  PASS (excluding tests explicitly removed with AWTK UI).
- [ ] **Step 6: Commit**
  Commit `NetEase: migrate browse UI to LVGL`.

### Task 4: Migrate Sign-in/Account to LVGL Cards

**Files:** create `patch/lvnelogin.c`/`.h` (and minimal `patch/lvgl/lvnelogin.c` if needed); modify `patch/nelogin.c`/`.h` to remove AWTK UI while preserving API/state or replace with `lvnelogin`; modify `tools/{pod_ui.py,pod_pages.py,pod.py}`, `test/pod/lvne.py`, `test/pod/{netease.py,neplay_audit.py}`.

**Interfaces:** Keep `int nelogin_open(void); int nelogin_open_import(void); int nelogin_state(void); void nelogin_export_changed(void);` callable from NetEase page/account root. Use `lvc_view`/shared card rows/QR hero/notes/pills; remove `m1plus_nelogin` asset/window and AWTK widget code. QR raw white/black modules remain scannable while card/chrome follow Light/Dark.

- [ ] **Step 1: Add failing tests**
  In `lvne.py` login/account section: signed-out QR states/loading/expired/scanned/blocked/import/error, signed-in account/logout confirmation/retry/cleanup failure, long translated action labels fit, 3-line blocked/import note fits, QR visible/valid both themes, logout cancels export/stops playback/durably clears downloads, and `m1plus_nelogin` asset absent.
- [ ] **Step 2: Run RED**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=lvne/login_tests,netease/login_tests`
  Expected: FAIL until LVGL login exists and AWTK asset is removed.
- [ ] **Step 3: Implement**
  Build `lvnelogin` page with `lvc_view` model/state machine; draw QR from `necode.c` via shared QR/card painter (raw QR matrix only); lay out status/note/pills using shared card geometry with wrapping and fit; keep login/import/logout/poll/timeout/export callback semantics and devices cookies.
- [ ] **Step 4: Verify GREEN**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=lvne,netease/login_tests,netease/login_ui_tests,neplay_audit`
  PASS.
- [ ] **Step 5: Commit**
  Commit `NetEase: migrate sign-in and account UI to LVGL`.

### Task 5: Migrate NetEase Settings/Quality/Cache and Move Picker

**Files:** create `patch/lvneset.c`/`.h`; modify `patch/lvne.c`, `patch/necompat.c` (remove NetEase AWTK cards branches if unused), `patch/nequal.c`, `patch/neaudio.c`, `patch/lvedit.c`/`lupick.*` (shared LVGL picker destination mode), `tools/{pod_ui.py,pod_pages.py,pod.py}`, `test/pod/lvne.py`, `test/pod/{neexport.py,netease.py}`.

**Interfaces:** `int lvneset_open(int page)` (0 NetEase Settings, 1 Audio Quality, 2 Cache) via `lvc_view` internal stack; keep `ne_quality_get/set`, `ne_cache_mode/set`, cache usage strings. Extend shared LVGL folder picker with `int lvlupick_open_destination(void (*chosen)(const char *path), const char *start)` or equivalent path callback returning current folder including empty/leaf; `neexport` arms target from callback. Remove `lupick_open_move` AWTK path and its asset.

- [ ] **Step 1: Add failing tests**
  `lvne.py` settings/quality/cache: rows/navigation/values/checks/notes/usage/free/refresh/light/dark; `neexport.py`: Move to Folder opens shared LVGL destination picker, enters/selects empty/leaf folder, arms export, cancel/back behavior; assert `m1plus_neset`, `m1plus_netquality`, `m1plus_necache`, `m1plus_lupick` not emitted.
- [ ] **Step 2: Run RED**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=lvne/settings_tests,neexport/move_picker_tests,neexport/ui_flow_tests`
  Expected: FAIL.
- [ ] **Step 3: Implement**
  Implement `lvneset` with `lvc_view` stack for Settings/Quality/Cache; replace `ne_cards_open` calls; extend `lvlupick` destination mode + move export path; update callers and remove legacy AWTK assets/paint code/card helpers after caller scan.
- [ ] **Step 4: Verify GREEN**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=lvne,neexport,netease/audit_fix_tests`
  PASS.
- [ ] **Step 5: Commit**
  Commit `NetEase: migrate settings and move picker to LVGL`.

### Task 6: Remove Legacy AWTK NetEase UI, Categories and Update Previews

**Files:** `patch/keyboard.c`, `patch/keyboard.h`, `tools/{pod_ui.py,pod_keyboard.py,pod_ui.py,pod.py}`, `patch/{lupick.c,lupick.h,necompat.c,nerowmenu.c}` (delete NetEase-only branches/files only after caller scan), `tools/preview/preview.py`, `tools/preview/preview_netease.py` retire, `tools/preview/manual_shots_*.py`, `test/pod/{keyboard.py,netease.py,neexport.py,lvgl.py}`.

**Interfaces:** Remove `keyboard_set_categories`/`kb_cats`/`KB_CAT_*` NetEase AWTK keyboard mode and its asset/tests; keep `m1plus_keyboard`/AWTK keyboard for Tidal if still used. Delete NetEase AWTK assets and dead helpers; retire AWTK mockup `preview_netease.py`; add `@live`/`manual_frames` shots for NetEase LVGL pages in Dark and Light and remove preview.py's old asset guard call. No dead NetEase UI symbols or unused assets remain.

- [ ] **Step 1: Caller scan and deletion list**
  List files/symbols with zero callers (`lupick*`, NetEase-only `nerowmenu`/`necompat` card/keyboard category paths, `m1plus_*` NetEase assets, old tests/previews); check `AGENTS.md` deletion rule.
- [ ] **Step 2: Add/update tests**
  Remove/replace old AWTK asset/UI assertions with LVGL preview/live-frame tests and assertions that removed NetEase assets/symbols are absent; update keyboard asset tests for surviving keyboard; update preview/manual checks.
- [ ] **Step 3: Run RED where applicable**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=keyboard,lvne,docs`
  Expected: new absence/live-shot assertions fail until cleanup.
- [ ] **Step 4: Implement cleanup and previews**
  Remove NetEase-only AWTK UI code/assets/translations not used; keep shared helpers with surviving callers; update preview_manual/manual shots for NetEase LVGL Dark/Light; update tests.
- [ ] **Step 5: Verify GREEN**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=keyboard,lvne,lvgl,neexport,netease,docs`
  PASS.
- [ ] **Step 6: Commit**
  Commit `NetEase: remove legacy AWTK UI and refresh previews`.

### Task 7: Documentation, Manual and Full Verification

**Files:** `docs/modules/{netease,lvgl,search,rowmenu,keyboard,accent,theme}.md`, `docs/manual/chapters/09-streaming-and-online.md`, `docs/manual/README.md` if screenshots/shot names change, `work` build receipt only.

**Interfaces:** Documentation describes LVGL NetEase pages, shared components, Light/Dark/Tinted/Accent, preview shots and device limits; no stale AWTK page/`preview_netease` references.

- [ ] **Step 1: Update module docs/user manual**
  Describe migrated page stack, LVGL shared rail/cards/picker/keyboard, read-only star hint, cover/tone isolation, removed AWTK pages and device verification limits. Update manual chapter 09 and screenshot references for new `@live` NetEase Dark/Light frames.
- [ ] **Step 2: Verify docs/previews**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make format && LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=docs`
  PASS; run preview generation/check if available.
- [ ] **Step 3: Full suite and package**
  `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make dev` — all tests pass, no crashes, package produced. Record actual path and SHA-256 from output.
- [ ] **Step 4: Commit**
  Commit docs/tests/final changes with exact committed paths; leave branch unmerged unless the user chooses integration.

## Self-review

- **Spec coverage:** Tasks 1-2 cover shared playback/light/model fixes; Task 3 covers LVGL NetEase browse/search/selection/download/export + legacy browse removal; Task 4 sign-in/account; Task 5 settings/quality/cache/move picker; Task 6 legacy AWTK cleanup/keyboard categories/previews; Task 7 docs/manual/full verification.
- **Step scan:** Every task starts with failing tests or absence/live-shot assertions, implements the named behavior, runs focused GREEN and commits explicit paths.
- **Type consistency:** `nemusic_*`/`nelogin_*` public entry points preserved; appended `lvl_model`/`lvl_item` fields are offset-safe; `LVL_FILTER` is generic action and NetEase own actions start after it; `lvlupick_open_destination` callback supplies export target path.
- **Device gaps:** Emulator proves modeled layout/state only; device checks remain for real frame appearance, touch latency, QR scan, panel timing, weak-Wi-Fi cancel and TF-card behavior.
