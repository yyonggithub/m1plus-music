# Streaming & Online Services

Stream radio and music from Subsonic, Tidal and NetEase Cloud Music, and scrobble to ListenBrainz and Last.fm.

## Internet Radio

Open **Extras → Radio** over Wi-Fi (or add Radio to Home via **Settings → Home Screen → Main Menu**). Bluetooth audio output is supported.

<!-- shots: radio, radio-np | From left: My Stations list, and Radio Now Playing with live station metadata. -->

1. Choose **My Stations**, **Recently Played** or **Radio Browser** (browse top stations, countries and genres, or search [radio-browser.info](https://www.radio-browser.info) by name).
2. Tap a station to play. When a station sends ICY metadata as `Artist - Title`, Radio Now Playing, the mini player and the lock screen display it cleanly as a song title over the artist; otherwise they show the station's name and stream line. Previous and next move along the list; starting local music stops the radio.
3. Tap **…** on Radio Now Playing to add or remove the station in **My Stations**.

### Manage My Stations

Open **My Stations → …** to organize your saved stations (stored in `Radio/favourites.m3u`):

- **Edit:** Press and drag the **three-bar handle** on the right of a station to reorder it immediately (the list scrolls near the edges), or tick stations and tap the trash can to remove them. Tap the top-left checkmark when done. (In grid view, Edit temporarily switches to a list and restores the grid on Done.)
- **Add by URL:** Enter a stream URL (`http://` or `https://`) and station name.
- **Import from Card:** Copy `.m3u`, `.m3u8` or `.pls` files into `Radio/` on the card, then choose **Import from Card** to merge new stations without modifying your source files.
- **Grid / List:** Switch views. **Recently Played** has the same, plus **Clear History** (asks first). You can also touch and hold any station to **Remove from My Stations**.

## Subsonic (Navidrome, Gonic, Airsonic)

Open **Extras → Subsonic** over Wi-Fi to browse, stream and cache music from any Subsonic-compatible server, including [Navidrome](https://www.navidrome.org), [Gonic](https://github.com/sentriz/gonic) or [Airsonic-Advanced](https://github.com/airsonic-advanced/airsonic-advanced).

<!-- shots: subsonic-root, subsonic-folders, subsonic-signin | From left: Subsonic library hub, server folder browser, and Add Server sign-in card. -->

### Connect a server

1. Open **Extras → Subsonic → Add Server**.
2. Enter the server address (`http://` or `https://`, with ports and subpaths), username and password, then tap **Sign In**.
3. Browse while the library, covers and artist photos sync in the background.

> **Note:** Self-signed or untrusted HTTPS certificates are not supported. Use trusted HTTPS (plain HTTP only on a trusted home network) and a dedicated account: the card stores a sign-in token, not the password, in `.m1plus/subsonic.conf`; anyone with it can access the server. Leave the password blank when editing the address or username to keep the token.

### Browse, stream and download offline

- The Subsonic page opens **Albums**, **Artists**, **Songs**, **Playlists**, **Genres**, **Folders** (the server's directory tree), **Favorites** (two-way synced with server stars) and **Downloads**, with shelves for **Recently Added**, **Recently Played** and **Most Played** albums below. Tap the magnifier to search.
- **Songs:** **…** sorts by **Recently Added**, **Title**, **Artist** or **Album** (saved across opens); pull down to filter.
- **Artists:** A page shows the photo, **Play** (top tracks in order), **Info** (biography), then the first five **Top Tracks** and **Albums**, newest first; heading arrows open the whole list, and **…** has **Go to Artist Radio** and **Favorite**. Without top tracks there is no **Play**.
- **Folders** starts with an A–Z index (or your music folders if there are several); a level with songs offers **Play** and **Shuffle**.
- A song's **…** has two pages: **Go to Album**, **Go to Artist**, **Add to Playlist**, **Favorite**, **Play Next** and **Play After** | **Download** and **Get Info** (swipe left). An album's **…** has **Go to Artist**, **Favorite**, **Play Next**, **Play After** and **Download**. The line under the title shows sync progress, **Not Connected** or downloading songs; **Sync Now** in Server Settings shows the last sync time.
- **Autoplay** adds similar songs when the last queued song starts; it is off by default in **… → Server Settings**.
- The next song loads while one plays, so **Gapless** and **Crossfade** work and a short Wi-Fi loss does not stop playback. Heard songs stay on the card and play offline next time. Set **Audio Cache Size** in **Server Settings** (512 MB to 16 GB, 1 GB initially) or use **Clear Audio Cache**.
- Lyrics come from the server when available and save as `.lrc` beside a downloaded song. Streams play the original file without transcoding; tapping a DSD track asks **Download to Play?**. Plays lasting half the song or four minutes are reported to the server while Wi-Fi is connected.
- **Favorites and playlists:** Star albums and artists from their **…** pages. In **Playlists**, **+** creates one; long-press your own to **Rename** or delete it. Use **… → Add to Playlist** on a song (or in Now Playing), and **Remove from Playlist** inside your own playlists. Shared playlists are read only.
- **Downloads:** Use **… → Download** on an album, playlist or song; files save to `Subsonic/<artist>/<album>/` and join your local library. **Downloads** has **Songs** / **Albums** views (via **…**), ordering and filtering, and a **Downloading** queue (one at a time; open Subsonic on Wi-Fi to resume after restart). Long-press a downloaded album for **Remove Download** (asks). A song's **…** offers **Cancel Download** or **Remove Download**; **Clear** beside **Downloading** cancels the queue but keeps finished files. Offline, undownloaded songs are dimmed.
- The main **…** menu has **Sync Now** and **Server Settings** (account, Autoplay, audio cache, **Sign Out**; signing out clears the cache but keeps downloads). **Downloads** lists files for the signed-in server and user; other accounts' files remain on the card and reappear when you return.

> **Limits:** Subsonic lists hold up to 10,000 songs; playlists and favourites up to 3,000; a play queue up to 500 (from the tapped song in a longer list).

## NetEase Cloud Music

Open **Extras → NetEase Cloud Music** over Wi-Fi to browse your account, stream and cache songs. Its pages follow M1+ Music's appearance settings in Dark and Light. Collections are read-only: browsing, playback, liked indicators, cache, downloads and export work, while playlist, album and like writes are disabled. NetEase is separate from your local library, Favorites, playlists, pins and history.

<!-- shots: netease, netease-light | From left: the signed-in NetEase Cloud Music page in Dark and Light. -->

### Sign in and account

- Tap **Scan with NetEase Cloud Music** and scan the QR code with the app. **Refresh QR Code** requests a new code after expiry; QR codes stay black on white in both themes.
- Or put `.m1plus/netease-cookie-import.txt` on the card (up to 16 KiB, optional `Cookie:` prefix, `;`-separated pairs) and choose **Import Cookie**. The file is removed only after the cookie verifies; a bad file stays and the session is unchanged.
- Signed in, the root shows your account, Recommendations, Charts, Artists, Search, Podcasts, My Music and Cached Songs; **Downloads** and **Exporting...** appear when relevant. **…** opens Account, Refresh Data, Settings, Select and Download where available. An account error keeps the view with the reason and **Retry**. **Sign Out** asks first, stops playback, clears the download queue and removes session files; cached audio stays. A failed sign-out stays signed in with **Retry**.

### Browse, search and play

- Lists show cached data at once and refresh after five minutes; **… → Refresh Data** keeps your scroll position. Failed pages and next-page footers show **Tap to Retry**; auth errors open sign-in, verification errors open cookie import.
- On sortable lists **…** opens Grid/List, sort order, **Select** and **Refresh Data**. **Search** remembers its query and category and has Artists, Albums, Songs and Playlists tabs. **Cached Songs** groups by artist/album or shows a flat list, sorted Recent/Most Played/A–Z, with usage, free space and **Clear All**.
- Selection follows songs across refresh, sorting and paging; selected groups expand to their songs in display order.
- Tap a song to play it; URL availability refreshes for the current and upcoming queue. Offline, cached songs play and others say **Connect to Wi-Fi first**.
- NetEase songs share Now Playing, Queue, covers, lyrics and playback controls. Stars appear once likes load; in Now Playing and Queue they are read-only and tapping says **NetEase likes are read-only**. Control Center shows no star. **Go to Album / Go to Artist** and Queue lookups open the NetEase page without closing Now Playing; Back returns. Lyrics show Loading, No lyrics, or Failed with **Try Again**.
- **… → Settings → Audio Quality** picks Standard, Higher, Very High, Lossless, Hi-Res or Master; returned levels such as HD Effect, Immersive, Panorama or Dolby appear in track info. **Cache** chooses **While Playing** (default, up to 8 GB) or **Off**.

### Downloads and export

- Choose **Download** in a song's **…**, a list's **…** or **Select**'s bottom button. Trial songs say **Skipped**, cached songs **Already downloaded**; the sheet switches to Pause/Resume/Retry/Cancel.
- **Downloads** shows count, downloaded bytes and free space, with `Waiting`, `Downloading`, `Paused` and `Failed: <reason>`. Tap a row to pause or resume.
- To move cached or downloaded songs, use **Cached Songs → … → Select**, tick songs or groups, tap **Move to Folder**, choose any folder (including empty ones) and **Move Here**. It writes audio with tags and cover/lyric sidecars, removes the cache copy on success and shows **Moving Songs** with progress and Cancel; failed rows have **Retry**. If the destination cannot be confirmed saved the song fails and output is removed; if deleting the cache fails the song stays marked **Cache kept**. A move keeps running when navigating away.
- **Cached Songs → … → Refresh Data** reloads; **Clear All** confirms first. Removing a playing or queued cache asks first. Caches and state live under `.m1plus/` and trim automatically.

> **Limits:** lists hold up to 1,000 rows; cache is capped at 8 GB and 2,048 entries; downloads queue 500 songs one at a time; a move handles 2,048 songs; only trusted HTTPS is used, and cookie/cache files are plain text.

## Listening Stats and Scrobbling

### Listening Stats

By default, M1+ Music records every local song you listen to (half its length or four minutes heard, plus actual listening time) in `.m1plus/listens` on the card. Podcasts, audiobooks, radio, Subsonic and Tidal songs are excluded. Toggle this in **Settings → Library → Listening Stats** (turning it off stops recording but keeps the history, which can still be viewed).

To see your stats, tap the **Last 7 Days** card on Home or open **Settings → Library → View Stats**. The page opens on the current week:

<!-- shots: stats-week, stats-top | From left: the Listening Stats page (Week) and its Most Played page. -->

- **Week or Month:** Choose at the top, and step to an earlier period with the arrows beside its name.
- **Totals:** How long you listened, the number of plays, songs and artists, and how much more or less than the period before.
- **Daily chart:** One bar a day; the most heard day takes your accent colour. On a week, touch and hold a day's bar (or slide along the bars) to see that day's date and time heard; let go to see the daily average again.
- **Most Played:** Your top song (by plays), artist and album (by time heard). Tap one for the 25 most played songs, artists or albums of that week or month. Tap a song to play the list from it, or an artist or album to open it in the library ("Not in Library" appears when it is gone).

### Scrobbling (ListenBrainz & Last.fm)

Send your plays to [ListenBrainz](https://listenbrainz.org) or [Last.fm](https://www.last.fm). Enable **Settings → Library → Scrobbling → Scrobbling** (off by default) to log local songs longer than 30 seconds to `.scrobbler.log` at the card root once half the song or four minutes have been heard. Seeks and pauses do not count. Podcasts, Subsonic and Tidal songs, and songs with an empty or Unknown artist are not logged, and songs played entirely on stock Shanling screens may be missed. You can also upload the log from a computer.

1. On a computer, create `scrobble.ini` at the card root (UTF-8, under 4 KB, one unquoted value per line; `;` or `#` comments) with the section(s) you use. The ListenBrainz token is on your [ListenBrainz settings](https://listenbrainz.org/settings/) page; a Last.fm key and secret come from [Last.fm API accounts](https://www.last.fm/api/account/create).

```ini
[LISTENBRAINZ]
TOKEN=your-listenbrainz-user-token

[LASTFM]
USER=your-username
PASSWORD=your-password
API_KEY=your-lastfm-api-key
API_SECRET=your-lastfm-api-secret
```

> **Note:** From 1 December 2026, creating a new Last.fm API key requires a **Last.fm Pro** subscription. Keys created before then keep scrobbling, and a key created with Pro keeps scrobbling after the subscription ends. ListenBrainz needs only a free account.

2. Reinsert the card and open **Settings → Library → Scrobbling** with Wi-Fi connected to verify your account status (no restart needed). **Not Set** means no complete account was found; **Invalid Token** or **Sign-in Failed** means the service refused it.
3. Tap **Upload Scrobbles** to send manually (also works with Scrobbling off; not while a computer is using the card over USB), or enable **Auto Upload** (off by default) to send waiting listens in the background within about 10 seconds of Wi-Fi connecting, whether music is playing or not. It never turns Wi-Fi on. Listens logged offline go up the next time Wi-Fi connects with the screen on. A failed upload retries after five minutes; a refused account waits until you correct the file.

Sent listens archive to `.scrobbler.log.sent` and permanently rejected entries to `.scrobbler.log.rejected`. The note under **Upload Scrobbles** shows the last upload, and recent summaries are recorded in `.m1plus/scrobble-uploads`.

`scrobble.ini` holds your token and password in plain text: anyone with the card can read them. To sign out, delete that service's section or the file.

<!-- shots: scrobble-settings:Scrobbling Accounts & Upload | Check ListenBrainz / Last.fm account status, upload manually or enable Auto Upload. -->

## Tidal

Open **Tidal** from the menu over Wi-Fi with a subscription to stream tracks, cache them as you listen, or download them for offline playback.

<!-- shots: tidal-for-you:For You, tidal-discover:Discover, tidal-collection:Collection | From left: the three views of Tidal's home: For You, Discover and Collection. -->

1. Tap **Sign In**, scan the QR code with your phone or open the address in a browser, and confirm. The player signs in and loads your collection. If the code expires, tap **Try Again**.

- **Home:** The bottom bar switches **For You**, **Discover** and **Collection**. It hides as you scroll down and returns scrolling up; tap the current view's icon to return to the top. Pull down to see the view's name as a large title. Tidal opens on **For You**, or **Collection** without Wi-Fi.
- **For You:** Recommendations with shortcuts at the top, then rows of recently played, mixes and similar albums. Swipe rows, tap a cover, or tap a heading arrow for the whole list.
- **Collection:** **Playlists**, **Albums**, **Tracks**, **Artists** and **Downloads**, then **Recent Activity** (played items, or **Recently Added** albums before you have history). Pull down inside the first four lists, or use **… → Search**, to filter locally, even offline.
- **Discover:** **Genres** (A–Z), **Moods**, **Decades**, **New**, **Top**, **Rising** and **Hi-Res**, then **New Albums**, **Top Tracks**, editor picks, **Top Albums** and **Rising Albums**; heading arrows open the whole list.
- **Tracks:** Use **…** to sort by **Recently Added**, **Title**, **Artist** or **Album** (remembered across opens), or pull down to filter.
- **Downloads:** Choose **… → Download** on an album, playlist or track; files save on the card with cover art and lyrics and are never evicted by the cache. Open **Downloads** offline; **…** switches **Tracks** / **Albums**, order and search. Long-press an album for its page's **…** menu, including **Remove Download** (red, at the end). While downloading, a **Downloading** row opens the queue; cancel one track or **Clear** all. Offline, uncached tracks are dimmed and **Play** / **Shuffle** use only stored tracks. Downloads pause while browsing or starting a song, and resume on the next Tidal open with Wi-Fi. **Settings** manages cache and downloads.
- **Playlists & collection:** Use **Add to Collection** / **Remove from Collection** in a track, album, artist or playlist's **…**, or swipe a track left. In **Playlists**, **+** creates one and long-press renames or deletes your own; **Rename** is also inside **…**. Use **… → Add to Playlist** on a track, and **Remove from Playlist** (second menu page, swipe left) in your own playlists. To keep a radio or mix, open it and use **… → Add to Playlist** at the top: its songs go to a Tidal playlist or a new one, skipping duplicates. A radio shows up to 50 songs; reload an incomplete one and try again.
- **Artists:** A photo, **Play** (top tracks in order), **Info** (biography), and the first five **Top Tracks**, **Albums** and **Singles & EPs**; swipe rows or heading arrows for more.
- **Track and album menus:** A track's **…** has two pages: **Go to Album**, **Go to Artist**, **Add to Playlist**, **Add to Collection**, **Play Next**, **Play After** | **Go to Track Radio**, **Download**, **Get Info** and **Remove Download** (red, at the end). An album's **…** has **Go to Artist**, **Add to Collection**, **Play Next**, **Play After**, **Download** and **Album Info**.
- **Radio, info & credits:** Open **Go to Track Radio** / **Go to Artist Radio** (playlist-style view of the source track or artist), **Similar Artists** and **Album Info** from **…**. **Get Info** on a track shows year, track number, audio specs and **Credits**, plus lyrics once loaded; Hi-Res albums show **MAX**.
- **Lyrics & Search:** Lyrics appear in Now Playing and scroll in time; downloads keep them offline. The magnifier searches tracks, albums, artists and playlists, saving recent queries on the card.
- **Refresh:** The collection updates when opening Tidal and persists offline. **… → Refresh** after changes on another device; it also reloads **For You**, **Discover**, playlists and mixes next open.
- **Settings & Quality:** **… → Settings** has **Playback** (**Autoplay**; **Streaming Quality**: Hi-Res, Lossless, High or Low; **Audio Cache Size** 512 MB to 16 GB, oldest evicted; **Clear Audio Cache**), **Downloads** (**Download Quality**, **Clear Downloads**), **Refresh Session** and **Sign Out**. Prefetched tracks, replays and downloads save 24-bit Hi-Res FLAC when available; live starts fall back to Lossless if only DASH is offered.
- **Autoplay:** When the last queue track starts, similar songs are added and shown in **Up Next**; **Clear** there ends playback after the current song. It needs Wi-Fi and does nothing with Repeat on. On by default in **… → Settings → Playback**.
- **Gapless & Crossfade:** Work between Tidal tracks on the card (downloaded, or cached before the current track ends). A queue holds 500 tracks; **Shuffle** on a longer list picks from the whole list.
