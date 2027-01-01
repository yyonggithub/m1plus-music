# NetEase Cloud Music LVGL UI Migration Design

## Intent

Bring every NetEase Cloud Music screen and shared playback surface into the current M1+ Music visual system by migrating the NetEase-owned AWTK UI to LVGL and the shared LVGL components. Remove the legacy NetEase-only AWTK windows and their parallel style constants, while preserving NetEase data, cache, playback, read-only collection and isolation contracts.

## Goals

- All NetEase browsing, search, selection, cached/download/export, sign-in/account and NetEase settings/quality/cache UI run as LVGL pages using shared `lvh_page`, `lvl_model`/`lvl_view`, `lvs_t`, `lvmenu`, `lvc_view`, `lvkb`, `lvu_put_rail` and theme tokens.
- Dark, Tinted, Light and accent changes use the same LVGL palette as the rest of M1+ Music, including live appearance changes and 44 px touch targets.
- Fix shared-surface defects found in the audit: NetEase cover/tone isolation in Now Playing, Look up Album/Artist routing, Light destructive-red contrast, read-only favourite messaging, and search/selection touch overlaps.
- Delete NetEase-only AWTK page assets/windows and UI branches after migration; no AWTK fallback behind an LVGL NetEase page.
- Keep NetEase collections read-only; keep NetEase/cache rows out of local library, history, queue persistence and stock fallbacks.
- Update tests, previews and module/user docs to describe the migrated present.

## Non-goals

- No new binary hooks, firmware addresses, stock widget renames/deletions, bootloader or recovery writes.
- No change to NetEase API request contracts, cache formats, download/export algorithms or playback queue data model beyond UI adapters and the cover/tone isolation fix.
- No migration of unrelated stock/AWTK pages or their shared components; shared helpers remain shared.
- No compatibility mode for old NetEase AWTK assets or old cache formats.

## Constraints

- Follow `AGENTS.md`: feature branch/worktree, no push/merge here, pinned binary edits, crash guard and kill switch intact, no global paint/main-loop widening.
- Two UIs only: stock pages and LVGL pages; a failed LVGL NetEase open returns failure/leaves the previous page, never opens an AWTK NetEase window.
- Stock side (`patch/*.c`) and LVGL side (`patch/lvgl/*.c`) keep separate headers; stock state stays in `.scratch`/page data, no LVGL headers on stock side and no stock headers in LVGL files.
- Use existing `lvu`/`lvl`/`lvc`/`lvm` style primitives; do not recreate NetEase-local colors, radii, glass rails, pill styles or light-mode logic.
- NetEase reads only: no playlist/album/like writes; no local history/listening/scrobble entries for NetEase tracks.
- Keep all UI work bounded and page-local; work/timers obey the existing foreground/dark lifecycle.

## Approaches considered

1. **Keep AWTK, patch colors only.** Smallest diff, but leaves duplicate seg/pill/glass/Light logic and permanent drift from the latest LVGL UI. Rejected.
2. **Keep AWTK, port every latest token/effect manually.** Fixes visual mismatches but maintains two UI implementations and repeats rail/glass/pair/red/theme behavior. Rejected.
3. **Migrate NetEase UI to LVGL/shared components (selected).** Removes legacy AWTK NetEase UI, inherits current M1+ Music styling and live palette behavior, and uses the existing page/list/menu/keyboard/card infrastructure. Larger change, but the only path that removes the duplicate style system rather than copying it.

## Architecture

### Stock-side/view split

- Add `patch/lvne.c` + `patch/lvne.h` as the NetEase page stock side. It owns page state, navigation stack, async API/cache/download/export work, selection and lookup orchestration, using existing `neapi`, `neaudio`, `necover`, `neplay`, `nedl`, `neexport`, `nelist`, `nequal` and `necode`. Public entry points used by playback/export/login (`nemusic_open`, `nemusic_active`, `nemusic_visible`, `nemusic_open_lookup`, `nemusic_export_changed` or renamed equivalents with all callers updated) move here.
- Add `patch/lvgl/lvne.c` as the view. Render with shared `lvl_model`/`lvl_view` for menus, lists, grids, paged rows and selection; shared `lvu_put_rail`/`lvu_put_rail_pill`/`lvu_put_rail_word` for category/filter rails; shared `lvmenu` card/sheet for row/popup/sort actions; shared `lvkb` embedded keyboard for search; shared `lvs_t`/cover helpers for tiles. Extend shared LVGL models only for missing reusable capabilities (for example up to four segmented labels and a wrapped filter rail), not with NetEase-only paint code.
- Add `patch/lvnelogin.c` + `patch/lvgl/lvnelogin.c` (or one `lvh_page` using `lvc_view`) for sign-in/account. QR bits come from `necode.c`; the view uses shared card/QR/note/pill primitives, keeping QR paper/modules raw for scanning while chrome follows Dark/Light. Login/logout/import state machines remain in the stock-side module.
- Add `patch/lvneset.c` for NetEase Settings/Audio Quality/Cache using `lvc_view` and a small internal 3-level card stack. Rows, values, notes, checks and destructive/accent semantics come from shared `lvcard`; no NetEase AWTK cards.
- Extend the shared LVGL folder picker (`patch/lvedit.c` `lvlupick`) with a destination mode that returns the chosen folder path (including empty/leaf folders) to `neexport`, then remove the AWTK move picker.

### Page behavior mapping

- **Root/account**: LVL_TITLE/rows with shared header pills; signed-out root exposes Scan/Import pills and Cached Songs; signed-in root exposes Recommendations, Charts, Artists, Search, Podcasts, My Music, Cached Songs, Downloads/Exporting states. Refresh/errors/loading use shared list statuses and empty states.
- **Browse lists/grids/artists**: LVL_GRID/LVL_ROWS/LVL_NAMES with shared scroll, covers, rail, pull-to-search and selection. Artist filters use the shared segmented rail/chip helper (glass rail, raised selected pill, text hierarchy, no divider, 44 px touch rows).
- **Search**: one page with embedded `lvkb`, four category labels in the shared segmented rail, query field/clear state from shared keyboard config, pagination/dedupe unchanged. No AWTK keyboard category mode.
- **Cached/Downloads/Selection/Export**: shared LVL_CARDS/rows with progress/pill/ring states, shared selection bar and marks; destination picker is the shared folder picker; export/move progress is a page state with shared pills/toasts and retry/cancel semantics.
- **Sign-in/account**: QR hero card, status/note area (wrapping, no 3-line clipping), primary/secondary action pills using shared card/lvcard styles and full-language fitting; account card with nickname ellipsis/fitting, VIP line and red Sign Out with Light-safe red.
- **NetEase settings/quality/cache**: shared settings card rows, checkmarks, notes and navigation; no custom AWTK loops.

### Shared playback and renderer fixes

- `patch/lvplay.c`: treat `ne_rec_ours(rec)` as a server/NetEase track in cover and tone paths; never take `lvt_cover`, local album cache fallback (`cc_album_key`/`cc_album_rep_key`) or local tone cache for NetEase. Use `ne_now_cover` / `GRID_PLACEHOLDER` and NetEase-scoped tone keys/cache. Look up Album/Artist always routes to `pm_goto`/`nemusic_open_lookup` for NetEase, never closes the current page.
- Make read-only favourite presentation consistent across Now Playing/Queue (shared helper/translated hint, no unreachable "Loading…" click path; Control Center's hidden star remains the shared server rule and is documented).
- Fix shared Light-mode issues that affect NetEase and other pages: `nerowmenu_make_bmp`/`fs_star_after` Light decoding/flip and cache invalidation; `az_make_disc` Light-neutral disc/text pairing; destructive red Light role (`lvu_pal.red` already uses Light/dark values; AWTK palette role must match so remaining shared AWTK surfaces and tests do not diverge); A-Z chevron/palette parity.
- Search/result touch hit boxes must not overlap: category rail and 44 px hit area separated from rows/action pills; clear button hit area kept inside the field or clear of Now Playing; action pills sized/spaced per shared rules.

### Removal and no-fallback policy

- After parity, stop emitting and delete NetEase AWTK assets `m1plus_nemusic`, `m1plus_nelogin`, `m1plus_neset`, `m1plus_netquality`, `m1plus_necache`, and the AWTK move picker if no other page uses it. Remove corresponding `nemusic`/`nelogin`/`neset`/`lupick` AWTK builders, NetEase-only AWTK keyboard categories (`keyboard_set_categories`, `kb_cats`, `KB_CAT_*`, `NP_SEARCH_*` old paint), and NetEase-only `nerowmenu`/`necompat` branches after checking callers. Shared components used by other pages stay.
- If LVGL cannot open a NetEase page, callers receive the existing failure result/toast and the previous window stays; never fall back to an AWTK NetEase window.
- Keep AWTK `m1plus_keyboard` for Tidal Search if it still has a caller, but remove NetEase category mode from it.

## Delivery order

1. Shared foundations and safety fixes: NetEase Now Playing cover/tone/lookup isolation, read-only hint, Light red/star/disc/chevron fixes, shared list/model extensions needed for 4-way segmented/filter rails.
2. Migrate browse/root/search/lists/grids/artists/cached/downloads/selection/export into LVGL `lvne`; add LVGL emulator tests for navigation, selection, paging, errors, Light/Dark/Accent.
3. Migrate sign-in/account, NetEase settings/quality/cache and move destination picker to LVGL/shared cards/picker; test long translations, QR, logout, cache/quality selection.
4. Remove legacy AWTK NetEase pages/assets/UI branches, update previews (`tools/preview/preview_netease.py` and related preview pages) and module/manual docs, run full `make dev` and produce package.

## Verification and acceptance

- New `test/pod/lvne.py` (plus updates to `lvgl.py`, `netease.py` non-UI parts, `neplay_audit.py`, `nepower.py`, `neexport.py`) verifies: page open/close, stack/back, API rows, search/keyboard categories, filters, grids/lists/covers, selection, download/export states, login/QR/import/logout, settings checks, fetch/lookup, Light/Dark/Tinted/Accent and touch hit separation.
- GitHub no-source: no duplicate NetEase AWTK page styles remain; build checks asset list and page registry.
- `make format`, `make test TEST=docs`, targeted NetEase/LVGL tests, then full `make dev` and package receipt.
- Device checks remain for real frame appearance, touch latency, panel timing, network cancel, cover decoding and TF-card behavior; emulator tests prove modeled state/layout only.

## Decided implementation choices

- **Navigation container:** NetEase browsing remains one LVGL `lvh_page` with an internal 8-level model stack (like the current page and other LVGL internal-stack pages), preserving Back, scroll, selection and in-page transitions. Look up Album/Artist opened from Now Playing/Queue uses this page and returns to Now Playing without closing it.
- **Preview pipeline:** retire the AWTK-asset-based `tools/preview/preview_netease.py` mockup; add real LVGL frames through `manual_frames`/`@live` shots for Dark and Light manual pages.
- **Read-only favourite star:** while likes are not ready, hide the star; once ready show the read-only liked/unliked state and a translated read-only hint on tap. Remove the unreachable Loading branch. Control Center keeps the shared server-track rule and hides the star (documented).
- **Shared model extensions:** append fields only to `lvl_model` (for four-way segmented labels and wrapped filter rails) so existing offsets and callers stay compatible.
- **Removal scan:** delete NetEase-only AWTK branches/assets after checking remaining shared callers; remove shared `nerowmenu`/`lupick` code only when the caller scan shows no other user.

## What is left to the implementation plan

- Exact task breakdown and per-task regression tests; `lvnelogin` may use `lvc_view` if dynamic QR/account content fits without new custom paint, otherwise a minimal dedicated LVGL view.
- Migration of non-UI NetEase tests and replacement of AWTK UI tests with LVGL page tests.
