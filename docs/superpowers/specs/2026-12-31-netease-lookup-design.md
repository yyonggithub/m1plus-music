# NetEase Now Playing lookup design

## Intent and why

Now Playing's `...` sheet has Look up Album and Look up Artist. For a NetEase Cloud Music
track they currently fall through `pm_goto` to the local library and usually say Not found,
because NetEase playback records carry album and artist names but no album or artist IDs.
The same actions should open the album page or artist page in the NetEase browser.

## Goals

- Look up Album on a NetEase track opens that track's album page in `m1plus_nemusic`.
- Look up Artist opens the page of the track's primary artist in `m1plus_nemusic`.
- Opening from Now Playing shares the control with the Control Center through `pm_goto`.
- Local and Subsonic lookup behaviour is unchanged.
- Update module docs, the manual, and tests in the same change.

## Non-goals

- No search-by-name matching or changes to NetEase search.
- No changes to the Queue row menu (`pm_goto_names`), History sheet or library-side lookup.
- No change to playback, session records, list cache format or NetEase write rules.
- Anti-goal: extra album/artist fields copied into every playback slot or list-cache row;
  lookup resolves identity from the song detail API instead.

## Approaches

1. **Search by name (not chosen).** Search Albums/Artists with the playing track's names
   and open a matching result. Matches the original request wording but needs name
   disambiguation and an extra result-selection rule.
2. **Resolve identity from song detail, then open the page (chosen).** Fetch
   `/api/v3/song/detail` for the playing track's NetEase song id, read its album id and
   primary artist id, and push the existing album page or artist page. Exact identity, one
   request, no search ambiguity. The user picked this route.
3. **Prefill search and stop.** Rejected: does not open the album or artist directly.

## Constraints

- The browser owns its eight-frame stack and UI timer. The API worker is the only place
  that performs HTTP; pages take results on the UI thread and drop stale results by
  generation.
- Existing export also fetches song detail, under `NE_KIND_DETAIL`. Lookup must not share
  that result kind with export or a coincident generation could claim the wrong result.
- NetEase playback records store only names plus the song id; no catalogue changes are
  needed for identity beyond parsing it from the detail response.
- All nodes and payload strings stay bounded (`NE_ID`, `NE_SUB`, existing IPC structs).

## Design

### API and parsing

- Extend `ne_meta_t` with the primary artist's id and name, parsed from the first entry of
  the song detail `ar` (or `artists`) array. Existing `artist` stays the joined names used
  by export.
- Add a dedicated API result/job kind for lookup song detail. It performs the same
  `/api/v3/song/detail` request and parser as export, but returns under its own kind so
  lookups and export can run together without generation collisions.
- Treat an absent, empty or `0` album id / artist id, or a detail answer without the
  requested song, as missing metadata rather than a partial page.

### Opening from Now Playing

- `pm_goto` gains a NetEase branch before the local lookup: when `ne_rec_ours(rec)` is
  true, read the playing song id with `ne_rec_song_id`; with no id return 0 so the caller's
  existing Not found toast applies. Otherwise ask the NetEase browser to open the lookup.
- `nepag` exposes one lookup entry point used by `pm_goto`. It opens or restacks
  `m1plus_nemusic`, remembers the requested target (album or artist), song id and fallback
  title from the playing record, and queues one detail request with its own generation.
  The entry returns handled once the browser accepted the request, including immediate
  guard/queue errors that the browser reports itself.
- The browser timer polls that generation. On success it clears the pending lookup and
  pushes the existing album-tracks frame (album title + album id) or artist L1 frame
  (artist title + artist id), using metadata names with the playing record names as
  fallback. The new frame then loads through the normal page path, including list cache,
  pagination, select/view-sort and Back.
- Pushing the page goes through the existing page-load path, so open sheets, row menus,
  selection and view-sort overlays are dismissed as for any navigation. An active cache
  export and its Move frame are not cancelled: the lookup stays on top of Move and Back
  returns to it.
- Pushing follows existing stack limits: if the eight-frame stack is full, the current top
  frame is replaced so the requested page is on top. If that top frame is an active Move
  export, it is not replaced; the lookup is refused with Not found instead of cancelling
  or stranding the export.
- Back returns to the page underneath, as any other NetEase browser navigation. When the
  browser was not open, that is its root.

### Pending lookup lifecycle and errors

- One pending lookup at a time; starting a new lookup drops the previous request.
- Any browser navigation/load, Back to root, auth reset, window-to-background or window
  destroy cancels the pending lookup and drops its queued API job. A late result cannot
  open a page after the user moved on; the browser timer stops while backgrounded, so a
  lookup does not complete and navigate on return.
- A result failure shows one translated error toast using the existing NetEase error
  keys; missing album/artist metadata shows Not found. A lookup that receives no result
  within the existing page request timeout is dropped and shows Can't connect.
- Signed-out/offline/cache-only playback follows the same path; if song detail cannot be
  fetched the browser stays where it is and the error toast reports why.

## Verification

- Parser tests: song detail keeps joined artists for export and fills album id plus the
  first artist id/name, including missing arrays and malformed ids.
- API tests: lookup detail request uses `/api/v3/song/detail` and its own result kind;
  export's detail kind remains separate.
- Browser tests: open from a NetEase track opens or restacks the browser, queues the
  detail request and lands on the album page or artist L1 page; Back restores the previous
  frame; already-open windows push on their current stack; a full stack still opens the
  target; navigation/destroy/timeout cancel pending lookups; missing metadata and API
  errors toast and stay put.
- Lookup helper tests: NetEase tracks delegate to the browser without touching local
  lookup or Subsonic paths; local and Subsonic cases keep their current behaviour.
- Run the affected test sections, formatting and `make test TEST=docs`.

## Documentation

- `docs/modules/playmore.md` owns Look up Album / Artist behaviour; add the NetEase path
  and its errors.
- `docs/modules/netease.md` names the detail-based lookup in the browsing/shared playback
  sections and the new API lookup kind.
- `docs/manual/chapters/03-playback-and-queue.md` mentions NetEase tracks alongside
  Subsonic in the More sheet description.
