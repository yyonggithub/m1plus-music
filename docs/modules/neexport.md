# NetEase cache export (Move to Folder)

**Sources:** `patch/neexport.c`/`neexport.h` (paths, session, worker), `patch/netag.c`/`netag.h`
(MP3/FLAC/M4A tag writers), `patch/neapi.c` (song/album detail, export lyric and `NE_KIND_XLYRIC`),
`patch/neparse.c` (`ne_parse_song_meta`, `ne_parse_album_meta`), `patch/neaudio.c`
(`ne_cache_export_protect`, `ne_cache_export_clear`), `patch/necover.c`, `patch/nelyric.c`,
`patch/lvne.c` (page/selection/progress frames on `lvl_view`), `patch/nelogin.c`, `patch/lvedit.c`
(`lvlupick_open_destination`), `patch/lvgl/lvlist.c`, `tools/pod_i18n.py`.

Cached Songs can move cached NetEase audio to a folder on the card, writing audio tags, cover and
lyrics sidecars. It runs through the NetEase cache protection and API worker, and never touches the
local library, playlists, Favorites, pins or stock databases.

## Entry and selection

Cached Songs has three list levels (artist groups, albums, tracks). Its `...` card opens with
**Select** first when the current level has rows, then **Refresh Data**, Settings, optional **Clear
All** on the non-empty root, and Recent/Most Played/A–Z sorting. Select enters the shared `m1_sel_*` mode
([select mode](selmode.md)): close ×, Select All/Deselect All, marks/faint fills and the shared LVGL
bottom toolbar. On Cached Songs only the icon-only Move to Folder tool (list-plus) is shown; other
selection actions are hidden and it stays dim/insensitive until a row is marked. Group rows
(artists/albums) are markable; at track level only song rows are. Play/Shuffle, card, `...`, Now
Playing and popups hide while selecting; Back/× leaves selection.

**Move to Folder** expands marks in display order with duplicates removed: song rows give their id,
album rows give their songs in current sort order, and artist rows give sorted albums each with
their songs in current sort order. `ne_export_arm` receives the list; it dedupes valid cached ids,
protects them from eviction, and refuses when nothing is cached, allocation fails, or the card's
free space is below the total cached source bytes. Refusal shows **Try Again** and keeps selection.
Success opens the destination picker via `ne_export_move_open` (`lvlupick_open_destination`); if
opening fails the arm is disarmed with **Try Again**. Closing without choosing keeps the original
cached marks and disarms the export.

## Destination picker

`ne_export_move_open` calls `lvlupick_open_destination(ne_export_begin, start)` (`patch/lvedit.c`,
see [Update Library](libupdate.md)) to share the LVGL folder picker page: no Select All/marks/check
state; row taps enter any folder (including empty/file-only folders showing `No folders`). Back pops
levels and closes at `/mnt/mmc`. The title is **Choose Folders** at the root or the current folder
name, and the bottom pill reads **Move Here**, always live. Choosing it calls
`ne_export_begin(current full path)`: return 1 marks the picker chosen and closes; return 0 leaves
it open. Closing unchosen calls `ext_destination_closed` ([extension](extension.md)), which disarms the
session. The picker starts at `/mnt/mmc` (or another
start path at/below it); `ne_export_paths` accepts any root at or below `/mnt/mmc`.

## Destination paths

`ne_export_paths(root, artist, album, title, type, audio, lrc, cover, cap)` builds
`<root>/<artist>/<album>/<title>.<type>`, `<...>/<title>.lrc` and `<...>/cover.jpg` using bounded
`NE_EXPORT_PATH`/`NE_EXPORT_NAME` buffers. `ne_export_component` sanitizes each component:

- trims leading/trailing ASCII whitespace and trailing dots;
- replaces `/ \ : * ? " < > |`, controls below 0x20 and 0x7f with `_`; invalid UTF-8 becomes `_`;
- replaces a leading run of dots with one `_`; empty, `.` and `..` become `Unknown`;
- cuts to at most `cap - 1` bytes on a UTF-8 boundary, then trims trailing space/dots again.

`xe_root_ok` requires `/mnt/mmc` or a `/mnt/mmc/...` path, rejects `..` components and trims
trailing `/`. `type` is case-insensitively `mp3`, `flac` or `m4a` and is written lower-case. The
builder zeroes every provided output before validating and on failure (unknown type, refused root
or a combined path that does not fit) and returns 0.

Songs sharing an artist/album share one `cover.jpg`; the first exported song with a cover creates
it and later songs leave it untouched while still embedding their own cover in audio tags. Existing
destination audio or `.lrc` files are never overwritten: the song fails with **File exists** before
writing, and commit repeats an atomic no-replace reservation. Sanitizing two distinct names into
the same component therefore reports File exists (or shares the first cover) instead of renaming.

## Tag writers and sidecars

`patch/netag.c` writes a new container to `<path>.m1tmp` in 64 KiB chunks via `nt_write_step`; the
step callback reports progress and a non-zero return aborts with cancellation and removes the temp
file. Status values are `NT_OK`, `NT_EFORMAT`, `NT_EIO`, `NT_ENOSPC` and `NT_ECANCEL`; write/open
failures with `ENOSPC` or `EDQUOT` map to `NT_ENOSPC` (Card is full), others to `NT_EIO`. Empty
metadata fields, zero track/disc/year and absent lyrics/cover are omitted. Lyrics/text are UTF-8;
lyrics carry no leading BOM (an input BOM is stripped only when the string is at least three bytes).

- **MP3 (ID3v2.4)**: replaces a leading ID3v2 tag (versions 2..4; malformed/truncated or past-EOF
  tags refuse), resynchronizes to the first MPEG frame and copies audio from there. With no old tag,
  offset 0 must look like an MPEG sync or the file is refused as `NT_EFORMAT`. New frames: `TIT2`,
  `TPE1`, `TPE2`, `TALB` (UTF-8), `TRCK`/`TPOS` (`n/0`), `TDRC` year, `USLT` (`eng`) and `APIC`
  front cover (type 3, `image/jpeg`, empty description). Old tag/other metadata are discarded;
  audio-only bytes stay unchanged.
- **FLAC**: strips a leading ID3v2 tag before the `fLaC` marker and requires the metadata chain to
  start with STREAMINFO (type 0, length 34). Copies all blocks except VORBIS_COMMENT and PICTURE,
  then writes a new VORBIS_COMMENT (vendor `m1plus`; TITLE/ARTIST/ALBUM/ALBUMARTIST/TRACKNUMBER/
  DISCNUMBER/DATE/LYRICS with empties omitted) and, with a cover, a final PICTURE block (type 6,
  front cover, `image/jpeg`, empty description, dimensions 0/depth 24, size from file). Audio
  frames follow unchanged; block sizes must fit FLAC's 24-bit length.
- **M4A/MP4**: parses top-level boxes and requires `ftyp`, one `moov` and one `mdat` (multiple/
  missing/unsupported layouts refuse). Copies non-`moov` boxes, rebuilds `moov` without old
  `udta`/`meta`, and appends `udta`/`meta` (version header, `hdlr` brand `mdir`/`appl`)/`ilst` with
  `©nam`, `©ART`, `aART`, `©alb`, `©lyr`, `©day`, `trkn`, `disk` and optional `covr` (JPEG data kind
  13). `stco`/`co64` chunk offsets are shifted by `moov` growth when needed; `mdat` bytes stay
  unchanged. Malformed input, duplicate/missing boxes, missing `ftyp` or non-32-bit-fit `ilst`
  refuse.
- **Sidecars**: the cached 500 px cover is copied to `cover.jpg`; an existing cached `.lrc` (BOM
  included) is copied to `<title>.lrc`. Both use `.m1tmp` files with the same cancel checks.

**Commit order:** validate type/source/existence; create destination folders (0755, stopping at
`/mnt/mmc`); write tagged audio temp, cover temp if needed, `.lrc` temp; then commit `.lrc`, cover
(if written) and audio last. Each commit opens and `fsync`s its temp (then closes it), reserves the
final name with `open(final, O_WRONLY|O_CREAT|O_EXCL, 0644)`, renames its temp over that
reservation, and `net_sync_dir()`s the destination folder; a temp sync failure unlinks the temp
before reserving, and a folder sync failure returns `NE_XE_IO` after marking the output committed so
cleanup unlinks it. Rename failure unlinks the reservation, so a destination that appeared after
validation is not overwritten. `.lrc`/audio reservation collision fails the song with **File
exists**; a cover collision leaves the existing cover, drops the temp and continues. Committed
flags are set only after rename succeeds. Before starting the worker the job clears its own stale
`.m1tmp` paths; any later failure/cancel unlinks temps and every sidecar this worker already
committed; pre-existing files and a kept cover remain. The cache entry is removed only after the UI
sees worker success, itself only after the temp and destination folder syncs succeeded; a sync
failure reports the failed row, rolls back output and retains the cached source. The row becomes
`Done` if cache removal succeeds or the card is mounted and the entry is already absent, otherwise
it stays a successful row marked **Cache kept** with a warning (not a failure or failed count; it
counts in the toast warning count and is not retried). A finished session with failed rows can
restart them with **Retry** (`ne_export_retry`), which leaves **Cache kept** rows alone.

## API jobs used by export

Export uses the existing serial API worker ([NetEase](netease.md)) with generation-tagged requests
and consumes only matching results, so playback lyrics are unaffected:

- Song detail (`NE_KIND_DETAIL`) fetches one id and `ne_parse_song_meta` merges non-empty title/
  artist/album/album-id/cover/year/track/disc over cached metadata. Failure silently keeps cached
  fields.
- When song detail supplied an album id, album detail (`NE_KIND_ALBUM_META`) fills album name/cover/
  year, album artist and track/disc; failure keeps cached fields.
- `NE_KIND_XLYRIC` fetches `/api/song/lyric` (`id`, `lv=1&kv=1&tv=-1`) when no cached `.lrc` exists,
  writes the line-synced text with UTF-8 BOM to `/mnt/mmc/.m1plus/ne-lyrics/<hash8>.lrc` via
  `m1_card_write`, and trims the lyric cache except the new file. Export requests use their own kind
  so playback and export never consume each other's results.

## Session, timer and protections

State lives in `.scratch` (`xe`): up to 2048 rows, current index, armed/active/cancel flags, timer,
auth generation, request generation/kind, target and job pointer; a mutex carries worker progress.
Tests expose the entry points directly and `tools/pod.py` keeps them as linker roots in `ext_pod.KEEP`.

| function | behaviour |
|---|---|
| `ne_export_arm(ids, n)` | UI thread; refuses while active. Clears old rows/protection, dedupes and validates cached ids (skip empty/missing, cap 2048), rejects when card free space is below total cached bytes, copies waiting rows and installs cache protection; failure leaves no rows/armed state. |
| `ne_export_disarm()` | armed and inactive only: frees rows and clears protection. |
| `ne_export_begin(target)` | requires armed rows, mounted card and valid `/mnt/mmc` root (store target trimmed); captures auth generation, activates, clears armed, starts its own adaptive timer (50 ms visible/lit, 1 s hidden/dark); returns 1 or 0 (re-arming on timer failure). |
| `ne_export_active()/count()/row()/target()` | running flag, row count, copied row `{id,title,state,pct,err}` (0 wait, 1 moving, 2 done, 3 failed), and active destination root. |
| `ne_export_fail_count()/warn_count()` | failed rows; done rows with warnings (cover/lyric/**Cache kept**). |
| `ne_export_retry()` | restarts failed rows of a finished session (not **Cache kept** rows) with a fresh timer; returns 1 when it starts. |
| `ne_export_cancel()` | sets cancel; worker cleanup continues asynchronously, otherwise finishes now; disarms an armed session. |
| `ne_export_close()` | when inactive: frees finished rows/target and clears armed/request/protection. |
| `ne_export_err_key(err)` | maps EXISTS/`File exists`, FORMAT/`Unsupported format`, CARD/`Card is full`, IO/TRY/`Try Again`, KEPT/`Cache kept`. |

The timer (`xe_timer_cb`) runs one UI step and notifies `nemusic_export_changed()` only when visible state
changes. `ne_export_retime()` follows the NetEase page visibility/screen state (50 ms visible and lit, 1 s
otherwise); `ne_export_sync()` steps immediately when the page returns to the foreground. Completion toasts
and cleanup still happen in the background.

Per-song stages: detail request/wait -> album request/wait -> cover wait -> lyric cache/request/wait
-> worker start/poll. Unsupported type fails immediately and keeps the cache. Detail/album failure
falls through with cached fields; a changed non-empty title updates the row. Cover polls
`ne_cached_cover_get` up to `XE_COVER_WAIT_MAX` (~30 s) then warns; a missing URL or any refusal
(`-1`/`-2`/`-3`) warns immediately. Existing `.lrc` skips the request; otherwise one export lyric
request waits and warns on failure/missing cache. Warnings set a row flag but still move the song
with available fields/sidecars and are counted only for done rows. Failed rows are skipped and later
rows continue.
Completion toasts `Moved 1 song`/`Moved %d songs`, appending ` · %d failed` and ` · 1 warning`/
` · %d warnings`, then stops the timer and releases protection/request state.

**Cancellation and external stops:** the worker checks cancel before work, on each 64 KiB audio/
sidecar chunk and before each rename; cancelled temps are removed, no audio commits, and any
sidecars committed by this song are rolled back. A kill switch or auth-generation change cancels
requests/worker; the in-flight row returns to waiting with its cache kept, already completed songs
stay moved.

**Cache protection:** `ne_cache_export_protect` stores a deduped export id set in `neaudio.c` and
returns 1 only when every non-empty id fits (failure clears the set). Protected entries (plus the
current/queue protect set) are never evicted by `cache_make_room`; if only protected entries could
make room it refuses. Protection is cleared by `ne_cache_export_clear` on disarm, close, finish and
each new arm. Removal after success uses `ne_cache_remove` on the UI thread and calls
`ne_play_cache_dropped`, so a moved playing/queued song loses its local slot and needs a fresh URL.

## UI progress page and deferral

`NP_MOVE` is pushed as a NetEase stack frame when an export is active; it exits selection and shows
**Moving Songs** with no Play/Shuffle/select/card/`...`/Now Playing/scan/import/bar, the destination
path under the title, a `lvl_modal` banner with progress while active, and a bottom pill: **Cancel**
while active, or **Retry** on a finished session with failed rows. Rows show cached title and status
`Waiting`, `Moving %d%%`, `Done`, `Cache kept` (done warning) or `Failed: <key>`/`Failed`; an empty
result shows `No Results`. `np_move_sync` (LVGL page work/front, foreground, export-changed) keeps
rows in sync, pushes when an export starts while the NetEase page is open, and refreshes Cached
Songs when finished. While active, the NetEase root appends an `Exporting...` folder row
(`id "exporting"`, folder icon; `np_move_root_sync`) that opens the progress page without cancelling
and disappears when the session ends. Back on the progress page only pops and backgrounds the export
(`np.move_bg`); Cancel calls `ne_export_cancel`, pops and records cleanup close if a worker is still
cleaning up. Closing the NetEase page (hardware Back) leaves an active export running in the
background; reopening restores the backgrounded state and shows `Exporting...` until completion,
with the completed result shown on return without repeating the toast.

**Deferred Clear All/logout/auth reset:** these use `.scratch` state surviving page close. Clear All
confirms and cancels the export; if still active, `npx.clear` defers the actual cache clear until
cleanup. Sign Out cancels; if still active, `nllog.pending` preserves the run and defers stopping
playback/clearing downloads/logout API until cleanup, with the sign-in page showing Loading and
disabled buttons. A login/logout/auth-generation change runs `np_session_reset`, which cancels an
export and, if still active, defers clear/list/download reset via `npx.reset` until cleanup whether
or not the NetEase page is open. The in-flight export also self-cancels on an auth generation
change.

**UI strings/tools:** cached selection uses the shared LVGL bottom toolbar (list-plus opens the
destination picker), the progress page uses `lvm_sheet`/`lvl_modal`/pills of the shared LVGL pages,
and strings live in `tools/ext_i18n.py`. Translated keys include `Move Here`, `Moving Songs`,
`Exporting...`, `Moving %d`, `Moved 1 song`, `Moved %d songs`, `File exists`, `Unsupported format`,
`Cache kept`, `1 warning`, `%d warnings`, `Clear all cached songs?`; existing keys reused include
`Cancel`, `Waiting`, `Done`, `Failed`, `Try Again`, `Card is full`, `Storage unavailable`,
`No Results` and `%d failed`.

## Limits and known limitations

- One export session at a time; at most 2048 ids/rows and one destination root; single-folder
  picker only (no new-folder creation, though empty folders are valid destinations); only cached
  `mp3`/`flac`/`m4a`; card required for arm/begin/writes. Arm prechecks free card space against
  cached source sizes, but later metadata growth or other writes can still fail a song with Card is
  full (keeps cache, cleans temps, earlier songs stay moved).
- Export data is limited to cache metadata plus song/album detail and cached line-synced lyrics/
  500 px cover. Tags replace old tag blocks; no metadata merge, no image re-encode/resize, FLAC
  picture dimensions/depth are written as 0/24, JPEG is assumed, and unsupported MP3/FLAC/M4A
  structures fail as Unsupported format.
- Existing destination audio or `.lrc` fails that song; existing `cover.jpg` is kept while later
  album songs still embed their own cover. Sanitized collisions fail or share the first cover
  rather than creating unique names. Playing/queued songs can be moved but lose their local cache
  slot and need network for a fresh URL; missing detail keeps cached metadata; missing cover/lyric
  warns but still moves.
- Abrupt power loss can leave `.m1tmp` or zero-byte `O_EXCL` reservations; normal cancel/error
  paths clean temps, each job clears its own stale `.m1tmp` paths before starting, and there is no
  global startup sweep. Final commits are atomic no-replace reservations.

## Possible improvements

- Sweep stale `.m1tmp` files left by abrupt power loss; merge existing metadata instead of replacing
  whole tag blocks; probe JPEG dimensions for FLAC PICTURE; allow resolving sanitized-name/cover
  collisions and multiple roots; resume cancelled/closed failed sessions without re-arming.
