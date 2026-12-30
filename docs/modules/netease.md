# NetEase Cloud Music

**Sources:** `patch/ne*.c`/`ne*.h`, `patch/streamtap.h`; shared branches in `patch/m1plus.c`,
`libsrc.c`, `nowplaying.c`, `bigcover.c`, `queuepage.c`, `pulldown.c`, `playmore.c`, `onlineart.c`,
`lyrics.c`, `radio.c`, `recent.c`, `sbsrc.c`, `scrobble.c`, `setfiles.c`, `viewsort.c`, `rowmenu.c`,
`selmode.c`, `lift.c`; registries/assets `tools/pod*.py`, `tools/mod_icons.py`, `tools/necode.py`;
preview `tools/preview/preview_netease.py`.

Streams from `https://interface.music.163.com` over Wi-Fi (no proxy), opened via **Extras → NetEase
Cloud Music** (`ACT_NEMUSIC`, window `m1plus_nemusic`). Rows/queue records stay separate from local/
Subsonic libraries; audio, list cache and lyrics live under `.m1plus/ne-audio/`, `ne-lists/`,
`ne-lyrics/`. Custom windows `ui/m1plus_nemusic.bin`, `ui/m1plus_nelogin.bin`; cards pages
`m1plus_neset`, `m1plus_netquality`, `m1plus_necache`.

## Quality

`patch/nequal.c` saves digit `0`..`5` in `/mnt/data/m1plus/netease-quality` (missing/invalid `3`,
Lossless). **Audio Quality** (`m1plus_netquality`) offers Standard/Higher/Very High/Lossless/Hi-Res/
Master (`standard`/`higher`/`exhigh`/`lossless`/`hires`/`jymaster`) as `player/url/v1` level. Returned
`level` may differ: `ne_level_label` maps `jyeffect`/**HD Effect**, `sky`/**Immersive**, `vivid`/
**Panorama**, `dolby`/**Dolby**, else returned. Queue keeps level/type + fresh URL (`ne_rec_level`);
Info appends label; Settings shows requested level; failed/trial items drop.

## Sign-in and account

`patch/nelogin.c` owns `m1plus_nelogin` (root "..." Account): black page, Sign In navbar, white 288 px
card at (16, 54) with 270 px QR at (9, 9) (6 px modules, 37 modules, 24 px quiet zone) from
`patch/necode.c` (QR Model 2 v5-L byte, <=106 B, `https://music.163.com/login?codekey=<key>`).

- No saved `MUSIC_U`: requests `/api/login/qrcode/unikey` (`type=3`) in `KEY_LOADING`; guard failures
  show reason with retry/import, send nothing; page timer 250 ms (background off, 1 s dark, no QR work).
- `SHOW_QR` paints card + "Scan with NetEase Cloud Music"; poll `/api/login/qrcode/client/login`
  `key=<unikey>&type=3` <=1/2 s idle: `801` stays, `802` SCANNED, `800`/180 s EXPIRED clears, `-462`/
  `8821`/`8810` BLOCKED; new key/expiry invalidates old poll generation.
- `803` needs `MUSIC_U`, merges whitelist (`MUSIC_U`, `__csrf`, `MUSIC_A`, `MUSIC_A_T`, `MUSIC_R_T`,
  `MUSIC_R_U`, `MUSIC_SNS`, `NMTID`), writes `/mnt/mmc/.m1plus/netease-cookie` atomically (<=2048 B,
  mounted card), bumps auth and verifies account; failures show reason with Sign Out; unmounted saves
  fail (read once mounted); new `MUSIC_U` saves at once, others <=1/60 s.
- **Import Cookie** reads `.m1plus/netease-cookie-import.txt` (<=16 KiB, optional `Cookie:` prefix, `;`
  pairs), verifies `/api/nuser/account/get`; replaces session/deletes file only on success; bad files
  stay showing "Import failed" (or guard).
- Session shows nickname, VIP/Standard, **Sign Out**; confirm (`Sign out of NetEase Cloud Music?`) calls
  `/api/logout`, stops playback, clears downloads, deletes cookie/.tmp, resets jar to device cookies,
  bumps auth, clears list cache; closing keeps confirmed logout. **Refresh QR Code**/**Scan Again**
  starts fresh key; import/retry stay on errors.
- Jar has base device cookies (`_ntes_nuid`, `deviceId`, `WNMCID`, `_ntes_nnid`, `NMTID`), created once;
  cookie/import/ne-art hold private data plain text; logs/toasts never print cookies/signed URLs.

## API worker

`patch/neapi.c` runs one detached serial worker on demand (8-slot queues, one request at a time); only
it calls `net_perform`/curl/`pcjson`/`neparse`; UI takes via `ne_api_take`/`ne_api_take_kind`
(`NE_KIND_DL_URLS`). POSTs use cookie jar, `os=pc; appver=3.1.17.204416`, iPhone UA, `Referer:
https://music.163.com`, `NET_FAIL | NET_HTTPS | NET_NODOWNGRADE | NET_NOFOLLOW`, 10 s connect/25 s
total (8 s scrobble), 2 MiB JSON, 32 ids/batch; redirects fail, cookies stay on host. Kill switch
refuses guard/enqueue/step; `ne_api_drop` cancels jobs/results/in-flight; URL form 4096 B; key/poll
strip login cookies (device stay); logout identifies then clears jar; `ne_auth_gen` bumps on login/
import/logout. Results claim by kind/gen (oldest evicted; stale dropped on navigation/close/gen change).
Errors: `NE_NOWIFI`/`NE_NOCLOCK`/`NE_NOCERT`/`NE_CERT`/`NE_AUTH`/`NE_BLOCKED` (301/account mismatch,
`-462`/`8821`/`8810`)/`NE_ERR`. Endpoints:

| Purpose | Endpoint | Form / answer |
|---|---|---|
| QR key / poll | `/api/login/qrcode/unikey`, `/client/login` | `type=3`; `key=<unikey>&type=3`; code 800/801/802/803, cookies on 803 |
| Account / logout | `/api/nuser/account/get`, `/api/logout` | none; `profile.userId`/`nickname`/`vipType`/`account.id` |
| Lists | `/api/personalized/playlist`, `/api/v3/discovery/recommend/songs`, `/api/toplist` | `limit=30&total=true&n=1000`; none; `list[]` (`id`/`name`/`updateFrequency`/`coverImgUrl`) |
| Artists | `/api/v1/artist/list`, `/api/artist/<enc id>`, `/api/artist/albums/<enc id>` | `type/area/initial` + `limit=30&offset` (paged; initial `-1` Popular, `65..90` A–Z, `0` #); none `hotSongs[]`; `limit=30&offset` `hotAlbums[]` |
| Search / user playlists | `/api/search/get`, `/api/user/playlist` | `s=<query>&type=1/1000/10/100&limit=50&offset` (paged), `result`, `hasMore`/`more`; `uid=<id>&limit=50&offset` (paged) |
| Playlist detail / recently played | `/api/v6/playlist/detail`, `/api/play-record/song/list` | `id=<id>&n=1000` + `ne_playlist_info_t`; `limit=1000` |
| Albums/podcasts | `/api/album/sublist`, `/sub`, `/unsub`, `/api/v1/album/<id>`, `/api/djradio/get/subed`, `/api/djradio/hot/v1`, `/api/dj/program/byradio` | `limit=50/30&offset` (paged); `id=<id>&t=1`; `id=<id>`; none; `radioId=<id>&limit=50&offset` |
| Stream URLs | `/api/song/enhance/player/url/v1` | `ids=<url-encoded json list>&level=<level>&encodeType=flac`; <=32 ids |
| Like / liked / scrobble / lyrics | `/api/radio/like`, `/api/song/like/get`, `/api/feedback/weblog`, `/api/song/lyric` | `alg=itembased&trackId=<id>&like=true\|false&time=3`; `uid`, `ids[]` (0/invalid skipped, cap 8192); `logs=<url-encoded json>` (startplay then play); `id=<song id>&lv=1&kv=1&tv=-1`, `lrc.lyric` (empty = none) |
| Playlist tracks | `/api/playlist/manipulate/tracks` | `op=add\|del&pid=<id>&trackIds=<JSON array>&imme=true` (32 ids); `op=update&pid=<id>&trackIds=<numeric JSON array>&imme=false&ex=false` (200/514/518 await readback); `csrf_token` |
| Playlist create/delete | `/api/playlist/create`, `/api/playlist/delete/?pid=<id>` | `name` (1..63 B trimmed, no control), `privacy=0/10`, `type=NORMAL`, `subType=NORMAL`, `csrf_token`; `id`/`playlist.id`; delete empty body, no csrf, code 200 |
| Playlist meta | `/api/playlist/update/name`, `/desc/update`, `/tags/update`, `/update/privacy` | `id`, `name` (1..63 B)/`desc` (<=255 B)/`tags` (`;` <=255 B)/`privacy=0/10`, `csrf_token`; code 200 |
| Playlist subscribe/order | `/api/playlist/subscribe`, `/api/playlist/unsubscribe`, `/api/playlist/order/update` | `id`, `csrf_token` (Cookie drops `os=pc`, device stay); `ids=<numeric JSON array>`, `csrf_token` (complete non-liked owned ids) |

Row parsing (`neparse.c`) bounds strings (`NE_ID` 32, `NE_TITLE`/`NE_SUB` 128, `NE_ART` 256,
`NE_URL_MAX` 512) and rows (`NE_ROWS_MAX` 1000, `truncated`), skipping invalid ones. Charts map `list[]`
(`artistToplist` ignored); artists join `alias[]`, `img1v1Url` then `picUrl`; `hotSongs`/`hotAlbums`
parse songs/albums (4-digit UTC year from `publishTime`); playlists carry `playCount`/`trackCount`,
albums `playCount`/`year` (bounded, invalid 0). Search uses `result.songs`/`playlists`/`albums`/
`artists[]` + `hasMore`/`more` (cover/creator/count, artist alias/`img1v1Url`/`picUrl`); Recently
Played dedupes ids. Playlist rows carry `NE_ROW_LIKED`/`OWNED`/`SUBSCRIBED` (`specialType == 5` first
in Created; Created keeps owned, Subscribed keeps subscribed by uid). Detail fills `ne_playlist_info_t`:
name, description, tags joined `;`, privacy, track_count, subscribed, owned (`creator.userId` == uid,
not subscribed), complete `trackIds` snapshot (<=1000 unique valid ids, count == trackCount) with
`added_at` (`at` ms -> s, missing/overflow 0), `unavailable` (`privileges[].st < 0`, missing
available); any defect leaves `complete=0` (never cached). Create parses top-level `id` else
`playlist.id`. URLs stay `http(s)` on NetEase hosts (`music.126.net`, `music.163.com`, `126.net`,
`163.com`, `netease.com`), no controls/whitespace/userinfo/`|`/`{`/`}`/`#`, <512 B, item 200; trials
filter at playback.

## Browsing (`m1plus_nemusic`)

`patch/nepage.c` paints in `EVT_AFTER_PAINT`; 250 ms timer (background off; 1 s dark, no UI work)
clears lists, takes API kinds, repaints (session timer drives `ne_play_step` while active). Navbar:
Back, small title, `...`, Now Playing; `m1_fit` cuts titles 296/156 px. 8-frame stack (kind/title/id/
query/scroll/gen/area/type/initial/pick/add target); **Back** closes sheet/popup first, else pops/
restores/reloads (root closes). Menu rows: 24 px icon x 16, text x 56, hairline/chevron; cover rows:
40 px tile x 8, text x 56; track rows: 20 px white title/18 px grey sub at `LIST_TITLE_Y`/`LIST_SUB_Y`,
64 px pitch, VIP/TRIAL badges, `...` zone. Liked song rows reserve 16 px + 10 px grey `sg_star` after
fitted title; `np_likes_step` syncs on `ne_likes_gen`. Play/Shuffle, scan/import and hidden controls
use shared assets.

- **Roots**: logged out: title, "Sign in to NetEase Cloud Music", **Scan with NetEase Cloud Music**/
  **Import Cookie**, **Cached Songs**, popup Scan/Settings, no account. Logged in: account line,
  **Recommendations**, **Charts**, **Artists**, **Search**, **Podcasts**, **My Music**, **Cached
  Songs**, popup **Account**/**Refresh Data**/**Settings**. Search opens keyboard; account loads once/
  session; login/logout resets. **Settings** (`m1plus_neset`): both states; **Audio Quality**/**Cache**
  pickers note "Caches played songs on the card, up to 8 GB.".
- **Search**: Root row keyboard with last query; navbar field 201 px radius-18 capsule 9 px from Back/
  Now Playing (18 px, magnifier, inner clear); title/`...` hide, Now Playing standalone. Fixed 26 px
  pills (Artists default/Albums/Songs/Playlists; selected #E5E5EA/dark, unselected #1C1C1E/white).
  `/api/search/get` `type=1/1000/10/100`, `result.*`, 50 paged/cap 1000; keys
  `id=search-<category>-<fnv1a32(query)>`; switching clears rows/offset/gen, errors retry, empty `No
  Results`; Back restores; only Songs shows Play/Shuffle, `ne_select`, sheet/likes.
- **Cached Songs** (`NP_CACHED`→`NP_CACHED_ALBUMS`→`NP_CACHED_TRACKS`): artist→album→song groups from
  `ne_cache_rows`, no API/spin; `...`: Select, Settings/Clear All (non-empty root)/Recent/Most Played/A–Z
  (reset on reopen), order `last_used`/`play_count`/case-insensitive name (`Unknown` last); counts/cover;
  Play/Shuffle follow sort, Remove updates groups; footer `N songs · M MB`; Move in [export](neexport.md).
- **L1 pages**: **Recommendations** (`NP_REC_L1`): Recommended Playlists (personalized; title/copywriter/
  count), Daily Recommendations. **Podcasts** (`NP_POD_L1`): My Subscriptions/Discover Podcasts ->
  programs, playable id `mainTrackId` (or `mainSong.id`). **My Music** (`NP_MY_L1`): Favorites, Recently
  Played, Created Playlists, Subscribed Playlists, Albums; **Favorites** opens `specialType == 5`
  (known id direct; else Loading + `/api/user/playlist` page 0 resolving `NE_ROW_LIKED` as `Favorites`;
  mapped errors/retry; no stars; prunes unliked when liked set loads, failed unlike rolls back). **Charts**
  (`NP_CHART_L1`): Official/Other open `/api/toplist` (Official IDs `19723756`/`3779629`/`2884035`/
  `3778678`; Other excludes), rows open tracks; Back reloads/restores/caches.
- **Artists** (`NP_ARTISTS`): non-sticky filters area (`-1` All, 7/96/8/16/0 Chinese/Western/Japanese/
  Korean/Other), type (`-1` All, 1/2/3 Male/Female/Group), initial (`-1` Popular, 65..90 A–Z, 0 #);
  16 px chips 26 high 28 pitch x 5..315, `label_chip_on`/`off`, `label_badge` 12 px; area/type stretch,
  initials wrap compactly. Rows start `54+rows*28+2`: 52 px, 40 px cover x 8, name x 56, chevron/hair.
  Paged `limit=30` cap 1000; filter tap resets/keeps others (reselect no-op), Back restores; artist opens
  L1 Hot Songs/Albums; `ne_api_artists` refuses bad filters. Hot Songs non-paged `/api/artist/<id>` with
  pills/badges/sheet/likes; Albums paged name/year (blank if absent) -> `NP_ALBUM_TRACKS`.
- **Lists**: cache-first; miss shows `label_status` "Loading…" + `ne_spin`; empty "No Results", failures
  mapped (tap retries). >1000 rows show **Showing first 1000 tracks** (charts: **... charts**; Official
  no caption). Track lists Play/Shuffle in display order; stale results drop on Back/close/gen change.
  Paged scopes fetch `limit/offset` (50; 30 podcasts/artists/albums) near bottom/short content, one at
  a time; append dedupes/keeps scroll; Created/Subscribed empty pages advance; footer Loading/error (tap
  retries); `hasMore`/`more` or short page ends; cap 1000. Chart/hot songs non-paged; load/Back/level
  changes reset offset/restore clamped scroll; stale/refreshing/offline cached lists suppress paging.
- **View/sort/A-Z**: playlist/album/song lists open shared `...` card (x 214, `patch/viewsort.c`);
  non-sortable pages keep popup/title ends 214. Playlists/albums: Grid/List + Default/Title/Tracks/Plays
  (albums: Default/Title/Artist/Year; Artist→Albums hides Artist); song lists: Select + Default/Title/
  Artist/Album; album tracks: Select + Add/Remove My Albums (2 action slots, no card Download; album
  sub/unsub endpoint, toast, cache clear). Default API order (no direction line); Title/Artist/Album
  toggle A–Z↔Z–A, Tracks/Plays Most↔Fewest First (missing 0), Year Newest↔Oldest First; missing text/
  year last both ways; count/year ties Title A–Z then API order, song ties API order. View/sort per
  group is page memory only (shared across Back/subpages, reset on reopen/login/logout). `np.rows` stays
  API order; `np.order` maps display positions for paint/hit/menu/activation/like/Play/Shuffle/selection
  and playback copies in display order; sort resets scroll, paging re-sorts. Playlist/album Grid default:
  two 144 px covers (x 12/164), localized `%d track(s)` sub when playlist `track_count > 0` else `sub`;
  Grid↔List keeps first visible row. List+Title enables A-Z sections, pinned header, rail/bubble
  (`patch/azlist.c`, `cc_name_initial`, Z–A mirrored, `#` last); rows `az_row_y`/`az_rows_end` +24 and
  `az_inset` 26 px with rail; headers/pinned band dead taps; rail tap/drag jumps section; Grid has none.
- **Selection mode** (cloud song/program lists, Cached Songs move-only ([export](neexport.md)),
  Downloads out): Select (card/popups/search `ne_select`) enters `m1_sel`: ×, `Select Items`/`%d
  Selected`, Select All/Deselect All pill, bottom `ne_bar` 5 slots Download/Next/After/Add/Remove (Cached
  Songs: **Move to Folder**; N/A hidden/off; Remove owned/Favorites); sort/`...`/Now Playing/pills hide,
  menus close, paging pauses. Song/program rows get 26 px marks, marked rows faint fill/shift
  `SG_SEL_COL`; taps toggle, Select All marks loaded, Back/× restores; actions exit. Download skips
  TRIAL (`Skipped 1 song`/`%d songs`), queues rest via `ne_dl_add`; Play Next/After `ne_queue_add` in
  display order. Add to Playlist posts `op=add` 32-id batches (picker `pick=1`), toast `Added to
  Playlist`/`Try Again`, invalidates caches; Remove posts `op=del`, toast `Removed from Playlist`/`Try
  Again`, refreshes/invalidates playlist, Favorites clears likes via `ne_likes_forget`; failure restores
  marks. Like/Unlike single-row/Now Playing; memory-only.
- **Covers/row menu**: row art via `necover.c` into tile (placeholder until landed); menu rows bundled
  `pod_ic_*`. `rowmenu_bind_album`/`rowmenu_bind_popup` build sheet/account popup. Play Now
  `ne_play_start`; Like/Unlike `ne_like_toggle` (`NE_LIKE_REC_ID` `0x7e000000`, song id in `REC_NAME`,
  pending <=8, rollback `Try Again`, unified with liked set). Song/program rows add Play Next/After
  between Like and Download when `ne_queue_refusal()==0`; Downloads Pause/Resume/Retry + Cancel;
  Download label/state follows `ne_rec_liked`/state, first success on page tick; async queue results via
  page timer. Playlist track sheets append Add to Playlist / red Remove from Playlist.

## Playlist operations

Playlist operations (`patch/nepage.c`, `neapi.c`, `neparse.c`) are API/cache/page-memory only (never
local SQLite, playlists, Favorites, pins, library, view/sort files or stock playlist actions).

- **Ownership/writes**: `NE_ROW_OWNED` (or fresh detail `owned`, not liked/Favorites) offers Edit/Edit
  Info/Sort/Add Songs/Remove; non-owned fresh offers Collect/Uncollect; liked/Favorites only Select.
  One pending write per page (15 s timeout); repeats ignore while busy; failure keeps old state and
  toasts mapped guard/auth/blocked or `Try Again`, no retry. Accepted writes invalidate detail and
  playlist list caches (Created/Subscribed, Personalized, Search Playlists) and refresh; failed refresh
  keeps accepted state, never resends. Track reorder needs matching readback (200/514/518 starts forced
  detail; mismatch restores old order/marks + `Try Again`); Back/logout/auth/kill switch/destroy drops
  pending state.
- **List actions/picker**: list-plus (x 168) on Created/Subscribed opens action card (Created: New
  Playlist | Manage Playlists `vs_glass2`; Subscribed: Manage Playlists `vs_glass1`), exclusive with
  `...`. New Playlist: keyboard (1..63 B trimmed) -> Public/Private card (Public default, pick commits
  `privacy=0/10`); success opens new empty playlist + refreshes Created, failure `Try Again` stays.
  Picker (`NP_MY_CREATED` `pick=1`): list rows, standalone Now Playing, no `...`/list-plus; synthetic
  row 0 **New Playlist** (dark plus tile, no count/checks, uncached/unselectable) then adds carried ids
  via `ne_api_playlist_edit`; all success -> `Added to Playlist` + close, failure `Try Again` stays.
- **Manage Playlists** (`NP_MY_CREATED`/`NP_MY_SUBSCRIBED`): resets sort to Default, enters `m1_sel`
  (×, `Select Items`/`%d Selected`, Select All/Deselect All; list-plus/`...`/pills/Now Playing hidden).
  List rows shift `SG_SEL_COL`, 26 px marks, faint fill/hairline; grid marks cover corner; Favorites
  unmarked/no handle/not in order payload. Created list + Default + fully loaded (`!page_more`, not
  truncated, <=1000, auto-fetch remaining) shows 20 px handles; drop moves rows/marks and posts complete
  non-liked owned ids (`ne_api_playlist_order`; failure rollback + `Can't reorder playlist`). Subscribed
  has no handles/order. Bottom glass pill Delete/Uncollect dim without marks; confirm `Delete Playlist?`/
  `Uncollect Playlist?` or `%d playlists?`; marked ids one per request; all success toasts `Playlist
  Deleted`/`Playlists Deleted` or `Uncollected`/`Uncollected Playlists`, exits/top/clears/refreshes;
  partial failure `Try Again`, keep failed marks. Grid/non-Default sort: delete/uncollect only; Back
  exits.
- **Detail card/edit mode**: `...` offers owned Select/Edit/Edit Info/Sort + four sorts on eight-row
  `vs_glass8`; non-owned fresh Select + Collect/Uncollect (`vs_glass6`; confirm Uncollect, toasts
  `Collected`/`Uncollected`, invalidates caches); liked/Favorites only Select. Cached flags restore
  owned/subscribed/privacy; metadata/snapshot actions force detail Loading/retry; incomplete/>1000
  refuses `Playlist is too large`. Empty owned playlist shows Add Songs row (dark tile + plus); non-owned
  stays `No Results`. **Edit mode** hides pills/`...`, enters `m1_sel` with ✓, `%d Selected`/`Select
  Items`, Select All; rows get marks/faint fill and handles when fresh complete snapshot matches rows
  (`complete==1`, <=1000, not truncated); drag moves rows/marks in memory, posts full
  `ne_api_playlist_tracks_order`, readback keeps marks by id/scroll, failure rolls back + `Try Again`.
  Bottom bar Delete (red trash, dim without marks; confirm Remove 1/`%d` songs from this playlist?,
  32-id `op=del`, toast `Removed from Playlist`, refresh stays Edit/clears marks; failure restores) | +
  (Add Songs; returns with Edit/marks by id, new songs last). Back/✓ exits, drops pending.
- **Edit Playlist Info** (`NP_PLAYLIST_INFO`): large title; rows Name, Description, Tags, Privacy, red
  Delete Playlist (fresh detail required, else forced Loading/retry; rows disabled during write). Name
  keyboard `Rename Playlist` (1..63 B trimmed, same no-op); Description `KB_LONG` (<=255 B, empty `Add a
  description`); Tags `Separate tags with ;` (`KB_LONG`, <=255 B, trims/dedupes/empties, empty `None`);
  Privacy Public/Private card (current highlighted, other commits `0/10`); each commits immediately,
  success updates row/frame titles/caches + background refresh, failure keeps old value + `Try Again`.
  Delete Playlist confirms `Delete Playlist?`, deletes, pops info+detail, refreshes, toasts `Playlist
  Deleted`; failure stays. Navbar Back + Now Playing only.
- **Change Song Sort** (`NP_PLAYLIST_SORT`): large title; rows Manual Sort, Added Newest First, Added
  Oldest First, By Song Title, By Album, By Artist, Keep Unavailable Songs Last; fresh complete snapshot
  required (else forced detail; incomplete/>1000 toasts `Playlist is too large`, no rows). Manual enters
  Edit mode; others compute full new order (missing added_at/names last, ties API order, `cc_name_keys`/
  `cc_key_cmp`, unavailable `privileges[].st < 0` last, same set); unchanged returns without request,
  else posts full `op=update` + readback match (failure rollback + `Try Again` stays); success closes
  with new API order. Back restores saved rows.
- **Add Songs/row menu**: Add Songs search (`NP_SEARCH_RESULTS` + `add_pid`) uses only NetEase
  `/api/search/get` Songs (`type=1`); frame title `Add to <name>`; navbar shows glass ✓ + search field,
  no title/chips/pills/Now Playing; rows start under navbar, hide `...`, show 24 px white circle-plus
  (not member) or grey circle-check (member; inert); tap posts single-id `op=add`, success adds
  membership + `Added to Playlist`, failure keeps plus + `Try Again`; complete snapshot required (else
  `Playlist is too large`); Back restores Edit/marks and refreshes. Song sheets append **Add to
  Playlist** (picker with that id); owned non-liked playlist track sheets add last red **Remove from
  Playlist** (no confirm, single `op=del`, toast `Removed from Playlist`, refresh keeps scroll, failure
  restores; Favorites/others omit).

## List cache

`patch/nelist.c` caches API list pages at `/mnt/mmc/.m1plus/ne-lists/<fnv1a32(key)>.lst` (atomic
`m1_card_write`, card required): `M1NL4\t<first_n>\t<first_more>\t<more>\t<offset>\t<truncated>\t<row_count>\t<saved>\t<detail_flags>\t<key>\n`
then tab rows (`kind`, `flags`, `duration_ms`, `play_count`, `track_count`, `year`, `id`, `title`,
`sub`, `album`, `art`); `detail_flags` (detail scope only: `NE_ROW_OWNED`, `NE_ROW_SUBSCRIBED`,
`NE_DETAIL_PRIVATE` 64) carries cached ownership/subscription/privacy, other scopes write 0; old
`M1NL3`/`M1NL2`/invalid/empty/wrong-key/corrupt files delete (miss); control bytes become spaces, UTF-8
stays. Limits: 1 MiB/file, 256 files, 16 MiB; saves trim oldest mtime, remove stale `.lst.tmp`, count
bytes; mutex-serialized; unreadable files miss; failed writes write nothing; separate from audio/cover
caches.

- **Key/owner**: key = `kind`, API scope, frame id (search category+query), artist `area/type/initial`,
  plus `uid` for 7 account kinds (Recommended Playlists, Daily, My Subscriptions, Recently Played,
  Created/Subscribed, Albums); public lists omit uid. Login/import persist `/ne-lists/owner`; another
  owner clears cache; account saves need matching owner (no uid/owner misses until account arrives).
  Sign Out clears in `neapi`; page also clears on logout.
- **Open/refresh/paging**: hit fills rows/paging at once; <=300 s old serves cache (**Refresh Data**
  forces page 0), older refreshes page 0 in background. Offline/guard/failure keeps cached rows; miss
  keeps Loading/error. Refresh compares filtered/truncated page 0 with `first_n`/`first_more`/`more`:
  equal keeps rows/scroll/file, different replaces/resets/rewrites; empty cached rows valid. Cached
  detail hits fill rows + cached flags; fresh detail results update flags saved with that detail file.
  Stale/refreshing cached views suppress `np_request_more`; equal refresh resumes, different restarts.
  Offline guard paging errors quiet/retry 30 s; misses show error footer tap retry. Next pages append
  deduped; saves defer 2 s and flush on leave/background/close (failed saves dirty/retry), keeping
  first-page fields. Back/close/gen drops stale results; likes not persisted.

## Covers

`patch/necover.c` caches covers at `/mnt/mmc/.m1plus/ne-art/<fnv1a32>-250.jpg`/`-500.jpg`;
`ne_cover_get(url, big, path, cap)` returns `1` cached, `0` queued, `-1` invalid/non-HTTPS/60 s backoff.
HTTPS fetches (`NET_NODOWNGRADE`, no Cookie/Referer) add `param=250y250`/`500y500`; one detached serial
worker queues 8, caps 512 KiB/2 MiB, rejects `text/html`, writes atomically; mounted card trims 32 MiB/
1024 files (oldest first, rescanned once per boot/limit); background/dark/close drop queued general
covers. `ne_rec_cover`/`ne_rec_thumb` map slot art to big/small files; cached slots use cached cover.
Cached covers: `/mnt/mmc/.m1plus/ne-cache-art/<fnv1a32(url)>.jpg`, one 500 px file per URL shared by
entries (own backoff, 2 MiB cap, no `ne-art` trim); `ne_cached_cover_get` mirrors `ne_cover_get`,
missing 500 px copies copy without fetch, `remove` deletes one, `prune(urls,n)` drops unreferenced files/
`.tmp` at load; dark While Playing requests cached cover first.

## Offline cache

`patch/neaudio.c` owns audio cache, atomic index, LRU eviction, stream adoption. `ne_cache_mode()/
ne_cache_set()/ne_cache_mode_key()` back Settings > **Cache** (`ACT_NECACHE`, picker `m1plus_necache`/
`ACT_NECACHESET`: Playing default `1`, Off `0`); `/mnt/data/m1plus/netease-cache` holds one digit
(missing/invalid/old `2` read While Playing); mode changes save, disable tap, keep files.

- **Files/index**: `/mnt/mmc/.m1plus/ne-audio/<song_id>.<ext>` (safe ASCII id, lowercased type 1..7
  chars or `mp3`); `index` (`M1NA2 <next_seq>` tabs `last_used`, `saved_seq`, `size`, `duration_ms`,
  song id/metadata/art, `level`, `type`, `play_count`; <=2048 entries/2 MiB) via `m1_card_write`; old
  `M1NA1` loads (`play_count=0`) and upgrades; malformed/duplicate/mismatched entries or bad headers
  drop; read/OOM keeps files; valid load removes orphans; failed rewrite deletes new file. UI thread;
  unmounted card reads empty/deletes nothing; lazy touches flush 60 s (stop/background/mode change force;
  adoption once), failed writes retry at 5 s.
- **Capacity/adoption**: 8 GiB `NE_AUDIO_MAX` (complete + stream `.part` + download), 512 MiB
  `NE_AUDIO_FILE_MAX`, 2048 entries, stream reserve 32 MiB; `cache_make_room` drops lowest `last_used`
  then `saved_seq` protecting current/queue/export ids ([export](neexport.md)); `ne_cache_rows` heapsorts.
  `ne_cache_adopt_stream`/`_download` validate done/URL/hash/gen/size/part/duplicate/leading bytes (`<`/
  `{`/`[` reject); failures delete parts (refund budget), short `.done` retries; `ne_cache_cancel` clears
  tap; cleanup removes cover unless shared; UI state `.scratch`.
- **Playback modes** (`patch/neplay.c`): slots hold cache flags/path/metadata; cached starts offline
  (`ne_rec_size`/`ne_rec_level`, keep-alive skips local); all-cached needs no Wi-Fi, uncached offline
  keeps "Connect to Wi-Fi first". **While Playing**: stream uncached while hciplayer read-only tap
  copies bytes via control file into `ne-stream/*.part` ([Stream cache](streamtap.md)); EOF auto-adopts,
  reused entries adopt/clean, skipped partials clean on disable. **Off**: cached local, uncached remote,
  no tap/new cache; Cached Songs uses `ne_play_start_cached`. Stop/logout/mode/source/Radio/kill switch/
  session deactivation flush LRU, disable tap, clear parts.
- **Cached Songs/isolation**: Browsing reads `ne_cache_rows` (max 2048); export in [export](neexport.md).
  Session records stay server tracks even with cache `REC_PATH`; `sbs_playing_stream` true for NetEase/
  cache; `sbs_play_record`/`recent_note` skip HTTP/NetEase/cache; scrobble notes non-local (no log/
  listens/Queue History), online scrobbles call `ne_api_scrobble`; `m1_scan_dir` skips dot folders.

## Downloads

`patch/nedl.c` owns explicit offline download queue (`NE_DL_MAX` 500 entries). Track row sheet adds
**Download**/**Pause Download**/**Resume Download**/**Retry**/**Cancel Download** by state; selection
mode **Download** queues marked rows skipping TRIAL rows with skip-count toast; non-sortable track popup
**Download** queues every playable row; root **Downloads** (before Cached Songs while non-empty) opens
`NP_DOWNLOADS` showing `Waiting`, `Downloading N%`, `Paused`/`Failed: <reason>` with same actions. Adding
skips cached/queued ids, toasts "Downloading 1 song"/"Downloading %d songs".

- **Queue/resume**: `/mnt/mmc/.m1plus/ne-dl/index` (`M1DL1 1`, atomic `m1_card_write`; active reloads
  queued via `ne_dl_boot`) persists state. One worker transfers one file; `ne_dl_step` takes
  `NE_KIND_DL_URLS` fresh URLs at saved quality, updates progress, adopts completions. Files stay
  outside `ne-audio`: `<song_id>.part` and `.part.etag` (`NEDLRS1\0`: id + quoted/unquoted ETag).
  Resume sends `Range`/`If-Range`; 206 continues, 200/416/bad headers/ETag mismatch/changed size/type
  restart. Pre-body failures keep part/ETag; partial failures keep `.part` for Retry; Pause/Resume
  continues; Cancel deletes both; completion adopts into `ne-audio` index/cover/LRU. Corrupt index keeps
  partials; valid empty 8-byte index loads empty clearing orphans. Guard failures (`NE_NOWIFI`/
  `NE_NOCLOCK`/`NE_NOCERT`) stay queued, retry after 5 s; unknown-size resumes cap at 512 MiB incl offset.
- **Quota/guards**: `.part` + known remaining share 8 GiB `NE_AUDIO_MAX`/512 MiB `NE_AUDIO_FILE_MAX`;
  `ne_cache_download_cap` evicts unprotected LRU or refuses ("Card is full"); 32 MiB `NET_RESERVE_KB`
  floor; card required; `ne_cache_clear`/eviction leave `.part`; kill switch pauses active and blocks
  new starts; Sign Out (`ne_dl_clear`) clears queue/parts; isolated (no library/history/scrobble/Subsonic).

## Playback

`patch/neplay.c` bridges NetEase songs to stock player without changing stock queue format. Bounded
`.scratch` session table holds stable slot ids (`NE_REC_ID_BASE = 0x60000000`, stride `0x100000`,
rotated, <=`NE_QUEUE_MAX` 500) with song metadata/art/URL (`NE_URL_MAX` 512)/cache path/local flags/
level/type/size/expiry/like; `ne_rec_ours(rec)` recognizes only active session ids.

- **Start/timer**: `ne_play_start`/`ne_play_start_cached` refuse kill switch/unmounted card; uncached
  offline keeps "Connect to Wi-Fi first", cached starts offline. Keeps <=500 candidates wrapping from
  `start`, fills cache hits; uncached rows request first 8-row URL window (saved quality), later rows
  placeholders; trial/invalid drop, none toasts "Could not prepare stream queue". Resolved windows
  apply Play/Shuffle, `CLASS_ALL_SONGS`, target by stable `REC_ID`, call `pod_start_player` with copied
  deque; new generation/stop/source/kill switch drops preparation. Session timer (500 ms active/Hook
  51, 1 s paused, 5 s dark) runs only while preparing/active, takes URL/LIKE/LIKES/SCROBBLE/LYRIC
  results, keeps session while any NetEase `REC_ID` remains, ends on source replace/no rows/Radio/kill
  switch; `ne_play_stop` ends explicitly.
- **URL keep-alive**: while playing/Hook 51 target (even paused), refresh next 8 future slots (2 dark)
  pending or older than `min(expi*500 ms, 600 s)` via `ne_api_urls` (<=32, nearest first, one in flight,
  >=1.5 s apart); failed/429 backs off 3/8/20/60 s, 301 asks sign in. Each tick applies
  `NE_APPLY_MAX=4` via `pod_queue_replace_netease` (cancels preload when `pos+1` changes); missing/
  trial removes row + skips ahead; old URLs drop gapless preload.
- **Hooks 51/16**: Hook 51 (`ne_start_playqueue`, stock `start_playqueue` `0x4e4c00`, `START_PLAYQUEUE`
  pins, trampoline at +12) runs stock for kill switch/bad index/non-NetEase/local/fresh; stale/DIRTY
  rows force URL refresh and return `1`, UI timer jumps via trampoline at live index and notifies Queue
  (`queuepage_netease_jump_complete`); invalid/trial remove + jump ahead; failure/expiry `Try Again`;
  Radio/source/cancel/stop clear; reads+takes lock only, never UI. Hook 16 (`rd_start_player`,
  `mclStartPlayer` `START_PLAYER`): stops Radio for local, clears markers, calls `so_started()`.
- **Scrobble/queue insert**: after 30 s continuous play requests `ne_api_scrobble` (startplay then play
  weblog), once/play and >=10 s apart; pause/switch resets; failures silent, no local history/URL/cookie;
  `scrobble.c` non-local (`sc.local=0`, title/artist/album only, no listens/Queue History). `ne_queue_add
  (rows,n,after)` inserts via `pod_queue_insert` (`after=1` tail, else after current; idle starts via
  `ne_play_start`); cached rows synchronous; uncached one URL request (`NE_QUEUE_PENDING`, then
  `NE_QUEUE_BUSY`) resolves atomically else rolls back with `ne_queue_take_result` toast;
  `ne_queue_refusal` rejects Radio/stream/folder/DLNA/kill switch. Queue-only sessions need no
  mode/start; slots <=500, insert <=1000, no partial rows; full/memory/busy refuse; isolated.
- **Likes**: `NE_KIND_LIKES` (`ne_api_likes(uid,gen)`) loads deduped ids (<=8192) into `neplay` hash.
  `ne_likes_need(uid)` fetches once when unloaded/idle/no pending; failures back off 30 s, stale
  fetches discarded/retried, pending timeout 60 s; offline sends nothing. Unknown = unliked; auth-gen
  clears state. `ne_like_toggle` updates set/slots/browse optimistically, posts `/api/radio/like`, rolls
  back with `Try Again` on failure (separate 8-entry playback/browse pending tables; browse rollback
  survives session end); `ne_likes_gen` repaints. Offline/blocked/no slot refuses.

## Lyrics

`patch/nelyric.c` fetches line-synced lyrics through API worker (`ne_lyric_step`): requested by hook 49
(`.lrc`), lyrics page or dark; clearing wish stops retries. Cache hit at
`/mnt/mmc/.m1plus/ne-lyrics/<fnv1a32>.lrc` (hook 49, UI thread) needs no request; else `ne_api_lyric`
queues `NE_KIND_LYRIC` to `/api/song/lyric`. Worker decodes `lrc.lyric` to UTF-8 keeping line feeds,
whitespace/missing -> `NE_NOLYRICS`, caps 65,532 bytes before BOM (stock 64 KiB), writes atomically
(`m1_card_write`, mounted card). `ne_lyric_trim` keeps max 2048 files/128 MiB, deletes oldest half
(looping mtimes, never just-written file via `ne_lyric_trim_keep`); without card retries without
queueing/cache.

- **States/reading**: `NE_NOLYRICS`/`NE_AUTH`/`NE_BLOCKED` mark done for that play (no cache/retry until
  track change; stock "No lyrics" stays); network/guard/cert/cache-write errors retry 5, 15, 60 s while
  guard allows. Late results ignored by gen/song id; late playing-song success reloads from cache. Hook
  49 serves cache path to stock's local `.lrc` reader for NetEase session record (no embedded-tag/
  online-art; kill switch keeps stock), so [lyrics](lyrics.md) handles highlighting, scrolling, seek,
  fullscreen/fallback; fetched playing-song result reloads as after download (`mclLoadExLyric()`,
  `force_refreshflag = 1`, `ly_reload()`).
- **Scope**: only line-synced `lrc.lyric`; `tlyric`/word-level ignored. Cache has text only, never a
  library `REC_PATH`. Export reuses fetch/cache (`NE_KIND_XLYRIC`, [export](neexport.md)).

## Shared playback UI and isolation

NetEase queue records have positive `REC_ID`s (unlike Subsonic's negative queue-map ids), so each shared
surface checks `ne_rec_ours` before Subsonic/local paths:

- **libsrc / Now Playing**: `ls_rec_server` covers NetEase/Subsonic; `ls_rec_cover` serves
  `ne_rec_cover` as `file://<path>` (`*server = 1`, no album cache) for Mini bar, lock screen, Vinyl and
  Control Center. `np_cover_file` uses `ne_now_cover` (`ne_rec_cover`, NULL uncached); `np_server_art`/
  `np_on_art_paint` draw positive NetEase ids; `np_prefetch` asks once for next cover; `np_is_server`
  stays Subsonic-only, `np_is_ne` marks NetEase. Favourite style follows `ne_rec_liked`; `np_on_fav`
  calls `ne_like_toggle` and returns `RET_STOP`. File Size uses `ne_rec_size` (`N.NN MB`/"Unknown");
  Location shows `NetEase Cloud Music (<short song id>)`, level via `ne_rec_level` (no URL/token).
- **Big cover / Queue / Control Center / Online Art**: `bc_server`/`qp_srv` include NetEase;
  `bc_server_art` uses `ne_rec_cover` (no worker/fallback), waits pending; Queue tiles/header use
  `ne_rec_thumb`; liked Up Next rows paint grey star from `ne_rec_liked`. `cc2_server` includes NetEase,
  hides star, blocks `checkFavExist`/myfav writes; `pm.srv` disables **Find Cover & Lyrics**;
  `sbs_playing_stream` refuses Add/Delete; `onlineart.c` refuses NetEase/`http(s)` paths
  (`ne_rec_ours`/`sbn_http_url`), no local key/folder.
- **Play history**: hook 28 (`sbs_play_record`) skips `http(s)`/NetEase/cache paths from `recentplay`/
  `oftenplay`; `recent_note`/`scrobble.c` exclude Home/local scrobble/listens/Queue History.

## Limits and known limitations

- Lists: <=1000 rows (`NE_ROWS_MAX`), paged 50-row pages (30 podcasts/artists/albums), chart/hot songs
  non-paged; search 50/category (`type=1/1000/10/100`); Back/close cancels stale jobs.
- Playlist operations: name 1..63 B (trimmed, no controls); description/tags <=255 B (`NE_DESC_MAX`/
  `NE_TAGS_MAX`, tags trimmed/deduped); order JSON `NE_ORDER_JSON_MAX` 24 KiB, <=1000 ids, one pending
  order job per kind; complete snapshot <=1000; one write per page, 15 s timeout, 32-id batches, no retry.
- Queue: <=500 tracks/start (`NE_QUEUE_MAX`), <=1000-row insert; 512 B URLs, 2 MiB JSON, 32 ids/batch,
  512 KiB/2 MiB covers, 8 queued covers, 32 MiB cover cache, 2048 lyrics/128 MiB; list cache 1 MiB/file,
  256 files, 16 MiB; stack 8 frames.
- Likes: <=8192 ids (hash 16384 slots), memory-only; Favorites resolves page 0 only; no marks while
  loading/failed; risk control can fail Like (`524/405`).
- Offline cache: 8 GiB shared with download `.part`, 512 MiB/file, 2048 entries, 2 MiB index, 32 MiB
  reserve; downloads cap 500; files stay outside library and survive Sign Out.
- Only plain HTTPS form POSTs; quality is request preference; Info shows returned level. Stream URLs
  expire; timer refreshes only while playing/Hook 51 target (8 rows, 2 dark); preparation fetches 8;
  stale row waits <=5 s then `Try Again`; next-URL replacement drops gapless preload.
- NetEase playback/cache never enter local library, Favorites, Recently Played, recentplay/oftenplay,
  Queue History or listening history. Verification is Unicorn + scripted servers, not device timing/
  audio continuity/URL keep-alive/download throughput; one transfer at a time.
- Cookie/import/ne-art plain text; import file removed only when verified; Sign Out deletes cookie, not
  network logs; cached audio stays until evicted.
- Excluded: cover edit (NOS upload unavailable), share/copy link, comments, cloud drive/video/radio
  playlists, recycle-bin restore (no verified endpoint). New write endpoints (create/delete/meta/
  subscribe/list order/track order) are scripted-server verified only; real-account writes need device
  confirmation.

## Possible improvements

- Keep response compatibility/quality fallback; hardware-check playback/URL rotation/throughput/
  Bluetooth and real-account playlist writes; lyrics line-synced, downloads serial, stream rows out of
  gapless preload.

**Known gaps:** partial downloads resume while running/after boot reload; list cache trims by mtime;
liked set is memory-only per account; playlist cover/share/recycle bin excluded; real account write
verification not hardware-proven.
