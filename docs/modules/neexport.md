# NetEase cache export (Move to Folder)

**Sources:** `patch/neexport.c` / `neexport.h` (paths, session, worker), `patch/netag.c` / `netag.h` (MP3/FLAC/M4A
tag writers), `patch/neapi.c` (`NE_KIND_DETAIL`, `NE_KIND_ALBUM_META`, `NE_KIND_XLYRIC`,
`ne_api_song_detail`, `ne_api_album_detail`, `ne_api_export_lyric`, `ne_run_lyric_fetch`),
`patch/neparse.c` (`ne_parse_song_meta`, `ne_parse_album_meta`), `patch/neaudio.c`
(`ne_cache_export_protect`, `ne_cache_export_clear`, `cache_protected`), `patch/necover.c`
(`ne_cached_cover_get`), `patch/nelyric.c`, `patch/nepage.c` (Cached Songs select, `NP_MOVE`,
deferred Clear All/session reset), `patch/nelogin.c` (`nllog`, deferred Sign Out), `patch/lupick.c`
(move-mode picker), `tools/pod_ui.py` (`build_nemusic_page`, `popup_menu`), `tools/pod_i18n.py`,
`patch/offsets.inc` (`RM_POPUP_ROWS`).

## Entry and selection

Cached Songs has three list levels (`NP_CACHED` artist groups, `NP_CACHED_ALBUMS` albums,
`NP_CACHED_TRACKS` songs). Its top-page `...` popup opens with **Select** first when the current level
has rows, then Settings, an optional **Clear All** on the non-empty root, a group break and
Recent / Most Played / A–Z. The shared popup asset has six rows (`RM_POPUP_ROWS`; lower levels show
five rows and hide row 5, the root shows six; `tools/pod_ui.py popup_menu` also supplies the library
album page).

Select enters the shared `m1_sel_*` mode (`patch/selmode.c`; see [select mode](selmode.md)): close ×,
Select All/Deselect All, marks and faint row fills, and the bottom `ne_bar` slot. On Cached Songs
only the wide **Move to Folder** pill (`ne_move`, 288 x 40 in the bar) is shown; Download, Play
Next, Play After, Add to Playlist and Remove are hidden, and Move stays dim and insensitive until at
least one row is marked. Group rows (artists/albums) are markable; at the tracks level only song rows
are. `Select All` marks all markable rows. Play/Shuffle, the card, `...`, Now Playing and popup menus
hide while selecting; Back/× leaves selection.

**Move to Folder** expands the marks (`np_cache_sel_ids`, `NP_MOVE_MAX` 2048) in display order with
duplicates removed: a song row gives its id; an album row gives its songs in current sort order; an
artist row gives all its albums (sorted) and each album's songs in current sort order. The result is
passed to `ne_export_arm`; on refusal (nothing cached/allocated) a **Try Again** toast is shown and
selection stays. On success `lupick_open_move` opens the destination picker; if it cannot open the
arm is disarmed with **Try Again**, and disarming (picker closed without choosing) keeps the
original cached marks.

## Destination picker

`lupick_open_move` (`patch/lupick.c`, docs [Update Library](libupdate.md)) opens the same
`m1plus_lupick` window as Choose Folders in single-folder move mode:

- no Select All pill, circles, marks or covered-folder state; row taps enter any folder, including
  an empty or file-only folder (which shows `No folders`); Back pops levels and closes at the root;
- the title remains Choose Folders (or the current folder name) and the bottom pill reads
  **Move Here**, always live;
- tapping Move Here calls `ne_export_begin(current full path)`: return 1 marks the window chosen and
  closes it; return 0 leaves the picker open. Destroying an unchosen move window calls
  `ne_export_disarm`. The root begins at `/mnt/mmc`; `ne_export_paths` accepts any chosen root at
  or below `/mnt/mmc`.

## Destination paths

`ne_export_paths(root, artist, album, title, type, audio, lrc, cover, cap)` builds three paths:
`<root>/<artist>/<album>/<title>.<type>`, `<root>/<artist>/<album>/<title>.lrc` and
`<root>/<artist>/<album>/cover.jpg`. `NE_EXPORT_PATH` is 512 bytes and each component is cleaned
into `NE_EXPORT_NAME` 192 bytes by `ne_export_component`:

- leading/trailing ASCII whitespace and trailing dots are removed;
- `/ \ : * ? " < > |`, bytes below 0x20 and 0x7f become `_`; invalid UTF-8 bytes/sequences become
  `_` (a bad lead and its continuation bytes are consumed together);
- a leading run of dots becomes one `_`; empty, `.` and `..` become `Unknown`;
- the result is cut to at most `cap - 1` bytes on a UTF-8 character boundary, then trailing space
  and dots are trimmed again.

`xe_root_ok` requires a root equal to `/mnt/mmc` or starting `/mnt/mmc/`, rejects any `..`
component and trims trailing `/`; any other root is refused. `type` is case-insensitively one of
`mp3`, `flac`, `m4a` and is written lower-case. The builder returns 0 without changing the outputs
when the type is unknown or the root is refused; if the path build itself fails (a combined path of
512 bytes or longer or one that does not fit `cap`) it returns 0 and empties all three outputs.

All three sibling names are per directory: songs of the same sanitized artist/album share one
`cover.jpg`; the first exported song that has a cover creates it and later songs leave the existing
cover untouched (they still embed their own cover in their audio tag). An existing destination
audio file or `.lrc` is never overwritten: the song fails with **File exists** before any write,
and the final commit repeats the check atomically before replacing only this worker's reservation.
The audio tag writer is `patch/netag.c`; a destination collision caused by sanitizing two distinct
names into the same component is therefore reported as File exists rather than resolved.

## Tag writers and sidecars

`patch/netag.c` writes a new container to the job's temporary destination (`<path>.m1tmp`), in
64 KiB chunks through `nt_write_step(job, step, ctx)`: `job` carries source/destination, type,
title/artist/album artist/album, lyrics, track, disc, year and optional JPEG cover path.
`step(done, total)` is called after each copied chunk and a non-zero return aborts with
`NT_ECANCEL`, deleting the temp file. Writers return `NT_OK` 0, `NT_EFORMAT` -1, `NT_EIO` -2,
`NT_ENOSPC` -3 or `NT_ECANCEL` -4; any failure removes the temp file. `nt_type_of` maps the three
containers case-insensitively; `nt_write` is the callback-free wrapper. Empty metadata fields,
zero track/disc/year and no lyrics/cover are omitted. UTF-8 lyrics are written without a leading
UTF-8 BOM; all text is UTF-8.

- **MP3 (ID3v2.4):** replaces a leading ID3v2 tag (version 2..4; a malformed/truncated or past-EOF
  tag is refused), resynchronizes to the first MPEG frame after an old tag, and copies the audio
  bytes from there. With no leading tag, offset 0 must hold a plausible MPEG frame sync; empty or
  non-frame input is refused (`NT_EFORMAT`) so corrupt cache data is not exported as MP3. New
  frames: `TIT2`, `TPE1`, `TPE2`, `TALB` (encoding 3 = UTF-8), `TRCK`/`TPOS` as `<n>/0`, `TDRC` as the year,
  `USLT` (encoding 3, language `eng`), and `APIC` front cover (type 3, `image/jpeg`, empty
  description) when a cover exists. The cover is read whole. The old tag and other metadata are
  discarded; audio-only bytes are preserved.
- **FLAC:** strips a leading ID3v2 tag if present (searching for the `fLaC` marker after it) and
  requires the FLAC metadata chain to start with STREAMINFO (type 0, length 34). It copies every
  metadata block except VORBIS_COMMENT (4) and PICTURE (6), then writes a new VORBIS_COMMENT (vendor
  `m1plus`, fields `TITLE`, `ARTIST`, `ALBUM`, `ALBUMARTIST`, `TRACKNUMBER`, `DISCNUMBER`, `DATE`,
  `LYRICS` with empty values omitted) and, when a cover exists, a last metadata block PICTURE (type
  6): front cover (3), MIME `image/jpeg`, empty description, dimensions 0, depth 24, size from the
  file. Audio frames follow unchanged. Existing comments and pictures are replaced; block sizes must
  fit FLAC's 24-bit length (cover <= `NT_FLAC_MAX - 42`).
- **M4A/MP4:** parses top-level boxes and requires `ftyp`, exactly one `moov` and exactly one
  `mdat` (split/multiple-`mdat` layouts are refused as unsupported so chunk offsets cannot drift);
  supports 32-bit, 64-bit (`size == 1`) and to-EOF boxes. It copies all non-`moov` boxes, rebuilds
  `moov` without its old `udta`/`meta` children, and appends a new `udta`/`meta` (4-byte version
  header, `hdlr` handler `mdir` with manufacturer/brand `appl`)/`ilst` containing `©nam`, `©ART`,
  `aART`, `©alb`, `©lyr`, `©day`, `trkn` and `disk` (6-byte pair with total 0), and `covr` (data
  kind 13 = JPEG) when a cover exists. `stco`/`co64` chunk offsets inside `moov` are shifted by the
  `moov` growth when `moov` precedes `mdat`; `mdat` bytes are unchanged. Malformed input, a second
  `moov`, multiple or missing `mdat`, missing `ftyp`, or an `ilst` that cannot fit 32-bit boxes is
  refused.
- **Sidecars:** a cached cover path (from `ne_cached_cover_get`, `ne-cache-art/<hash8>.jpg`, 500 px)
  is copied to `cover.jpg`; a cached `.lrc` file (BOM included) is copied to `<title>.lrc`. Sidecars
  are copied through `.m1tmp` files with the same 64 KiB cancel checks.

**Commit order (worker):** validate type/source/existence, create destination directories (0755,
stopping at `/mnt/mmc`), copy cover temp if a cover exists and `cover.jpg` is absent, write tagged
audio temp, copy `.lrc` temp, then commit `.lrc`, cover (if written) and audio last. Each commit
atomically reserves its final name with `open(final, O_WRONLY|O_CREAT|O_EXCL, 0644)`, then renames
its temp over that own reservation (and unlinks the reservation if the rename fails), so a
destination created after the initial checks is never overwritten. An `.lrc` or audio reservation
collision fails the song with **File exists**; a cover reservation collision leaves the existing
`cover.jpg`, drops the cover temp and continues. Committed flags are set only after this worker's
rename succeeds. The cache entry is removed only after the UI thread observes worker success; the
row becomes `Done` only if `ne_cache_remove` succeeds or (with the card mounted) the entry is
already absent, otherwise it fails with **Cache kept** and is not counted in Moved. On any error or
cancellation after a sidecar commit, all temp files are unlinked and every sidecar this worker
already committed is unlinked (rollback); pre-existing files and a kept cover are never removed.

## API jobs used by export

Each song runs through the existing serial API worker (`patch/neapi.c`, see
[netease](netease.md)); export uses generation-tagged requests and takes only matching results, so
playback lyrics are unaffected:

- `ne_api_song_detail(id, gen)` -> `NE_KIND_DETAIL`: `POST /api/v3/song/detail` with the one-id
  `c` form; `ne_parse_song_meta` selects the matching `songs[]` entry into `ne_meta_t` (title/artist
  joined, album/album id, cover URL, release year, track/disc). Non-empty fields merge over cached
  metadata; a failed detail silently keeps cached title/artist/album/cover.
- `ne_api_album_detail(album_id, song_id, gen)` -> `NE_KIND_ALBUM_META`: `/api/v1/album/<id>`;
  `ne_parse_album_meta` takes album name/cover/year, album artist (artist.name else joined artists)
  and the matching `songs[]` entry's track/disc. Requested only when song detail supplied an album
  id; failures are ignored (cached fields remain). Album artist/track/disc/year are filled from it.
- `ne_api_export_lyric(id, gen)` -> `NE_KIND_XLYRIC`: `POST /api/song/lyric` `id=<id>&lv=1&kv=1&tv=-1`,
  parsed by `ne_parse_lyric` (line-synced `lrc.lyric` only) and cached as
  `/mnt/mmc/.m1plus/ne-lyrics/<hash8>.lrc` with a UTF-8 BOM via `m1_card_write`; trims the lyric cache
  keeping the new file. Uses `NE_KIND_XLYRIC` (not playback `NE_KIND_LYRIC`), so playback and export
  requests never consume each other's results. Existing cache is preferred and skips the request.

## Session, timer and protections

State lives in `.scratch` (`xe`): an array of up to 2048 rows (`XE_MAX`), current index, active /
armed flags, cancel flag, timer id, auth generation, request generation/kind, target and a job
pointer; a mutex in `.scratch` (`xe_mu`) carries worker done/rc/pct.

API (`patch/neexport.h`):

| function | behaviour |
|---|---|
| `ne_export_arm(ids, n)` | UI thread; refuses while active. Clears old rows/protection, copies each cached entry (dedupes ids, skips empty/missing cache rows, caps 2048) into waiting rows (`state 0`, title from cache), registers ids with `ne_cache_export_protect`; if the row, pointer or protection allocation fails it returns 0 with no rows, armed state or protection; otherwise sets armed and returns accepted count. |
| `ne_export_disarm()` | armed and not active only: frees rows and clears protection. |
| `ne_export_begin(target)` | requires armed rows, mounted card and valid `/mnt/mmc` root; captures `ne_auth_gen`, sets active, clears armed, starts its own 50 ms timer (`timer_add`, independent of the NetEase page timer); returns 1, or 0 (re-arms on timer failure). |
| `ne_export_active()/count()/row(i,&row)` | running flag, row count, copy one row {id,title,state,pct,err} (state 0 wait, 1 moving, 2 done, 3 failed). |
| `ne_export_fail_count()/warn_count()` | failed rows; done rows that had a cover/lyric warning. |
| `ne_export_cancel()` | sets cancel; if a worker job exists, sets its cancel flag and returns while cleanup continues asynchronously; otherwise drops the pending request, resets a moving current row to wait, and finishes immediately. On an armed session disarms. |
| `ne_export_close()` | when not active: frees finished rows, clears armed/request/protection. |
| `ne_export_err_key(err)` | `EXISTS` -> "File exists", `FORMAT` -> "Unsupported format", `CARD` -> "Card is full", `IO`/`TRY` -> "Try Again", `KEPT` -> "Cache kept"; others NULL. |
| `ne_export_component(in,out,cap)`, `ne_export_paths(...)` | path cleaning/building above. |

The 50 ms timer (`xe_timer_cb`) drives one UI-thread step (`xe_step`), then notifies
`nemusic_export_changed()` only when `ui_gen` changed (row title/state/pct or finish/cancel);
`ne_export_*` is kept in the linker via `NE_KEEP` in `tools/pod.py` for tests and callers. The export
timer keeps running with the NetEase page timer stopped or the page backgrounded, so completion
toasts and cleanup still happen; the UI reads snapshots and never waits on the worker.

Per song stages: `XS_WAIT` -> detail request/wait -> album request/wait -> cover wait -> lyric
cache/request/wait -> `XS_WRITE` (start worker) -> `XS_WORKER` (poll until done). At `XS_WAIT` a
type outside `mp3/flac/m4a` fails with `NE_XE_FORMAT` immediately and keeps the cache. Detail/album
request or response failure falls through with cached fields; a non-empty title change updates the
row title. Cover stage polls `ne_cached_cover_get`: return 1 cached -> embed; 0 queued/downloading
-> retry on each tick up to `XE_COVER_WAIT_MAX` 600 waits (at least ~30 s at 50 ms) then warn;
-1/-2 or no cover URL warns immediately. Lyric stage uses an existing cached `.lrc` without a
request; otherwise tries `ne_api_export_lyric` once, waits for the result, and warns if it fails or
leaves no cache file. A warning sets the row's warned flag but still moves the song with available
fields/sidecars (missing cover/lyric); warnings are counted only for done rows. After a successful
worker, a failed cache removal (unmounted card or entry still present) marks the row failed with
`NE_XE_KEPT` (**Cache kept**) rather than Done; an entry already absent while mounted is Done. Each
failed song (state 3) is skipped and the next row continues; completion builds the toast
`Moved 1 song` / `Moved %d songs`, appending ` · %d failed` and ` · 1 warning` / ` · %d warnings`
when non-zero, then finishes (stops timer, clears protection, frees request, notifies pages).

**Cancellation and external stops:** the worker checks `j->cancel` before work, on each 64 KiB
audio/sidecar chunk (`nt_write_step` callback and `xe_copy_cancel`), and before each rename commit;
`xe_copy_cancel` checks before/after read and writes whole chunks, fsyncs and unlinks a failed temp.
A cancelled worker removes all temps and commits no audio; any sidecars it already committed are
rolled back on any post-sidecar failure or cancellation. On the UI step, if the kill switch (`home_off()`) is present or
`ne_auth_gen()` differs from the generation captured at begin, it sets cancel, drops the pending
request and sets the worker cancel flag. Cancellation resets the in-flight row to waiting and keeps
the cache file; already-completed songs stay moved and removed from the cache.

**Cache protection:** `ne_cache_export_protect(ids, n)` stores a deduped export id set in
`neaudio.c` (up to `NE_AUDIO_MAX_ENTRIES` 2048) and returns 1 only when every non-empty id is
stored (0 on allocation failure/overflow clears the set), so `ne_export_arm` fails cleanly unless
protection is installed; `cache_protected` treats the currently playing id,
the playback/queue protect set and the export set as protected, so `cache_make_room` never evicts an
exporting song and refuses when only protected entries could make room. Protection is cleared by
`ne_cache_export_clear` on disarm, close, finish and each new arm. Removal after a successful move
goes through `ne_cache_remove` on the UI thread, which also calls `ne_play_cache_dropped`: a moved
song that is playing or queued loses its local/cache slot and needs a fresh URL (network) to play.

## UI progress page and deferral

`NP_MOVE` is pushed as a frame of the NetEase stack (`np_move_push`) when an export is active; it
exits selection first and shows title **Moving Songs**, no Play/Shuffle/select/card/`...`/Now
Playing/scan/import/Select All/bar, and the bottom **Cancel** pill (`ne_cancel`) only while active.
Rows are the export rows: title from the row; sub status `Waiting`, `Moving %d%%` (starts at 5,
15 after the cover temp, then during the 64 KiB audio copy through `xe_audio_step` mapping to
20..65 %, 65 after audio, 80 after lrc, 90 before audio commit), `Done`, or
`Failed: <key>`/`Failed`. Empty result shows `No Results`.
`np_move_sync` (called by the page timer, foreground, and `nemusic_export_changed`) keeps the frame
rows in sync, pushes it when an export starts while the NetEase window is open, and refreshes the
cached list when it finishes. While an export is active, the NetEase root row list appends an
`Exporting...` folder at the bottom (`id "exporting"`, `pod_ic_folders`; `np_move_root_sync` keeps it
in step); tapping it pushes `NP_MOVE` without cancelling, and it disappears when the session ends
(complete, failure or cancel cleanup). Back on the progress page (`np_on_back` ->
`np_move_leave(0)`) only pops back and backgrounds the export (`np.move_bg`), so `np_move_sync` does
not re-push it. Cancel (`np_on_cancel` -> `np_move_leave(1)`) calls `ne_export_cancel`, pops back
immediately, and when a worker is still cleaning up records `np.move_close` to close finished rows
and rebuild the cached page once cleanup ends; with no active worker it closes rows at once. When
the NetEase window is destroyed (hardware Back), an active export keeps running in the background
and its result rows stay open; reopening restores the backgrounded state (`np.move_bg`, or
`npx.move_close` for a pending cancel cleanup) so the root shows `Exporting...` until the session
ends, and closes non-active result rows only when no export is active. Background completion still
toasts once and shows the completed `NP_MOVE` result on return (without repeating the toast).

**Deferred Clear All and logout** use `.scratch` state that survives page destruction/reopen:

- `np_clear_cached` confirms, calls `ne_export_cancel`; if still active it sets `npx.clear` and
  returns. `np_move_sync` applies `np_clear_cached_apply` (`ne_cache_clear`, cached list refresh)
  once the export is no longer active; `npx` persists across window destroy/reopen.
- `nl_on_logout` confirms, calls `ne_export_cancel`; if still active it sets `nllog.pending` (in
  `nelogin.c`, preserving Loading… and disabling buttons) and returns without stopping playback,
  clearing downloads or calling `ne_api_logout`. `nl_logout_step` runs on `nelogin_export_changed`
  (called from `nemusic_export_changed`), `nelogin_open`, its timer and foreground; when no export
  is active it clears the flag and calls `nl_logout_go` (stop ours, `ne_play_stop`, `ne_dl_clear`,
  then `ne_api_logout`—starting the sign-in page's logout or a direct API logout if the page is
  gone). A closing sign-in page while pending keeps the pending logout.
- **Auth reset deferral:** a login/logout or auth-generation change runs `np_session_reset(clear)`,
  which cancels an export; if it is still active the reset is deferred via
  `npx.reset`/`npx.reset_clear`. `np_move_sync` applies the reset (and, for logout, clear
  list/download states) after cleanup,
  whether or not the NetEase window exists. The in-flight export also cancels itself on the next
  step because the auth generation changed.

**UI assets and strings:** `build_nemusic_page` adds the `ne_move` pill inside `ne_bar` and the
`ne_cancel` bottom pill; `popup_menu` uses `RM_POPUP_ROWS` 6. New English keys, translated in all 13
locales (`tools/pod_i18n.py` `_t`, `LOCALES`): `Move Here`, `Move to Folder`, `Moving Songs`,
`Exporting...`, `Moving %d`, `Moved 1 song`, `Moved %d songs`, `File exists`, `Unsupported format`,
`Cache kept`, `1 warning`, `%d warnings`. `COUNT_PREFIXES` includes `Moving %d` and `Moved %d songs`
for the count/format checks. Existing keys reused (including `%d failed` for the toast failure count):
`Cancel`, `Waiting`, `Done`, `Failed`, `Try Again`, `Card is full`, `Storage unavailable` (cache
clear toast), `No Results`.

## Limits and known limitations

- One export session at a time; at most 2048 selected/received ids/rows; one destination root per
  session; single-folder picker only (no new-folder creation); only cached songs with types
  `mp3`, `flac`, `m4a`; cache must be mounted for arm/begin/writes; no free-space precheck (a full
  card fails the current song with Card is full, leaves the cache, and cleans its temps; earlier
  songs stay moved).
- Export data is limited to the cache entry plus song/album detail and cached line-synced lyrics/500
  px cover; no tag merge beyond replacing the old tag blocks, no image re-encode/resize, no embedded
  FLAC picture dimensions/depth detection (writes 0/24), JPEG assumed for covers, and MP3/FLAC/M4A
  quirks outside the documented structures are refused as Unsupported format.
- An existing destination audio or `.lrc` fails that song; an existing `cover.jpg` is left untouched
  and later album songs still embed their own cover. Sanitized path collisions therefore fail or
  share the first cover rather than creating unique names. Playing/queued songs can be exported but
  lose their local cache slot and need network to fetch a fresh URL; missing detail silently falls
  back to cached metadata; missing cover/lyrics set a warning but still move the song.
- Abrupt power loss can leave `.m1tmp` files or a zero-byte `O_EXCL` reservation (normal
  cancel/error paths clean them); no startup sweep exists. Final commits are atomic no-replace
  reservations, while a pre-existing destination still fails that song.

## Possible improvements

- Precheck free space and sweep stale `.m1tmp` files; merge/keep existing metadata fields instead of
  replacing whole tag blocks; probe JPEG dimensions for the FLAC PICTURE block and re-encode
  mismatched cover formats.
- Allow resolving sanitized-name/cover collisions (rename or skip policy), multiple destination
  roots per session, and resuming after a failed/cancelled row without re-arming every time.
