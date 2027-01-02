# NetEase Upstream Isolation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement a task-by-task plan.

**Goal:** Move NetEase Cloud Music behind a small neutral extension boundary and fork-owned build/content manifests so
future upstream merges touch only a few stable seam lines and keep existing behaviour.

**Architecture:** Shared/upstream files call a fork-owned neutral `ext_*` API in `patch/ext.h`/`patch/ext.c`; NetEase
code, UI, hooks, strings, icons, pages, settings files and tests stay in existing/fork-owned files. Build/test tools
load fork-owned extension manifests through one narrow loader seam each. Generic shared
LVGL/network/JSON/palette additions stay neutral; pre-existing upstream online-art mentions of the NetEase service stay
untouched.

**Tech Stack:** MIPS C payload compiled by `tools/pod.py`; Python build/tools (`tools/pod*.py`, `check.py`, preview);
Unicorn emulator tests (`test/pod`); LVGL pages; `make test`, `make dev`, `make test TEST=docs`.

**Spec:** `docs/superpowers/specs/2027-01-02-netease-extension-seams-design.md`

## Global Constraints

- Follow `AGENTS.md`: work on branch/worktree; feature branch leaves `VERSION`, goldens and history unchanged; no new
  AWTK pages; pinned binary edits; stock fallback; crash guard/kill switch intact; no paint/main-loop widening; no new
  binary hooks beyond the existing NetEase hook.
- Preserve all user-visible behaviour, cache formats, API contracts, read-only collections, Dark/Light UI and existing
  NetEase hook 51.
- Shared/upstream files contain no fork-owned NetEase headers, symbols, branches, page/hook registrations or strings;
  only neutral `ext_*` capability calls and generic UI/network/JSON/palette additions remain.
- Do not touch unrelated fork changes (Folders expansion, zoneinfo/space, VERSION/releases, `mod_player` generic
  docstrings, etc.).
- Pre-existing upstream online-art/lyrics NetEase provider code (`pcnet.c`, `pcjson.c`, `lvonlineart.c`, its
  translations and tests) is upstream-owned and allowed.
- Each commit is a focused step; run targeted sections during work and `make dev PERF=1` once at branch completion.

## Review Focus

- Local/Subsonic/TIDAL records must behave identically through neutral extension defaults (source classification,
  favourite/covers/lyrics/lookup, boot work). Pinned with shared playback tests plus an explicit non-extension sentinel.
- Saved `/mnt/data/m1plus/home-menu` containing `'q'` (current NetEase saved character) must still select NetEase after
  its internal id moves; invalid/duplicate/off parsing and Extras order must stay unchanged.
- Boot ordering around crash guard/kill switch: early stream cleanup runs before guard marker logic, download restore
  only after marker is ready, kill switch still refuses NetEase boot work.
- NetEase read-only likes/cache-path isolation must still toast/no-op without writing local favourites/history/
  scrobble/queue persistence/online-art.
- Manifest collisions (action id, hook site, menu id/char) must fail the build; a new violation in a shared file must
  fail the boundary test.
- One 1200 ms read-only like-hint toast is accepted (Now Playing's prior duration; Queue previously used 1500 ms).

---

### Task 1: Boundary guard and temporary allow-list

**Files:**
- Create `tools/ext_boundary.py`, `tools/ext_allowlist.py` (temporary, removed in Task 6)
- Modify `test/tools.py` (one seam importing/calling `ext_boundary.tests()`)

**Interfaces:**
- `ext_boundary.SHARED_FILES`, `FORK_PATTERNS`, `violations(root='.')`, `tests()`. Scans shared `.c`/`.h`/`.py` and
  quoted fork UI keys in `.md`, excluding fork-owned paths; flags fork NetEase integration symbols/headers/strings and
  the five fork UI keys.
- `ext_allowlist.ALLOWED = {path: rationale}` temporarily suppresses paths during migration; `--list` prints them.

**Delivered:** `8c7ff7d7` (`Tools: add extension boundary guard`). Self-tests catch a synthetic shared-file NetEase
symbol and allow upstream `pcnet.c` online-art comments and `pod_i18n.py` `_t('NetEase', ...)`. The live tree starts
allow-listed per task; each later task removes its migrated paths. `patch/queuepage.c` was added to Task 4 after the
guard caught its provider include.

---

### Task 2: Build, content and test manifests with narrow loader seams

**Files:**
- Create `tools/ext_pod.py`, `tools/ext_pages.py`, `tools/ext_i18n.py`, `tools/ext_assets.py`, `tools/ext_preview.py`,
  `tools/ext_player.py`, `tools/ext_manifest_tests.py`
- Modify `tools/pod.py`, `tools/pod_pages.py`, `tools/pod_i18n.py`, `tools/mod_icons.py`, `tools/mod_player.py`,
  `tools/preview/manual_shots_system.py`; restore `tools/pod_pins.py` to upstream tag `1.15.0`
- Modify shared tests to derive extension expectations or move NetEase assertions to fork modules:
  `test/demo_diff.py`, `test/pod/rows.py`, `test/pod/lyrics.py`, `test/pod/harness.py`, `test/pod/menu.py`,
  `test/pod/i18n.py`, `test/pod/home.py`, `test/pod/playmore.py`, `test/pod/qsave.py`, `test/pod/nowplaying.py`,
  `test/pod/shared.py`, `test/pod/bkpage.py`
- Modify docs in the same commit: `docs/recipes.md`, `docs/modules/payload.md`, `docs/modules/i18n.md`,
  `docs/modules/neexport.md`; remove migrated paths from `tools/ext_allowlist.py`

**Interfaces:**
- `ext_pod`: `SOURCES`, `KEEP`, `FUNCTIONS`, `DATA`, `LIBC`, `STOCK_H`, `HOOKS` (key/addr/prologue/target/trampoline/
  resume), `gen_asm`, `install_hooks`, `pin_skipped`, `harness_handlers`, `manifest_hooks`.
- `ext_pages`: `ACTIONS`, `ITEMS`, `EXTRAS_ADDITIONS`, `SETTING_FILES`, `INFO_COUNTS`, `check()`.
- `ext_i18n`: `specs(_t)`; `ext_assets`: `CARD_GLYPHS`, `POD_ROWS`, `selbar_pieces`; `ext_preview`: `build(g)`;
  `ext_player`: `SOURCES`, `PINS`, `CALL_EDITS`, `LIBC`, `KEEP`, `check_stock`, `patch`, `include_manifest_symbol`,
  `manifest`.

- [ ] **Step 1: Write failing tool tests** in `tools/ext_manifest_tests.py` (duplicate action id rejection, NetEase
  sources/hook in `ext_pod`, upstream `pod_pins.py` byte-equality, merged menu/i18n) and wire into `test/tools.py`.
- [ ] **Step 2: Move registries into manifests** from `pod.py` (sources, keeps, stock tables, libc, hook install and
  manifest entry, row-edit exclusion), `pod_pages.py` (action, menu item, Extras, setting files and derived counts),
  `pod_i18n.py` (fork translations, leaving upstream `NetEase`), `mod_icons.py`, `manual_shots_system.py` and
  `mod_player.py` (streamtap additions). Restore `pod_pins.py`; extend hook prologue validation and pin skipping.
- [ ] **Step 3: Add one loader seam per upstream tool** in `pod.py`, `pod_pages.py`, `pod_i18n.py`, `mod_icons.py`,
  `mod_player.py`, `manual_shots_system.py`; tests read hook sites/symbols from `ext_pod`/manifest.
- [ ] **Step 4: Move shared-test NetEase expectations** to fork-owned test modules or derive them from the merged
  registry; keep upstream online-art provider tests.
- [ ] **Step 5: Run** `uv run python -I test/tools.py` and
  `make test TEST=tools,patch:netease/registry_tests,patch:lvne/preview_tests,patch:i18n,patch:assets,patch:streamtap/player_tests`.
- [ ] **Step 6: Update docs/recipes and commit** explicit paths.

**Delivered:** `fad0f7a0` (`Tools: load NetEase registries from extension manifests`), fixed by `e350f63d`
(`Fix: harden extension manifests and move NetEase test sections`). The fix added same-name upstream action collision
detection, removed NetEase wrappers/sections from shared test modules (`playmore.py`, `qsave.py`) and registered the
moved sections under `patch:netease`. Covered shared tests use the manifest seams; upstream `pod_pins.py` matches tag
`1.15.0`.

---

### Task 3: Stable extension menu IDs and saved-menu compatibility

**Files:**
- Modify `tools/ext_pages.py`, `tools/pod_pages.py`, `tools/pod.py`, `patch/menu.c`, `patch/lvedit.c`, `patch/lvhome.h`,
  `patch/m1plus.c` (menu word guard), `tools/ext_manifest_tests.py`
- Modify tests `test/pod/menu.py`, `test/pod/bkpage.py`, `test/pod/radio.py`, `test/pod/netease.py`
- Update `docs/modules/menu.md`, `docs/modules/settings-files.md`

**Interfaces:**
- `ext_pages.ITEMS` entries carry stable `id` and saved `char`; NetEase keeps fixed `id=63`, `char='q'` (build asserts
  ids in `0..63`, unique ids/chars, no upstream collision).
- `pod_pages.py` exposes merged `MENU_ITEMS`, `ITEM_BY_ID`, `ID_TO_CHAR`, `CHAR_TO_ID`, `MENU_ID_MAX=64`; parse/save
  translate through `CHAR_TO_ID`/`ID_TO_CHAR`; `MENU_FILE_MAX` stays `len(ITEMS)+3`.
- Generated `stock.h` symbols `POD_MENU_ITEMS`, `POD_MENU_ID_MAX`, `POD_MENU_ALL_IDS`, `POD_MENU_ID_CHARS`,
  `POD_MENU_CHAR_IDS`, `POD_MENU_WORDS`/`POD_MENU_ICONS` (padded, unused slots empty); `lvhome.h`/`m1plus.c` bounds
  -check ids and ignore gaps.
- `menu.c`/`lvedit.c`: off bitsets become 64-bit; enumeration uses `POD_MENU_ALL_IDS`; parser rejects unused ids;
  Settings stays non-off.

- [ ] **Step 1: Write failing tests** for id/char `63`/`q`, duplicate/upstream collisions, `parse_menu_full(b'q\n')`,
  `format_menu([63])`, longest saved file mapping upstream ids plus `63`, unused `POD_MENU_ID_CHARS[25] == 0` and
  `POD_MENU_CHAR_IDS[ord('q')] == 63`.
- [ ] **Step 2: Implement stable mapping** in `ext_pages`, `pod_pages`, generated tables, `menu.c`, `lvedit.c`,
  `m1plus.c`; preserve default menu and Extras order.
- [ ] **Step 3: Update tests and docs;** verify invalid/duplicate/off/Settings-never-off and old `'q'`/longest files.
- [ ] **Step 4: Run** `uv run python -I test/tools.py` and
  `make test TEST=tools,patch:menu,patch:bkpage,patch:radio,patch:netease/menu_integration_tests,patch:lvne/browse_tests`.
- [ ] **Step 5: Commit.**

**Delivered:** `b191dee4` (`Menu: give extension items stable ids and saved characters`). Saved `'q'` selects NetEase
without migration; extension menu items carry manifest-assigned ids/chars with build collision checks.

---

### Task 4: Neutral extension API and shared source/isolation/navigation seams

**Files:**
- Create `patch/ext.h`, `patch/ext.c` (add `ext.c` to `ext_pod.SOURCES` and test-callable `ext_*` to `ext_pod.KEEP`)
- Modify shared C: `patch/libsrc.c`, `sbsrc.c`, `recent.c`, `scrobble.c`, `qsave.c`, `onlineart.c`, `lvcc.c`,
  `nowplaying.c`, `lyrics.c`, `playmore.c`, `lvinfo.c`, `lvlyr.c`, `lvgl/lvlyr.c`, `lvhost.c`, `home.c`, `m1plus.c`,
  `lvedit.c`, `setfiles.c`, `queuepage.c`, `entries.h`, `home.h`, `lvpage.h`
- Move declarations/entry points: `patch/neplay.h` (`ne_start_playqueue`), `patch/lvne.h`/`lvneset.h`
  (`pod_open_nemusic`, `pod_open_neset`, `nemusic_*`), fork `patch/nequeue.h` if needed
- Update fork tests that stub `ne_*` symbols (`neplay_audit`, `netease`, `lvne`, `shared`, `qsave`, `playmore`,
  `nowplaying`, `lyrics`, `lvcc`, `lvinfo` sections)
- Update docs: `docs/modules/extension.md` (new), `docs/architecture.md` (module index), `docs/modules/netease.md`,
  `docs/modules/payload.md`, `docs/modules/lvgl.md`, `docs/modules/settings-files.md`, `docs/recipes.md`
- Empty Task 4 paths from `tools/ext_allowlist.py`

**Interfaces:** `patch/ext.h` defines the neutral capability groups:
- record/path identity (`ext_rec_owned`, `ext_path_owned`, `ext_rec_remote`, `ext_rec_server`);
- favourites/likes (`ext_rec_fav`, `ext_path_fav`, `ext_rec_fav_gen`, `ext_rec_likes_needed`, `ext_likes_sync`,
  `ext_likes_gen`, `ext_rec_likes_sync`, `ext_rec_fav_toggle`);
- covers/lookup/info (`ext_rec_cover`, `ext_rec_now_cover`, `ext_rec_thumb`, `ext_cover_gen`, `ext_rec_cover_ver`,
  `ext_rec_song_id`, `ext_rec_size`, `ext_rec_level`, `ext_level_label`, `ext_rec_info_ver`, `ext_rec_info_place`,
  `ext_rec_lookup`, `ext_rec_lookup_available`);
- lyrics (`EXT_LYRIC_NONE/LOADING/READY/FAILED`, `ext_lyric_state`, `ext_lyric_request`, `ext_lyric_retry`,
  `ext_lyric_resolve`);
- boot/playback lifecycle (`ext_boot_early`, `ext_boot_ready`, `ext_play_retime`);
- navigation/settings (`ext_open_row`, `ext_destination_closed`, `ext_setting_file_count`, `ext_setting_file_path`).

For non-extension inputs every query returns its neutral default (mostly `0`/`-2`/`-1`/no-op), preserving upstream
paths.

- [ ] **Step 1: Write failing tests** for neutral defaults, ordinary local/Subsonic/TIDAL behaviour, and boot order
  (`ext_boot_early` before guard marker, `ext_boot_ready` only in `hm_ready` after marker, kill switch/stock fallback).
- [ ] **Step 2: Implement `ext.h`/`ext.c`** delegating to existing NetEase modules; move provider declarations out of
  `entries.h`/`home.h`, definitions into provider files; route settings files through generic `setfiles.c` access.
- [ ] **Step 3: Replace shared call sites** in source/history/isolation/playback/navigation files with `ext_*`; remove
  provider includes/headers from shared files; keep `sbnet.h`/provider headers in fork files only.
- [ ] **Step 4: Update fork tests** to stub/query `ext_*` instead of direct `ne_*` where exercising shared seams.
- [ ] **Step 5: Update docs and allow-list** (`extension.md`, architecture index, recipes, NetEase/payload/lvgl/settings
  docs); remove migrated paths from `ext_allowlist.py`.
- [ ] **Step 6: Run** targeted tests and commit.

**Delivered:** `9cdbbd5d` (`Refactor: route shared source and navigation seams through extension API`). Neutral defaults
and staged boot ordering are pinned; `setfiles.c` appends extension files through `ext_setting_file_count/path` and
keeps Settings Files order/indices; no hot-path widening.

---

### Task 5: Shared playback UI and queue seam

**Files:**
- Modify `patch/lvplay.c`, `patch/lvqueue.c`, `patch/shuffle.c`
- Create `patch/nequeue.c`, `patch/nequeue.h` (`nequeue.c` in `ext_pod.SOURCES`); move NetEase queue helpers from
  `shuffle.c`
- Modify `patch/neplay.c`/`neplay.h`/`neexport.c` callers; rename queue jump refresh to neutral `queuepage_refresh`;
  remove NetEase queue declarations from `patch/home.h`
- Update tests `neplay_audit`, `netease`, `lvne`, `neexport`, `streamtap`, `lvgl`, `shuffle`, `queue`
- Update docs `netease.md`, `lvgl-player.md`, `queue.md`, `shuffle.md`, `extension.md`; empty `ext_allowlist.py`

**Interfaces:**
- `shuffle.c` keeps neutral queue primitives: existing `pod_queue_lock`/`pod_queue_unlock` plus
  `pod_queue_fix_after_replace`/`pod_queue_fix_after_remove` under the lock. NetEase-specific queue helpers live in
  `nequeue.c`/`nequeue.h` (fork-owned API called only by fork files/tests).
- `lvqueue.c`: neutral `queuepage_refresh`; likes tracking uses `ext_rec_likes_needed`, `ext_likes_sync`,
  `ext_likes_gen`, `ext_rec_fav`, `ext_rec_fav_toggle`, `ext_rec_remote`, `ext_rec_thumb`, `ext_rec_lookup_available`,
  `ext_path_owned`.
- `lvplay.c`: generic cover-cache fields (`ext_path`, `ext_gen`, `ext_ver`, `ext_ready`); uses neutral identity,
  favourites/likes, cover, lyric and lookup capabilities; no NetEase names/headers.

- [ ] **Step 1: Write failing tests** for read-only likes/cache-path isolation, queue sync/refresh, queue replace/remove
  invariants and source audit (no `ne_*`/provider headers in `lvplay.c`, `lvqueue.c`, `shuffle.c`).
- [ ] **Step 2: Move queue helpers** to `nequeue.c` over neutral primitives, preserving lock ordering, guards, preload
  cancellation, Shuffle order fix and `qsave_mark_dirty`.
- [ ] **Step 3: Refactor `lvplay.c` and `lvqueue.c`** onto `ext_*` and generic names, preserving cover caching,
  disabled actions, read-only toast, lookup and post-jump refresh.
- [ ] **Step 4: Verify boundary** with an empty allow-list.
- [ ] **Step 5: Run** `uv run python -I test/tools.py` and targeted playback/queue tests.
- [ ] **Step 6: Update docs and commit.**

**Delivered:** `427e0c2d` (`Refactor: isolate shared playback UI behind extension API`). NetEase queue replacement,
removal and record-id lookup moved to `patch/nequeue.c`; `queuepage_refresh` is the shared post-jump refresh; shared
playback/queue files use only `ext_*`; boundary allow-list emptied.

---

### Task 6: Final documentation, strict boundary and full verification

**Files:**
- Modify `docs/modules/extension.md`, `docs/modules/netease.md`, `docs/recipes.md`, `docs/modules/payload.md` (hook
  owner/description), `docs/modules/lvgl.md` (page ownership), `docs/modules/settings-files.md` if source/order notes
  changed; prune this plan under the 20,000-byte docs budget
- Modify `tools/ext_boundary.py`; delete the temporary `tools/ext_allowlist.py`
- No product code unless verification reveals a defect

- [ ] **Step 1: Tighten boundary check.** Remove the temporary allow-list and its CLI, require zero violations with no
  allow-list, and keep synthetic upstream online-art NetEase comment/key coverage.
- [ ] **Step 2: Update docs/recipes** for recurring steps: adding an extension capability, manifest registries, menu
  IDs/chars, hooks/settings files and tests. Name owners/symbols rather than constants/lists; keep the module index and
  user manual accurate.
- [ ] **Step 3: Run docs test.** `make test TEST=docs`; PASS budgets, links, anchors, module index and symbol names.
- [ ] **Step 4: Run full targeted regression set** for all changed shared/test/tool docs sections.
- [ ] **Step 5: Full build and perf/stress verification.** `make dev PERF=1`; full suite PASS, package verified,
  payload size/instruction budgets pass; report numbers and confirm no hot-path growth.
- [ ] **Step 6: Final commit/status check.** `git status --short` clean; `git log --oneline -10` focused;
  `VERSION`, `test/golden.sha256` and history unchanged. Commit `Docs: document extension boundary and verify isolation`.
