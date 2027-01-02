# NetEase upstream isolation design

## Intent

Refactor NetEase Cloud Music so that the source files shared with upstream contain only a small, stable, generic extension boundary. NetEase code, UI, registries, assets, hooks, translations and tests stay in fork-owned files. The purpose is to lower the amount of manual work needed when merging a new upstream release, not to change NetEase behaviour or to create a general plugin framework.

## Goals

- Keep every NetEase source, header, asset, string, page/action registration, build manifest, hook pin, preview and test in files that upstream does not own, or behind one generic extension API in shared files.
- Shared/upstream files never include NetEase headers, name NetEase symbols or contain NetEase-only branches. They call the neutral extension interface, which returns "not an extension record/no extension handling" for ordinary local, Subsonic and TIDAL items.
- The build, test and documentation tooling reads fork-owned extension manifests through narrow seams instead of carrying NetEase-specific entries inline in `tools/pod.py`, page/i18n/icon tables and test allow-lists.
- Preserve current NetEase functionality: browsing, read-only collections, playback and URL keep-alive, cache/download/export, lyrics, sign-in/settings, cache formats, queue isolation, history isolation and the While Playing stream tap.
- Preserve all safety rules: pinned stock edits and hooks, stock fallback, crash guard, kill switch, paint/main-loop scope, UI Dark/Light rules and no new binary hooks.
- Keep runtime cost to a few branches/direct calls on UI and playback-decision paths. No extra work in `hciplayer`, per-sample audio, per-pixel paint loops or boot beyond current NetEase boot work.

## Non-goals

- No user-visible feature, wording, layout, cache format, API contract or playback behaviour change.
- No new stock binary hooks, addresses or firmware edits; NetEase's existing hook stays as it is.
- No refactor of unrelated fork features (for example the Folders selection expansion) or generic shared improvements whose value is not NetEase-specific.
- No AWTK pages, no LVGL engine rewrite, no replacement of shared LVGL widgets with NetEase copies.
- No dynamic plugin loader, heap-allocated registries or general-purpose source framework.
- No changes to `VERSION`, goldens or history on this feature branch.

## Anti-goals

- Copying shared functions (Now Playing, queue, list widgets, LVGL pages) into fork-owned files just to avoid a seam. Whole-function copies enlarge the payload, drift silently from upstream fixes and are harder to test.
- Runtime binary patching or call-site hooks inside our own payload to intercept shared logic. That turns source-level conflicts into address/instruction conflicts and weakens stock-fallback safety.
- Adding NetEase conditionals to shared hot paths or widening the main-loop/paint scope.
- Making the extension API mirror every NetEase quirk one-for-one. Capabilities are described in shared-domain terms; NetEase-specific policy stays in the NetEase provider.

## Constraints

- Follow `AGENTS.md`: branch in a worktree, pinned binary edits, stock fallback, no new AWTK pages, Dark/Light parity, device settings in `/mnt/data/m1plus/`, card state in `/mnt/mmc/.m1plus/`, no compatibility flags, no history/credits in comments.
- Shared files keep their upstream ownership and style. The extension boundary is a new fork-owned header and source; new fork registrations belong in manifest files, not in upstream runtimes.
- NetEase records and cache paths keep their current isolation: positive record IDs, cache-path test, read-only likes, no local library/history/scrobble/listening entries, no queue persistence as local rows.
- The existing LVGL capabilities added for NetEase (multi-label segmented rail, wrapped filter rows, row badges, footer retry, plain pills, folder-picker destination mode) are generic shared UI features. They stay in the shared LVGL layer with neutral names because NetEase uses the shared renderer; they must contain no NetEase identifiers, headers, strings or policy.
- Generic network/JSON/palette improvements that benefit every source (shared curl handle pool, write-space error mapping, escaped-newline JSON strings, Light destructive red) stay shared. Only NetEase-specific uses move behind the boundary.
- Behaviour and public interfaces documented in module docs stay correct; module docs describe the present after the refactor.

## Approaches considered

1. **Small stable extension seams in shared files (selected).** Add one fork-owned neutral extension layer. Shared files call capability functions when deciding whether a record/path is extension-owned, how to show its cover/lyrics/info/favourite state, how to route lookup or queue actions, and boot/tick/wake hooks. NetEase implements those capabilities. Build/test/page/i18n/icon/hook entries come from fork-owned manifests read through narrow tool seams.
2. **Zero edits to shared files through build-time wrapping/link substitution or runtime binary hooks.** Runtime is near-zero for link wrappers and small for binary hooks, but replacing whole shared functions duplicates large upstream functions, increases payload/rootfs/i-cache use and drifts from upstream fixes; binary hooks need resolvable sites that change with our code, add trampoline/register constraints and conflict with the safety/fallback rules. Rejected.
3. **Keep direct NetEase checks but move whole shared files into fork copies.** Avoids merge conflicts by abandoning upstream updates for those files, which is the opposite of the maintenance goal. Rejected.

## Architecture

### Extension boundary

- Add a fork-owned neutral header (for example `patch/ext.h`) and implementation (`patch/ext*.c`) that define the contract shared code uses. The contract is grouped by shared concern:
  - **Record and path identity**: is this record/handle/path owned by an extension source; should it be treated as a server stream or read-only row; is local history/scrobble/queue-persistence/online-art allowed?
  - **Playback presentation**: favourite/like state and generation, cover/thumbnail resolution and cover cache generation, destination info/place text, lyric state/request/retry, Now Playing sheet availability and action routing.
  - **Playback lifecycle**: staged boot, retime/tick, stop/source-change/resume hooks, queue row helper actions and post-jump refresh. Boot keeps the current ordering: an early stage runs before the crash-guard/marker logic (stream-tap and partial-stream cleanup), and a ready stage runs after the Home marker is valid (download queue restore/resume).
  - **Navigation and source dispatch**: extension-owned menu/page actions, "look up album/artist" routing, standalone Now Playing participation and extension page open helpers.
- Shared files include only the neutral header and make one generic call where they currently test NetEase state. The extension implementation owns all NetEase policy and calls the existing `ne*`/`lvne*` modules. Provider dispatch is compiled in statically, with no heap or runtime plugin discovery; neutral defaults preserve stock/Subsonic/TIDAL behaviour when no extension owns the item.
- Where current shared code has a large NetEase-only block, move the block into the extension/NetEase module and let the shared call site keep one decision/branch. Examples are the Now Playing NetEase cover cache, Info rows, lyric status wording, lookup actions and boot/tick retimes. Do not copy a whole shared function.
- All NetEase declarations currently added to upstream headers (`entries.h`, `home.h`, and similar) move to fork-owned headers or the neutral extension header when shared callers need them. Upstream files must not declare NetEase-specific functions.

### Shared UI capabilities

The shared LVGL list/card/picker capabilities used by the NetEase pages stay in their shared files as generic model/API additions with neutral names. NetEase views stay in `patch/lvne*.c` / `patch/lvgl/*`. NetEase-specific wording, status values, cover/tone policy and row data are produced by the NetEase provider behind the extension boundary. Shared UI files must not know NetEase state enums, headers or records.

### Queue and history seams

The NetEase queue path replacement/removal helpers and NetEase jump refresh currently placed in shared queue/source code move behind the extension boundary or into a fork-owned queue adapter over generic shared queue operations. Shared source classification, history/scrobble exclusion and resume rules call the neutral identity/policy capability instead of naming NetEase paths. Queue persistence still refuses extension cache paths as local rows.

### Build, test and content manifests

- Add fork-owned extension manifest modules next to the build tools (for example `tools/ext_pod.py`, `tools/ext_pages.py`, `tools/ext_i18n.py`, `tools/ext_assets.py`) containing NetEase sources, linker-keep roots, stock functions/data, the NetEase hook pin/install description, page/action/row identities, strings, icons/assets and preview/test registrations.
- Each upstream-owned tool receives one small documented loader seam that merges extension manifests and fails on collisions (for example an action ID taken by upstream or a duplicate hook site). After that seam exists, adding or changing a NetEase registration changes only fork-owned manifest files.
- Extension actions use a reserved/stable ID range with a build-time collision check, or manifest-assigned IDs recorded in the manifest; shared menu/page bounds derive from the generated registry rather than hardcoding the fork's extra item count.
- Extension menu items also get a stable manifest-assigned item ID and saved character independent of upstream's append sequence, because `/mnt/data/m1plus/home-menu` persists item IDs as characters. Shared menu code derives the id/character mapping and bounds from the merged registry (widening the internal bit set if needed), and the build fails on an ID/character collision. If the current released NetEase menu character changes to a reserved ID, the loader also reads the last released mapping for a temporary period per the settings-format rule in `AGENTS.md`, marked for removal.
- NetEase-only tests live in existing/new fork-owned test modules. Shared tests keep only manifest-derived expectations (for example counts, menu IDs, page rows and i18n presence) through the same loader seams; NetEase assertions, harness stubs and allow-list entries move to fork-owned test modules/manifests.
- Tool seams are limited to loaders/merges. No NetEase constants, strings, paths or source names appear inline in an upstream-owned tool.

### Documentation and invariants

- Add an architecture/module document for the extension boundary owned by the boundary: what shared files may call, what stays in extension manifests, and how to add a capability or extension entry. Update [recipes](../../recipes.md) with the recurring steps and update the NetEase/LVGL/payload docs where ownership or registration moves.
- Add a build/test boundary check that fails when a shared/upstream-owned source, tool or test contains direct fork-owned NetEase integration identifiers/headers/registrations outside the neutral extension implementation and manifest loaders, or lists are missing the manifest loader. The check targets fork symbols/headers/pages/hooks/strings, not pre-existing upstream online-art/lyrics provider mentions of the NetEase service in files such as `pcnet.c`, `pcjson.c`, `lvonlineart.c` and their translations/tests; those are upstream-owned generic provider code and stay out of scope. The check is the regression test for this refactor.

## Runtime impact

- Shared decisions become one direct call (or a branch plus direct call) into the extension layer instead of a direct `ne_*` call. On MIPS this is a few instructions; the functions run from UI timers/taps, Now Playing's existing poll, queue/info/lyrics rendering and source selection, not from audio decoding, per-sample processing or per-pixel loops.
- No dynamic allocation, threads, timers or locks are added. Static provider state adds only a few words to the payload; NetEase's workers, caches, URLs and hook 51 remain unchanged.
- Neutral default branches preserve current fast paths for local, Subsonic and TIDAL tracks (same early exits). Boot work remains the existing bounded NetEase boot calls behind one extension boot call.

## Merge workflow after the refactor

Routine upstream update: merge the tag, resolve only conflicts touching the small extension seam lines or shared APIs NetEase uses, run the boundary check and affected tests, then `make dev`. Most upstream changes that do not touch those seams need no code edits. Upstream changes to shared interfaces NetEase depends on still require adaptation, as expected; the design removes the large scattered integration diffs, not the need to validate a new upstream release.

## Delivery order

1. Add the neutral extension header/implementation and a no-behaviour-change adapter around existing NetEase calls; add the boundary check with an initial allow-list for files not yet moved.
2. Move build/test/content registries into fork-owned manifests, add the single loader seam per upstream tool, assign stable extension menu IDs/characters with saved-menu compatibility and collision checks, and remove inline NetEase entries from `tools/pod.py`, page/i18n/icon/pin tables, shared tests and their allow-lists.
3. Move shared playback/source/history/queue/lyric/info/lookup call sites behind the extension capability API, including the two staged boot calls and tick/wake hooks; delete NetEase declarations included or inserted in upstream headers.
4. Audit the remaining NetEase references in shared files, remove them, and keep only neutral generic LVGL/network/JSON/palette capabilities. Move any NetEase-only constants from `offsets.inc` to a fork-owned header.
5. Update docs/recipes/manifests, tighten the boundary check to no allow-list entries in upstream files, and run the full verification.

## Verification and acceptance

- All existing NetEase, LVGL page, playback, queue, lyrics, info, history, cache/download/export, i18n, docs and package tests pass unchanged; targeted sections run during work and `make dev PERF=1` once at the end because payload instruction/size budgets are touched. Review the `PERF=1` result for payload size/instruction growth and confirm no hot-path work is added.
- New boundary test fails before the refactor (direct fork NetEase references in shared files/tools/tests) and passes after; manifest collision checks fail on an injected duplicate action/hook/menu ID or character; menu parsing tests preserve saved `home-menu` behavior across the old/new NetEase mapping.
- No golden or manual screenshot changes are expected because behaviour and appearance stay the same; a preview check is needed only if a shared UI change turns out to be visible.
- Device testing is not required for a no-behaviour-change refactor; existing device validation notes remain owned by the NetEase module docs.

## What is left to the implementation plan

- Audit every current diff hunk against upstream `1.15.0` and classify each NetEase reference as a shared neutral capability, a generic shared UI/network addition to keep, or an unrelated fork feature to leave alone.
- Choose the exact grouping and signatures of the neutral extension capabilities and the manifest module layout; keep them small and driven by the audited call sites rather than speculative interfaces.
- Define the boundary check's shared-file/manifest allow-list mechanics and the exact loader seams in the build/test tools.
- Break the work into independently testable commits that keep behavior identical after each step.
