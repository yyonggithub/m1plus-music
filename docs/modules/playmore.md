# Now Playing's More menu

**Sources:** `patch/lvplay.c` (`lvp_build_sheet`, `lvp_act`), `patch/lvgl/lvmenu.c` (`lvm_sheet`),
`patch/playmore.c` (`pm_goto`), `tools/pod.py` (`PLAYMORE_PINS`).

The `"..."` button opens an LVGL bottom sheet. Stock's `ui/dialog/playmore_dialog.bin` stays byte-for-byte stock
for AirPlay, DLNA, HiFi, Tidal and fallback; hook 7 (`dialog_playmore_dialog_init` `0x47a2d4`) passes through.

## Rows

`lvp_build_sheet` holds the rows and their conditions.

- **Music, two swipeable pages.** Page 1: Go to Album, Go to Artist, Add to Playlist (none of the three on
  streams), Go to Track Radio (TIDAL songs), Display Mode, Sleep Timer ([sleeptimer](sleeptimer.md)). Page 2:
  Playback Speed (in place; refused above 48 kHz and on DSD), A-B Repeat, [Cover & Lyrics](onlineart.md) (needs
  Wi-Fi and a local track), [Get Info](songinfo.md), Delete. Get Info and Delete are disabled on streams. Delete
  keeps the track's key from when the sheet opened, so a track change under the sheet cannot delete another file;
  it refuses spoken audio.
- **Display Mode:** [Cassette](tape.md), [Vinyl](vinyl.md), [VU Meter](vu.md), and Lyrics (music only, dimmed
  without lyrics).
- **Podcasts and audiobooks, one page:** Go to Podcasts (podcasts) or Display Mode (audiobooks), Playback Speed,
  A-B Repeat, Sleep Timer.
- **Radio:** Add to / Remove from My Stations, Station Info.
- The Queue header's `"..."` shows a short form: the first three music rows, or Go to Podcasts.

## Go to Album / Artist

`pm_goto` is shared with the [Control Center](pulldown.md); `pm_goto_rec` is the same for any song of the queue. Extension tracks route through `ext_rec_lookup` ([extension](extension.md)); NetEase resolves the album and
primary artist from the song detail through the dedicated lookup API kind
([netease](netease.md)) and opens the existing album-tracks or artist L1 page in the NetEase browser
(`nemusic_open_lookup`). Missing metadata, API errors or timeout leave the browser where it is with
a toast ("Not found" for missing metadata, "Can't connect" for timeout). Navigation, page hide,
auth reset or page close cancels a pending lookup. An active export and its Move frame are
preserved; a full stack with Move on top refuses the lookup with "Not found" without cancelling the
export. Subsonic and Tidal tracks open the source's pages ([subsonic](subsonic.md), [tidal](tidal.md), "Not found" if not
cached). Local tracks open the Album page, or the [artist](artists.md), with `SONGER_FLAG` set so a
track tap returns to the Now Playing already on the stack; it is cleared on `EVT_DESTROY`.
