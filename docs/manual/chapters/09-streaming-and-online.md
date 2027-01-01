# Streaming & Online Services

Stream internet radio stations, connect to your self-hosted Subsonic music server, log listening history to ListenBrainz and Last.fm, and reach Tidal.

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
- **Grid / List:** Switch views. **Recently Played** has the same, plus **Clear History**. You can also touch and hold any station to **Remove from My Stations**.

## Subsonic (Navidrome, Gonic, Airsonic)

Open **Extras → Subsonic** to browse, stream and cache music from any Subsonic-compatible server, such as [Navidrome](https://www.navidrome.org), [Gonic](https://github.com/sentriz/gonic) or [Airsonic-Advanced](https://github.com/airsonic-advanced/airsonic-advanced).

<!-- shots: subsonic-root, subsonic-folders, subsonic-signin | From left: Subsonic library hub, server folder browser, and Add Server sign-in card. -->

### Connect a server

1. Connect to Wi-Fi and open **Extras → Subsonic → Add Server**.
2. Enter your server address (`http://` or `https://`, ports and subpaths supported), username and password, then tap **Sign In**.
3. Browse right away while the library, covers and artist photos sync in the background.

> **Note:** Self-signed or untrusted HTTPS certificates are not supported. Use trusted HTTPS whenever possible (plain HTTP only on a trusted home network), and use a dedicated server account: the card stores a sign-in token, not the password, in `.m1plus/subsonic.conf`, and anyone with it can access the server. Leave the password field blank when editing the address or username to keep the existing token.

### Browse, stream and download offline

- Browse **Albums**, **Artists**, **Songs**, **Playlists**, **Folders** (the server's own directory tree, with instant cached views that refresh in the background) and **Favorites** (two-way synced with server stars), or tap the magnifier to search.
- **Folders** starts with an A–Z index (or your music folders, if there are several). A level with songs offers **Play** and **Shuffle**.
- A song's **…** menu has **Play Next**, **Play After**, **Download**, **Favorite** and **Get Info**. The line under the title shows the sync age or progress, **Not Connected**, or the songs downloading.
- Streams play the original file with no transcoding. Tapping a DSD track asks **Download to Play?**.
- Songs played for half their length or four minutes are reported back to the server (updating play counts and server-side scrobblers while Wi-Fi is connected).
- **Download for offline listening:** Choose **… → Download Album** on an album, **… → Download Playlist** on a playlist, or **… → Download** on a song. Files save to `Subsonic/<artist>/<album>/` and also appear in your local library. Open **Downloaded** to view finished tracks and the **Downloading** queue (one at a time; open Subsonic on Wi-Fi to resume after a restart). Songs not downloaded are dimmed when offline.
- A song's **…** menu offers **Cancel Download** or **Remove Download**; **Clear** beside **Downloading** cancels the queue but keeps finished files.
- Open the main Subsonic page's **…** menu for **Sync Now** and **Server Settings** (edit account or **Sign Out**—signing out clears the cache while keeping finished downloads).

> **Limits:** Subsonic lists hold up to 10,000 songs; playlists and favourites hold up to 3,000 songs; a single play queue holds up to 500 songs (from the tapped song in a longer list).

## NetEase Cloud Music

Open **Extras → NetEase Cloud Music** over Wi-Fi to browse your account, stream songs and keep music offline. NetEase pages follow M1+ Music's appearance settings (**Black**, **Light**, **Auto**, **Accent** and **Tinted**), and the same screens appear in both Dark and Light. NetEase collections are read-only on this player: browsing, playback, liked indicators, local cache, downloads and export are available, while playlist/album/like writes are disabled. NetEase music stays separate from your local library, Favorites, playlists, pinned items and listening history.

<!-- shots: netease, netease-light | From left: the signed-in NetEase Cloud Music page in Dark and Light. -->

### Sign in and account

- On the signed-out screen tap **Scan with NetEase Cloud Music** (or **… → Scan with NetEase Cloud Music**) and scan the QR code with the NetEase Cloud Music app. **Refresh QR Code** requests a new code after expiry; the page shows scanned and expired states; confirm the sign-in on your phone. The QR code stays black on a white card in both Dark and Light so it remains scannable.
- To sign in with a cookie instead, create `.m1plus/netease-cookie-import.txt` on the card (up to 16 KiB, optional `Cookie:` prefix, `;`-separated pairs) and choose **Import Cookie**. The signed-out screen's **Import Cookie** button opens the page and imports immediately. The file is removed only after the cookie is verified; a bad file stays on the card and the session is unchanged. Verification requests also mention importing a cookie file.
- Signed in, the root shows your account (nickname and membership), Recommendations, Charts, Artists, Search, Podcasts, My Music and Cached Songs; **Downloads** appears above Cached Songs while the queue is non-empty, and **Exporting...** appears while a move runs. The top **…** menu opens Account, Refresh Data, Settings, Select and (where available) Download. An offline/account error keeps the account view with the reason and **Retry**; **Sign Out** asks first (cancelling an active move before finishing), stops NetEase playback, clears the download queue and removes the session files; already cached audio stays on the card. A failed sign-out (including a download queue that cannot be saved empty) keeps you signed in with **Failed** and **Retry**.

### Browse, search and play

- Lists show cached data immediately and refresh in the background when older than five minutes; **… → Refresh Data** refreshes the current page and keeps your scroll position. Failed pages show **Tap to Retry**; auth errors open sign-in and verification errors open cookie import directly. Failed next-page footers show the reason and **Tap to Retry**; tapping retries the next page.
- On sortable lists, **…** opens the view/sort card: Grid/List, sort order, **Select** and **Refresh Data**. **Search** keeps the last query and category while the NetEase page is open; the on-screen keyboard appears with Artists, Albums, Songs and Playlists categories, and songs can be played, added to Play Next/After, downloaded or used in selection mode. **Cached Songs** groups cached audio by artist/album or shows a flat list, sorted by Recent/Most Played/A–Z, with usage and free-space info and **Clear All** (after a confirmation with count/size).
- Selection follows the selected songs across refresh, sorting and paging, and selected groups (artists/albums) expand to their songs in display order.
- Tapping a song starts playback; URL availability is refreshed in the background for the current and upcoming queue tracks. If Wi-Fi is unavailable, cached songs still play and uncached ones say **Connect to Wi-Fi first**.
- In Now Playing and Queue, NetEase songs use the shared covers, lyrics, queue and playback controls. List rows show a star once your likes load; in Now Playing and Queue the star stays hidden until likes load, then shows the read-only liked or unliked state, and tapping it only shows that **NetEase likes are read-only**. Control Center shows no favourite star for NetEase songs. **… → Look up Album / Look up Artist** and the Queue row/header lookups open the matching NetEase album or artist page without closing Now Playing; Back returns to it. The lyrics page shows Loading, No lyrics, or Failed with **Try Again** when a lyric fetch can be retried.
- **… → Settings → Audio Quality** picks Standard, Higher, Very High, Lossless, Hi-Res or Master; returned levels such as HD Effect, Immersive, Panorama or Dolby are shown in track info.
- **… → Settings → Cache** chooses **While Playing** (default: stream the song while caching it, up to 8 GB, with usage/free shown) or **Off**. Cached songs can be played offline and are listed under Cached Songs.

### Downloads and export

- Choose **Download** in a song's **…** sheet, **Download** from a list's **…** menu where available, or use **Select** and the download button in the bottom bar. Trial songs are skipped with a **Skipped** message; already cached songs say **Already downloaded**. The sheet switches to Pause/Resume/Retry/Cancel Download as the row changes.
- The **Downloads** page summarises count, downloaded bytes and free space, and shows `Waiting`, `Downloading` (percent, or bytes when the total size is unknown), `Paused` (percent/bytes) and `Failed: <reason>`. Tap a row to pause or resume it; the sheet offers Pause/Resume/Retry/Cancel.
- To move cached or downloaded songs onto the card, use **Cached Songs → … → Select**, tick songs or artist/album groups, tap the list-plus button in the bottom bar (Move to Folder), pick the destination and tap **Move Here**. You can enter any folder, including empty ones, before tapping **Move Here**; the picker starts at the card root. The player writes the audio with tags plus cover/lyric sidecars, removes the cached copy after success, and shows **Moving Songs** with the destination path, per-song progress and Cancel; after it finishes, failed rows can be restarted with **Retry**. If the destination file or folder cannot be confirmed saved, the song fails, its output is removed and the cached copy stays. If removing the cached copy fails, the song stays in cache marked **Cache kept** as a warning. An active move keeps running if you navigate away.
- **Cached Songs → … → Refresh Data** reloads the list; **Clear All** removes all cached entries after confirming. Removing a cached song that is playing or queued asks first. Caches and NetEase state live under `.m1plus/` on the card; lists, covers, lyrics and stream files are trimmed automatically.

> **Limits:** lists hold up to 1,000 rows; the audio cache is capped at 8 GB and 2,048 entries; the download queue holds up to 500 songs and transfers one at a time; a move handles up to 2,048 selected songs; only trusted HTTPS requests are sent; cookie and cache files are plain text. Background/traffic behaviour follows the same Wi-Fi and power rules as other network pages.

## Listening Stats and Scrobbling

### Listening Stats

By default, M1+ Music records every local song you listen to (half its length or four minutes heard, plus actual listening time) in `.m1plus/listens` on the card. Podcasts, audiobooks, radio and Subsonic streams are excluded. Toggle this in **Settings → Library → Listening Stats** (turning it off stops recording but keeps the history, which can still be viewed).

To see your stats, tap the **Last 7 Days** card on Home or open **Settings → Library → View Stats**. The page opens on the current week:

<!-- shots: stats-week, stats-top | From left: the Listening Stats page (Week) and its Most Played page. -->

- **Week or Month:** Choose at the top, and step to an earlier period with the arrows beside its name.
- **Totals:** How long you listened, the number of plays, songs and artists, and how much more or less than the period before.
- **Daily chart:** One bar a day; the most heard day takes your accent colour. On a week, touch and hold a day's bar (or slide along the bars) to see that day's date and time heard; let go to see the daily average again.
- **Most Played:** Your top song (by plays), artist and album (by time heard). Tap one for the 25 most played songs, artists or albums of that week or month. Tap a song to play the list from it, or an artist or album to open it in the library ("Not in Library" appears when it is gone).

### Scrobbling (ListenBrainz & Last.fm)

Send your plays to [ListenBrainz](https://listenbrainz.org) or [Last.fm](https://www.last.fm). Enable **Settings → Library → Scrobbling → Scrobbling** (off by default) to log local songs longer than 30 seconds to `.scrobbler.log` at the card root once half the song or four minutes have been heard. Seeks and pauses do not count. Podcasts and songs with an empty or Unknown artist are not logged, and songs played entirely on stock Shanling screens may be missed. You can also upload the log from a computer.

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

Tidal remains available from the menu and uses M1+ Music's on-screen keyboard in Tidal Search.
