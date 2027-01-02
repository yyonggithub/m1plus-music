# Extension boundary

**Sources:** `patch/ext.h`, `patch/ext.c`; fork-owned extension manifests in `tools/ext_*.py`; provider implementation in
[NetEase](netease.md) (`patch/ne*.c`, including the queue adapter `patch/nequeue.c`, `patch/lvne*.c`, `patch/lvnelogin.c`); boundary guard in `tools/ext_boundary.py`.

Shared/upstream-owned files never include provider headers, name provider symbols or carry extension-only branches or
strings. They include `patch/ext.h` and call the neutral `ext_*` capability they need. `patch/ext.c` is compiled in as a
static provider adapter: it translates those calls to the existing NetEase modules. For an ordinary local, Subsonic or
TIDAL record or path every query returns its neutral default (usually `0`, `-1` or `-2`, or a no-op), so upstream paths
stay stock. The provider itself owns NetEase policy, wording and format details.

The pre-existing upstream online-art and lyrics provider code (`patch/pcnet.c`, `patch/pcjson.c`,
`patch/lvonlineart.c`, its translations and tests) is upstream-owned and outside this boundary.

## Capabilities

The contract is grouped by shared concern rather than mirroring provider internals:

- **Record and path identity:** `ext_rec_owned`, `ext_path_owned`, `ext_rec_remote` and `ext_rec_server` classify a
  record or path as extension-owned, a server/read-only stream or a cache path. Source selection, history, scrobbling,
  queue restore, Online Art and server-track UI use these instead of testing a provider.
- **Favourites and likes:** `ext_rec_fav`, `ext_rec_liked`, `ext_path_fav`, `ext_rec_fav_gen`, `ext_rec_likes_needed`,
  `ext_likes_sync`, `ext_likes_gen`, `ext_rec_likes_sync` and `ext_rec_fav_toggle` expose the read-only favourite state
  and its generation; `ext_rec_liked` is the loaded like flag for rows that show partial state before full readiness,
  and the toggle capability owns the read-only feedback and never writes a local favourite.
- **Covers, lookup and info:** `ext_rec_cover`, `ext_rec_now_cover`, `ext_rec_thumb`, `ext_cover_gen`,
  `ext_rec_cover_ver`, `ext_rec_song_id`, `ext_rec_size`, `ext_rec_level`, `ext_level_label`, `ext_rec_info_ver`,
  `ext_rec_info_place`, `ext_rec_lookup` and `ext_rec_lookup_available` serve cover resolution, album/artist lookup
  routing and the Now Playing Info rows. Extension Info place text, labels and service name stay in the provider.
- **Lyrics:** the `patch/ext.h` lyric-state enum and `ext_lyric_state`, `ext_lyric_request`, `ext_lyric_retry`,
  `ext_lyric_resolve` carry the fetch state, manual request/retry and hook 49's cached lyric resolution without shared
  files knowing a provider enum or cache path.
- **Boot and playback lifecycle:** `ext_boot_early` runs before the crash-guard marker logic in `home_boot`;
  `ext_boot_ready` runs only after that marker is valid. `ext_play_retime` retimes wake/foreground after a page change;
  the kill switch and stock fallbacks remain the shared boot guard's decisions.
- **Queue edits:** shared `patch/shuffle.c` exposes the payload lock (`pod_queue_lock`/`pod_queue_unlock`) and the neutral
  edit invariants `pod_queue_fix_after_replace`/`pod_queue_fix_after_remove`; extension-owned queue path replacement,
  removal and record-id lookup live in `patch/nequeue.c`/`nequeue.h`, and `queuepage_refresh` is the shared post-jump
  Queue page refresh.
- **Navigation, destination picker and settings files:** `ext_open_row` dispatches an extension-owned menu/page action
  from the shared row handler; `ext_destination_closed` releases an extension destination picker without choosing.
  `ext_setting_file_count` and `ext_setting_file_path` append extension-owned settings files (up to
  `EXT_SETTING_FILE_MAX`) after the upstream table in `patch/setfiles.c`, preserving the Settings Files row order and
  indices.

Shared files keep the single decision or branch around the call. Provider workers, locks, caches and state stay in the
provider; no heap, timer, thread or paint/main-loop work is added for the boundary. Extension files are compiled
statically; there is no runtime plugin discovery.

## Ownership

Shared/upstream files own their browsing, playback, queue, history and settings behaviour and call only `ext_*`. They
never declare provider entry points; provider headers (`patch/ne*.h`, `patch/lvne*.h`, `patch/nestream.h`,
`patch/nedl.h`) stay in fork files. Provider entry points shared by fork callers live in the provider headers (for example `patch/neplay.h`, `patch/nequeue.h`),
not in `patch/entries.h` or `patch/home.h`.

Fork-owned files own the provider, the neutral adapter, extension tests and the manifest registries:

- `tools/ext_pod.py`: extension sources, linker keeps, stock tables, libc entries and hooks.
- `tools/ext_pages.py`: actions, menu items, Extras membership and extension setting files.
- `tools/ext_i18n.py`, `tools/ext_assets.py`, `tools/ext_preview.py`, `tools/ext_player.py`: strings, icons, preview
  shots and hciplayer edits.
- Upstream tools read these manifests through one narrow loader seam each; collisions fail the build.
- `tools/ext_manifest_tests.py` and fork-owned `test/pod/ne*.py` / `lvne*.py` modules own extension tests.

The boundary check (`uv run python -I tools/ext_boundary.py`) scans shared source, tool, test and doc files for
provider headers, symbols and UI strings. It has no allow-list: a new direct provider reference in a shared file fails
the check. The guard's self-tests prove synthetic violations are caught and upstream online-art mentions pass.

## Adding a capability or entry

1. Add the capability to `patch/ext.h`/`patch/ext.c` in shared-domain terms, with the neutral default for non-extension
   inputs, and implement the provider call there. Add symbols the tests call directly to `tools/ext_pod.py` `KEEP`.
2. Replace the provider call in the shared file with one `ext_*` call; include only `ext.h` in shared code.
3. Add neutral-default/local assertions and the provider behaviour to fork tests; run the boundary check.
4. Register recurring entry points in the manifests (`tools/ext_*.py`): menu items need an unused manifest-assigned
   id/character, page actions and settings files go to `ext_pages.py` and their handlers, hooks to `ext_pod.HOOKS`,
   strings/icons/previews/player edits to their own manifests. Keep provider wording, ids, paths and constants in fork
   files; [recipes](../recipes.md#extension-manifest-entry) lists the loader seams and checks.
