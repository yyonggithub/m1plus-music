# NetEase Cloud Music

**Sources:** `patch/ne*.c`/`ne*.h`; shared hooks in `patch/m1plus.c`, `libsrc.c`, `nowplaying.c`,
`minibar.c`, `lvcc.c`, `lvplay.c`, `lvinfo.c`, `lvqueue.c`, `onlineart.c`, `lyrics.c`, `recent.c`,
`sbsrc.c`, `scrobble.c`; registries/assets `tools/pod*.py`, `tools/mod_icons.py`, `tools/necode.py`.

Streams from `https://interface.music.163.com` over Wi-Fi (no proxy), opened via **Extras → NetEase
Cloud Music** (`ACT_NEMUSIC`, window `m1plus_nemusic`). Rows and queue records stay separate from
local/Subsonic libraries; audio, list, lyric and cover caches live under `.m1plus/` (`ne-audio/`,
`ne-lists/`, `ne-lyrics/`, `ne-art/`, `ne-cache-art/`). NetEase's own UI pages remain AWTK windows
(`m1plus_nemusic`, `m1plus_nelogin`); settings are cards pages (`m1plus_neset`, `m1plus_netquality`,
`m1plus_necache`). Shared playback UI (LVGL Now Playing/Queue) recognizes NetEase only through
`ne_rec_ours()` (positive session `REC_ID`s), never local or Subsonic paths.

## Quality

`patch/nequal.c` saves digit `0`..`5` in `/mnt/data/m1plus/netease-quality` (default `3`, Lossless).
**Audio Quality** requests Standard/Higher/Very High/Lossless/Hi-Res/Master levels in
`player/url/v1`; `ne_level_label` names returned variants (`jyeffect`/**HD Effect**, `sky`/
**Immersive**, `vivid`/**Panorama**, `dolby`/**Dolby**). Slots keep level/type and fresh URLs; Info
shows the level. Failed/trial items drop.

## Sign-in and account

`patch/nelogin.c` owns `m1plus_nelogin` (root "...": Account), showing a QR from `patch/necode.c`
(Model 2 v5-L byte, <=106 bytes, `https://music.163.com/login?codekey=<key>`).

- Without `MUSIC_U`, requests `/api/login/qrcode/unikey` and polls
  `/api/login/qrcode/client/login`; handles waiting/scanned/expired/blocked and `803` login. New
  keys or expiry invalidate older polls.
- `803` requires `MUSIC_U`; whitelisted cookies merge into
  `/mnt/mmc/.m1plus/netease-cookie` (atomic write, mounted card required). Auth generation bumps and
  the account is verified; failures show a reason with **Sign Out**. Logs/toasts never print cookies
  or signed URLs.
- **Import Cookie** reads `.m1plus/netease-cookie-import.txt` (<=16 KiB, optional `Cookie:` prefix,
  `;` pairs), verifies `/api/nuser/account/get`, and only on success replaces the session and
  removes the file; bad files stay with an error.
- **Sign Out** confirms, calls `/api/logout`, stops playback, clears downloads, deletes cookie/temp,
  resets to device cookies, bumps auth and clears list cache. Closing a pending confirmed logout
  keeps it pending.

## API worker

`patch/neapi.c` runs one detached serial worker on demand (8-slot queues, one request at a time);
only it calls `net_perform`/curl/`pcjson`/`neparse`, while the UI takes results through
`ne_api_take`. POSTs carry the cookie jar, desktop app header/UA, `Referer:
https://music.163.com`, `NET_FAIL | NET_HTTPS | NET_NODOWNGRADE | NET_NOFOLLOW`, 10 s connect/25 s
total (8 s scrobble), 2 MiB JSON and <=32 ids/batch. Redirects fail; cookies stay host-scoped. The
kill switch refuses guard/enqueue/step; `ne_api_drop` cancels matching jobs/results. Key/poll strip
login cookies but keep device cookies; URL forms are bounded; logout identifies then clears the jar;
`ne_auth_gen` bumps on login/import/logout. Results claim by kind/gen; stale results drop.

`neparse.c` bounds strings and rows (`NE_ROWS_MAX` 1000), skips invalid entries, and refuses URLs
outside NetEase HTTP(S) hosts or containing controls/userinfo/reserved separators. Playlist detail
fills ownership/liked/subscribed/privacy, `trackIds`, `added_at`, `unavailable` and `complete`; any
defect leaves `complete=0` and is never cached. Trial/invalid items are filtered at playback.
Errors map to `NE_NOWIFI`/`NE_NOCLOCK`/`NE_NOCERT`/`NE_CERT`/`NE_AUTH`/`NE_BLOCKED`/`NE_ERR`; cookies
and signed URLs never reach toasts or logs.

## Browsing (`m1plus_nemusic`)

`patch/nepage.c` paints in `EVT_AFTER_PAINT` with a 250 ms timer (background off; dark at 1 s with no
UI work). An 8-frame stack holds kind/title/id/query/scroll/generation/selection; Back closes a
sheet/popup first, then pops the frame or closes at root. Pages read only NetEase APIs/caches/memory,
never local SQLite, playlists, Favorites, pins or library files.

- **Root/search/cached**: root offers sign-in/import when signed out, else account, Recommendations,
  Charts, Artists, Search, Podcasts, My Music and Cached Songs; Settings opens `m1plus_neset` with
  Audio Quality and Cache pickers (cache note "Caches played songs on the card, up to 8 GB.").
  Search uses the AWTK keyboard, last query and category chips (Artists default, then Albums/
  Songs/Playlists), paging/dedupe/cap 1000; only Songs exposes Play/Shuffle/select/sheet/likes.
  Cached Songs groups `ne_cache_rows` into artists/albums/tracks without API work, sorts by Recent/
  Most Played/A–Z, shows `N songs · M MB`, and exposes Move to Folder ([export](neexport.md)).
- **Content pages**: Recommendations provides personalized playlists and daily songs; Podcasts
  handles subscriptions, discover and programs; My Music lists Favorites, Recently Played,
  Created/Subscribed playlists and Albums (Favorites resolves `specialType == 5`, prunes unliked
  rows on likes sync and rolls back failed unlikes); Charts lists official/other charts; Artists
  filters area/type/initial with paged hot songs/albums. Lists are cache-first, paged near the
  bottom with dedupe and kept scroll (cap 1000), charts/hot songs unpaged, stale results dropped by
  generation after Back/close.
- **Sort/selection**: shared sort card (`viewsort.c`) controls list/grid and direction toggles
  (missing values last); `np.rows` stays API order while `np.order` maps display positions, and
  view/sort is per-page memory. List+Title adds A–Z sections, pinned header and rail/bubble.
  `selmode.c` gives marks, Select All/Deselect All and bottom actions; Download skips trial rows,
  Play Next/After use `ne_queue_add`, Add/Remove from Playlist batch 32 ids and invalidate caches.
  Row art comes from `necover.c`; menus use bundled `pod_ic_*` icons; Like toggles optimistically.

## Playlist operations

Ownership comes from `NE_ROW_OWNED`, fresh detail, privacy, liked/subscribed flags and current uid.
Owned playlists offer Edit/Edit Info/Sort/Add Songs/Remove; non-owned fresh offer Collect/Uncollect;
liked/Favorites only Select. Stale detail or page changes close stale modes. Writes run one per page
with a 15 s timeout and ignored repeats while busy; failures keep old state with a mapped error or
`Try Again` and never auto-retry. Accepted writes invalidate detail/affected caches and refresh;
failure leaves accepted state. Reorders require matching readback and roll back on mismatch.
Back/logout/auth/kill switch/destroy drop pending requests.

- **List/manage**: Created offers New Playlist (name 1..63 bytes trimmed, then Public/Private) and
  Manage Playlists; Subscribed only manages. New playlists open empty and refresh Created. The
  Add-to-Playlist picker has a synthetic New Playlist row and queued id batches. Manage enters
  selection mode: Created reorders owned non-subscribed non-liked rows only on a complete loaded
  snapshot (drop posts full order, failure rolls back); Delete/Uncollect confirms and batches ids
  (partial failure keeps failed marks). Subscribed cannot reorder; grid/sorted views allow delete/
  uncollect only.
- **Detail/edit**: owned has Select/Edit/Edit Info/Sort + four sorts; non-owned fresh has
  Select + Collect/Uncollect; liked/Favorites only Select. Edit shows marks/drag handles only on a
  fresh complete snapshot (<=1000, not truncated) and posts full order on drop; empty owned lists
  show Add Songs. Edit Info edits Name (1..63 bytes), Description (<=255), Tags (`;`, <=255),
  Privacy and red Delete Playlist; each commits on fresh detail and failure keeps the old value.
  Change Song Sort offers Manual/Added Newest/Oldest/Title/Album/Artist/Keep Unavailable Last and
  posts full `op=update` with readback. Add Songs searches only Songs and toggles membership; track
  sheets add Add to Playlist or red Remove where ownership permits.
- **Limits**: cached rows preserve liked/owned/subscribed/privacy flags; 32-id batches, <=1000 ids
  per snapshot/order.

## List cache

`patch/nelist.c` caches API pages at `/mnt/mmc/.m1plus/ne-lists/<fnv1a32(key)>.lst` via
`m1_card_write` (card required). Format `M1NL4`: bounded header then tab rows; control bytes become
spaces while UTF-8 stays. Old/unknown/corrupt files miss and delete. Limits: 1 MiB/file, 256 files,
16 MiB; trimming drops oldest mtime files and stale temp files. Keys include kind/scope/frame/
artist filters and uid for account kinds; a persisted owner clears another owner's cache. Hits show
immediately; pages older than 300 s refresh in the background (**Refresh Data** forces it), while
offline/failure keeps cache. Paging appends deduped rows and defers saves; likes are not persisted.

## Covers

`patch/necover.c` caches covers at `/mnt/mmc/.m1plus/ne-art/<fnv1a32>-250.jpg`/`-500.jpg` through one
detached serial worker (8 queued requests, 512 KiB/file, 2 MiB total, HTTPS only, no cookie/referer,
atomic writes). Mounted card trims to 1024 files/32 MiB oldest first and rescans once per boot;
background/dark/close drop queued work. `ne_rec_cover`/`ne_rec_thumb` map slot art to big/small
files; `ne_cached_cover_get` serves one 500 px cover per URL from `/mnt/mmc/.m1plus/ne-cache-art/`
(2 MiB cap, shared references, `remove`/`prune`). Failures back off.

## Offline cache

`patch/neaudio.c` owns the 8 GiB audio cache, atomic index, LRU and stream adoption. Settings >
**Cache** chooses While Playing (default) or Off in `/mnt/data/m1plus/netease-cache`; mode changes
save, disable the tap and keep files.

- **Files/index**: `/mnt/mmc/.m1plus/ne-audio/<song_id>.<ext>` (safe id, type or `mp3`); `index` is
  `M1NA2` (<=2048 entries/2 MiB, atomic write). Old `M1NA1` upgrades; malformed entries drop,
  read/OOM keeps files, valid loads remove orphans, failed rewrites delete the new file. Lazy
  touches flush every 60 s (stop/background/mode change/adoption force); failed writes retry at 5 s.
- **Capacity/adoption**: 8 GiB complete + stream `.part` + downloads, 512 MiB/file, 2048 entries,
  32 MiB stream reserve; eviction drops lowest `last_used` then unneeded `saved_seq`, protecting
  current/queue/export ids. Adoption validates done/hash/gen/size/part/duplicate/leading bytes;
  failures delete parts and refund budget.
- **Playback modes**: `patch/neplay.c` starts cached rows locally (`ne_rec_size`/`ne_rec_level`,
  keep-alive skipped); all-cached works offline, uncached offline keeps "Connect to Wi-Fi first".
  While Playing streams through the hciplayer read-only tap ([Stream cache](streamtap.md)); EOF
  adopts, reused entries adopt/clean and skipped partials clean. Off leaves uncached rows remote and
  starts no tap. Stop/logout/mode/source/Radio/kill switch/session deactivation flush LRU, disable
  the tap and clear parts.
- **Isolation**: Cached Songs reads `ne_cache_rows`; export is in [export](neexport.md). NetEase and
  cached paths remain server tracks: `sbs_playing_stream` treats them as streams;
  `sbs_play_record`/`recent_note` skip them; scrobble reports via `ne_api_scrobble`; `m1_scan_dir`
  skips dot folders.

## Downloads

`patch/nedl.c` owns the download queue (state in `/mnt/mmc/.m1plus/ne-dl/index`, atomic
`m1_card_write`, `M1DL1`, reloaded by `ne_dl_boot`). Track sheets/selection enqueue rows; cached or
queued ids skip and trial rows skip with a count toast. Root shows **Downloads** before Cached Songs
while non-empty (`Waiting`, `Downloading N%`, `Paused`, `Failed: <reason>` with Pause/Resume/Retry/
Cancel). One worker transfers one file at a time via fresh URLs and adopts completed files into the
audio cache/index/cover LRU.

Partials live outside `ne-audio` as `<song_id>.part` and `.part.etag` (`NEDLRS1`); resume uses
`Range`/`If-Range` (206 continues; 200/416/bad headers/ETag mismatch/changed size/type restarts).
Pre-body failures keep part/ETag; partial failures keep `.part` for Retry; Pause/Resume continues;
Cancel deletes both. Corrupt index keeps partials; a valid empty index clears orphans. Guard
failures stay queued and retry after 5 s; unknown-size resumes cap at 512 MiB including offset.
Downloads share cache quotas, evict unprotected LRU or refuse "Card is full", keep a 32 MiB
reserve floor, require the card, leave `.part` on clear/eviction, pause active/block new work on the
kill switch, and clear on Sign Out.

## Playback

`patch/neplay.c` bridges NetEase rows to the stock player. A `.scratch` session holds stable slot ids
(`NE_REC_ID_BASE`, <=`NE_QUEUE_MAX` 500) with metadata/art/URL/cache path/local flags/level/type/
size/expiry/like; `ne_rec_ours(rec)` recognizes active session ids.

- **Start/timer**: start APIs refuse kill switch/unmounted card; cached sessions start offline,
  uncached offline keep "Connect to Wi-Fi first". Up to 500 candidates wrap from `start`; cache
  hits fill immediately, uncached rows request an 8-row URL window and later rows stay placeholders;
  trial/invalid rows drop, empty result toasts "Could not prepare stream queue". Resolved windows
  apply Play/Shuffle into `CLASS_ALL_SONGS` and call `pod_start_player` with a copied deque; new
  generation/stop/source/kill switch drops preparation. A 500 ms active/1 s paused/5 s dark timer
  handles URL/Like/Likes/Scrobble/Lyric results while preparing/active and ends when no NetEase
  `REC_ID` remains, source changes, Radio starts or the kill switch trips.
- **URL keep-alive**: while playing or Hook 51 targets the queue (even paused), refresh the next 8
  future slots (2 dark) when pending or older than `min(expiry*500 ms, 600 s)`; <=32 ids/batch, one
  request in flight, >=1.5 s apart. Failures/429 back off 3/8/20/60 s; 301 asks sign-in. Each tick
  applies <=4 updates via `pod_queue_replace_netease`, cancelling preload when the next index
  changes; missing/trial rows remove and skip ahead; old URLs drop gapless preload.
- **Hooks 51/16**: Hook 51 (`ne_start_playqueue`, stock `start_playqueue`) runs stock for kill
  switch/bad index/non-NetEase/local/fresh starts; stale/DIRTY rows force URL refresh and return
  `1`, the timer jumps via the trampoline and notifies Queue
  (`queuepage_netease_jump_complete`); invalid/trial rows remove and jump ahead; failure/expiry
  shows `Try Again`. Hook 16 (`rd_start_player`) stops Radio for local playback and calls
  `so_started()`. Radio/source/cancel/stop clear.
- **Scrobble/queue/likes**: after 30 s continuous play request startplay then play weblog once per
  play (>=10 s apart, silent on failure; no local history/URL/cookies). `ne_queue_add(rows,n,after)`
  inserts via `pod_queue_insert` (`after=1` tail, else next); idle starts a queue. Cached rows insert
  synchronously; uncached use one URL request (`NE_QUEUE_PENDING`/`NE_QUEUE_BUSY`), resolving
  atomically or rolling back via `ne_queue_take_result`; `ne_queue_refusal` rejects Radio/stream/
  folder/DLNA/kill switch. Queue-only sessions need no mode/start; <=500 slots, <=1000 rows.
  `NE_KIND_LIKES` loads deduped ids (<=8192) into a `neplay` hash; `ne_likes_need` fetches once when
  unloaded/idle/no pending (failures back off 30 s, stale fetches retry, pending times out at 60 s,
  auth changes clear state). `ne_like_toggle` updates optimistically and posts the like, rolling back
  with `Try Again`; pending tables are bounded (8 each) and `ne_likes_gen` repaints.

## Lyrics

`patch/nelyric.c` fetches line-synced lyrics through the API worker for hook 49 (`.lrc`), the LVGL
lyrics page or dark wake. Cache hits at `/mnt/mmc/.m1plus/ne-lyrics/<fnv1a32>.lrc` need no request;
otherwise `NE_KIND_LYRIC` fetches `/api/song/lyric`. The worker decodes `lrc.lyric` to UTF-8, keeps
line feeds, caps at 65,532 bytes before a BOM (stock 64 KiB) and writes atomically. `ne_lyric_trim`
keeps <=2048 files/128 MiB, deleting the oldest half except the just-written file; without a card it
retries without queueing/cache.

- **States**: `NE_NOLYRICS`/`NE_AUTH`/`NE_BLOCKED` finish the current play (stock "No lyrics", no
  cache/retry until track change); network/guard/cert/cache-write errors retry 5/15/60 s. Late
  results drop by generation/song id; a late playing-song success reloads from cache. Hook 49 serves
  the cache path to stock's `.lrc` reader for NetEase slots (no embedded tag/online-art; kill switch
  keeps stock), so [lyrics](lyrics.md) owns highlighting, scrolling, seek and fullscreen. Fetched
  playing lyrics call `mclLoadExLyric()`, set `force_refreshflag` and `ly_reload()`. Only
  line-synced `lrc.lyric` is used; cache holds text only and never becomes a library `REC_PATH`.
  Export reuses fetch/cache through `NE_KIND_XLYRIC` ([export](neexport.md)).

## Shared playback UI and isolation

NetEase records have positive `REC_ID`s, so shared surfaces test `ne_rec_ours()` before
Subsonic/local paths:

- **libsrc/covers**: `ls_rec_server` covers NetEase and Subsonic; `ls_rec_cover` serves
  `ne_rec_cover` as `file://<path>` (`*server = 1`, no album cache) for Mini bar, lock screen,
  Vinyl, Control Center and LVGL Now Playing. `np_cover_file` uses `ne_now_cover` (NULL until
  cached); `mb_art_cover`/`lvp_cover` load NetEase covers without local album fallback.
- **LVGL Now Playing**: `lvp_fav`/`lvp_star` use `ne_rec_liked`/`ne_like_toggle`/`ne_likes_gen`
  instead of stock myfav; `lvin_update` adds NetEase File Size and `NetEase Cloud Music (<id>,
  <level>)` from `ne_rec_size`, `ne_rec_song_id` and `ne_rec_level` without URL/token. The More
  sheet dims Add to Playlist/Cover & Lyrics/Delete and refuses those actions for NetEase streams.
- **LVGL Queue/Control Center/Online Art**: Queue rows use `ne_rec_thumb` and `ne_rec_liked` for
  covers/stars and sync on `ne_likes_gen`; queue header star uses the likes state. Control Center
  treats NetEase as a server track (hidden star, no stock myfav writes). `onlineart.c` refuses
  NetEase and HTTP(S) paths (`onlineart_can` returns 0; no local key/folder).
- **Play history**: `sbs_play_record` skips HTTP/NetEase/cache paths for `recentplay`/`oftenplay`;
  `recent_note`/`scrobble.c` exclude local scrobble/listens/Queue History too.

## Limits and known limitations

- Lists: <=1000 rows, paged 50 (30 for podcasts/artists/albums), search 50/category; one page
  request at a time, stale results dropped on navigation/close. Playlist writes: names 1..63 bytes
  trimmed without controls; description/tags <=255 bytes; order JSON bounded; one pending write/
  page (15 s timeout), 32-id batches, no retry.
- Queue: <=500 tracks/start and <=1000-row inserts; URLs 512 B, JSON 2 MiB, 32 ids/batch, covers
  512 KiB/file and 2 MiB/32 MiB cache, 8 queued covers, lyrics 2048 files/128 MiB, list cache 1 MiB/
  file, 256 files/16 MiB, stack 8 frames.
- Likes: <=8192 ids, memory-only per account; Favorites resolves page 0; risk control may fail.
- Offline cache: 8 GiB shared with downloads, 512 MiB/file, 2048 entries, 2 MiB index, 32 MiB
  reserve; download queue 500 entries; audio survives Sign Out outside the library.
- Only plain HTTPS form POSTs; quality is requested and Info shows the returned level. URLs expire
  and refresh only while playing/Hook 51 targets the queue; stale rows wait briefly then show `Try
  Again`; next-URL replacement drops gapless preload. Validation is Unicorn + scripted servers, not
  device timing/audio continuity/throughput.
- NetEase/cache playback never enters local library, Favorites, Recently Played,
  recentplay/oftenplay, Queue History or listening history. Cookie/import/cover data are plain
  text; Sign Out deletes cookies but not network logs or cached audio.
- Excluded: cover upload editing, share/copy link, comments, cloud drive/video/radio playlists and
  recycle-bin restore (no verified API); real-account writes need device confirmation.
