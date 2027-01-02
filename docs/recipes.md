# Change recipes

Copy the precedent; read its doc.

## Where things live

| What | Where |
|---|---|
| Page registry: `Page`, `Row`, `PAGE_ORDER`, `*_PAGE_INDEX`, `ACT_*`, `*_ACTIONS`, `SETTING_FILES`, `INFO_*` | `tools/pod_pages.py` (+ `tools/ext_pages.py`) |
| Settings cards: generated table, values and taps, drawing | `POD_LVSET_PAGES` in `tools/pod.py`; `patch/lvset.c`; `patch/lvgl/lvcard.c` |
| Payload build: `SOURCES`, `FUNCTIONS`, `DATA`, `POD_<X>_PAGE` (`gen_stock_h`), `--undefined=`, hooks & `check_pins` (`patch_demo`), `hook_*` | `tools/pod.py` (+ `tools/ext_pod.py`) |
| Pinned sites and words (`<X>_SITE`, `<X>_PINS`) | `tools/pod_pins.py` |
| Crossfade decoder calls (`AO_SLOTS`, `UNINIT_CALLS`) | `patch/xfade.c`, `patch/xfsrc.c`, `tools/mod_player.py`; [Crossfade](modules/crossfade.md) |
| Translations (`_t`) | `tools/pod_i18n.py`; extension specs: `tools/ext_i18n.py` |
| Row icons | `tools/mod_icons.py` `CARD_GLYPHS` (+ `tools/ext_assets.py`); menus: [icons](modules/icons.md#menus) |
| Row dispatch (`acts.h` generated): `on_row`, `pod_switch`, `open_page`, `pod_open_*` | `patch/m1plus.c` |
| `*_FILE`, `pod_open_*` | `patch/home.h` |
| Payload entry points & hooks; stock offsets & constants | `patch/entries.h`; `patch/offsets.inc` |
| Settings Files, extension boundary | `patch/setfiles.c`, `patch/ext.h`/`ext.c`; [extension](modules/extension.md) |
| Emulator (`test/pod/harness.py`) | Guard `m.count()` and cost assertions with `if PERF`. Register subprocess tests in `SUBPROC_MODS` or `_needs_fork` in `tools/check.py`. |
| Cache | Use literal `sibling('module')`. Add host helpers to `_dev_test_keys` in `tools/check.py`. |
| Real frames of our pages (`SHOTS`, `@live`) | `tools/preview/manual_shots_*.py`, `manual_frames.py` (+ `tools/ext_preview.py`) |
| Hook inventory (numbered); stock addresses table | [payload](modules/payload.md) "Hook sites"; [addresses](modules/addresses.md) |
| Multi-select (`m1_sel_*`) | `patch/selmode.c`; [select mode](modules/selmode.md) |
| Which file draws which page | [LVGL pages](modules/lvgl.md#pages); lists [LVGL lists](modules/lvgl-lists.md) |

`uv run python -I tools/check.py --list` lists every test section.

## Switch row (a persisted on/off setting)

Precedent: Buttons & Power > swipe up to Home (`git show 97e39839`; skip its hooks).

1. `tools/pod_pages.py`: new `ACT_<X> = <next unused id above the maximum>`. Add it to
   `SWITCH_ACTIONS` and a `Row('<Label>', ACT_<X>)` to the page's `layout`. If persisted, append its
   file name to `SETTING_FILES`, then increase `INFO_DUR` and `INFO_SFOLD` by one. The id is written
   only here: `tools/pod.py` generates `acts.h`.
2. `patch/m1plus.c`: add `{ACT_<X>, <x>_setting, <x>_toggle}` to the `pod_switch` table.
3. `patch/home.h`: `<X>_FILE` (`/mnt/data/m1plus/<name>`; state about library items goes on the
   card in `/mnt/mmc/.m1plus/`), plus the setter and getter declarations. Implement them in the
   feature's `.c` file with `home_write_atomic` or `home_set_digit` (temp file, then rename).
4. `patch/setfiles.c`: add `{<X>_FILE, K_CHAR}` and bump the count in the comment.
5. `tools/pod_i18n.py`: `_t(...)` for the label and any note; `tools/mod_icons.py`: the row icon.
6. Tests: the feature's module test, `settings/pages_tests`, `i18n`.
7. Docs: [settings files](modules/settings-files.md), the module doc, the manual's chapter (`docs/manual/chapters/`).

## Value row and picker page

Precedent: Lyrics Text Size (`ACT_LYRSIZE`, `ACT_LYRSIZESET`).

- The value row's `ACT_` goes into `VALUE_ACTIONS`; the picker's rows use a second `ACT_..SET` in
  `CHECK_ACTIONS`. The picker is its own `Page`.
- `patch/m1plus.c`: add the pick definition that `pick_set_of` finds, and the value text.

## Settings page

`tools/pod.py` generates the table for `patch/lvset.c`.

1. `tools/pod_pages.py`:
   - `<X>_PAGE = Page('m1plus_<x>', 'm1plus_<x>_page', '<Title>', layout=[...])`.
   - Append `'m1plus_<x>'` to `PAGE_ORDER` to preserve page numbers.
   - `<X>_PAGE_INDEX = page_index('m1plus_<x>')` and the parent row `Row('<Title>', ACT_PAGE, <X>_PAGE_INDEX)`.
2. Add `'<X>'` to `gen_stock_h`'s macro tuple; external callers also add `pod_open_<x>` in
   `patch/m1plus.c` and `patch/home.h`.
3. New card type: class in `tools/pod_pages.py`, `LVP_*` branch in `tools/pod.py` (`POD_LVSET_PAGES`), item
   in `patch/lvset.c`, drawing in `patch/lvgl/lvcard.c`.
4. Register link icons in `tools/mod_icons.py` (`CARD_GLYPHS`), strings in `tools/pod_i18n.py` and
   untranslated terms in `SAME_AS_ENGLISH` (`test/pod/i18n.py`).
5. Update page keys in `test/pod/settings.py`. Run `lvset`, `settings/pages_tests`, `i18n`, `assets`.
6. Preview (below). Update the module doc, [settings](modules/settings.md) "Page tree" and the manual chapter.

## LVGL page

Precedents: `patch/lvalbums.c` for a list, `patch/lvstats.c` with `patch/lvgl/lvst.c` for an own view.

1. `patch/lv<x>.c` (stock: `lvh_page`, data, actions) and, unless a list, `patch/lvgl/lv<x>.c` (view);
   shared plain structs only ([LVGL pages](modules/lvgl.md#build)).
2. New `patch/*.c` files go in `SOURCES` in `tools/pod.py`; `patch/lvgl/*.c` are picked up.
3. An opener returning 0 or -1 in `patch/entries.h`; numbered pages get a line in `open_page`.
4. Tests: `test/pod/lv<x>.py` in Dark and Light. Docs: `docs/modules/<x>.md`, rows in
   [architecture](architecture.md) and [LVGL pages](modules/lvgl.md#pages).

## Looking at a page

Real frames from the built payload:

```sh
uv run python -I tools/preview/preview_manual.py --build latest --out out/preview NAME
```

`NAME` is a `SHOTS` entry in `tools/preview/manual_shots_*.py`; new shots live under `@live` there
(`manual_frames.settings` opens a Settings page by its key).

## Call-site hook (stock calls ours instead of a stock function)

Precedent: Volume page tap (`VOLUME_SITE`, hook 33). Read [safety](modules/safety.md): a boot site
needs bounded work and stock fallback.

1. `tools/pod_pins.py`: add `<X>_SITE = 0x...` and `<X>_PINS`: site word, delay slot, relied-on
   instructions and every called stock function's prologue as `(addr, word, reason)`. Read words with
   `uv run python -I tools/stock.py addr ADDR [LEN]` (`sym`, `callers`, `strings`).
2. `tools/pod.py`: `<X>_PINS` into `patch_demo`'s `check_pins(...)`; the `struct.pack_into(... jal(ps['<fn>'], <X>_SITE))`;
   the site into the hook-overlap tuple; `--undefined=<fn>` and `'hook_<x>'` in `main`'s manifest; stock
   symbols in `FUNCTIONS` and `DATA`.
3. `patch/entries.h`: declare the hook with a `payload hook N` comment. On any failure it calls
   the stock function it replaced.
4. Tests that list every hook: `test/demo_diff.py`, `test/pod/rows.py`, `test/pod/lyrics.py`, and the
   harness stub if the hook calls an unstubbed stock function.
5. Docs: a row in the [payload](modules/payload.md) "Hook sites" table (the next free number) and
   the [addresses](modules/addresses.md) row.

## New payload source file

1. Add `patch/<x>.c` to `SOURCES` in `tools/pod.py` (or `ext_pod.SOURCES` for an extension file) and
   declare its entry points in `patch/entries.h`.
2. Stock calls go through `FUNCTIONS` (it generates `stock.h`); grep it before adding one.

## Extension manifest entry

Fork-owned extensions register only in `tools/ext_*.py`: `ext_pod` (sources, keeps,
stock tables, libc, `STOCK_H`, `HOOKS`), `ext_pages` (actions/items/Extras/setting files), `ext_i18n` (specs),
`ext_assets` (glyphs/rows/select bar), `ext_preview` (shots), `ext_player` (hciplayer edits/libc/keeps/manifest).
Merge only through the seams in `pod.py`, `pod_pages.py`, `pod_i18n.py`, `mod_icons.py`, `mod_player.py`,
`manual_shots_system.py`; collisions fail; `tools/ext_manifest_tests.py` checks them. Read
[extension](modules/extension.md) before a capability: shared files include only `patch/ext.h` and call `ext_*`
(`patch/ext.c` keeps neutral defaults and provider dispatch); register page actions in `ext_pages` + `ext_open_row`,
setting files in `ext_pages.SETTING_FILES` + `ext_setting_file_path` (after `setfiles.c`'s table), and test-called
`ext_*` in `ext_pod.KEEP`; check `uv run python -I tools/ext_boundary.py --list`.

## Rootfs binary patch (`tools/mod_<x>.py`)

Precedent: `tools/mod_bluealsa.py` (hooks and C payload).

1. `tools/mod_<x>.py`: pin the stock input by SHA-256 and exact offsets/bytes/ELF fields, raise
   `ValueError` on mismatch, keep mode/mtime with `write_keep_mode`, leave kernel `xImage` untouched.
2. `tools/build.py`: append `('mod_<x>', [])` to `STEPS` (`added_rels` if adding files; `DEMO_STEPS` if it edits `demo`).
3. `test/pod/<x>.py`: stock pin, determinism, mode/mtime, bad-input refusals, ELF/disasm checks and
   Unicorn execution.
4. Docs: `docs/modules/<x>.md`, rows in [architecture](architecture.md) and [pipeline](modules/pipeline.md).

## New stock firmware version

1. Put the package in `firmware/`, pin its SHA-256 in `tools/build.py`, set `STOCK_VERSION`, unpack it,
   update the base steps and `DEMO_SHA` in `tools/mod_space.py`.
2. `tools/stockmap.py inventory`, `apply --write`, `verify`; `residual` lists the sites inside
   functions stock rewrote, which need reading.
3. The map cannot see: non-address literals (colours), stub asm, standalone words, test GOT offsets,
   `$gp` jump tables, old-sized fake memory images, machine-code blobs.
4. `hciplayer` (`mod_player.py` with `ext_player.py`; base against `.bss`) and `bluealsa`
   (`mod_bluealsa.py`) are separate: check hooks and pin every payload address.
5. Read stock's behaviour changes in the functions we call before trusting green tests, then `make dev`.

## Collateral to expect

- Route manual fullscreen opens through `lvh_open_fullscreen` even if the page exists.
- Use named `lvh_page` fields. Keep `park` read-only and save view state in `suspend` before `wake`.
- A new top-level icon PNG prefix goes into `NEW_IMAGES` in `test/pod/navbars.py`.
- A change to stock `ui/*.bin` changes `test/navbars-stock.sha256`; regenerate only if intended.
