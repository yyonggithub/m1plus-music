# NetEase Cloud Music read-only design

## Intent and why

NetEase Cloud Music must not change the signed-in account's songs, playlists or albums.
Its collections become read-only: no like/unlike, no playlist or album writes. Play
reporting (`/api/feedback/weblog`) stays intentionally. All collection-write UI, state,
request logic and source is deleted, not disabled or hidden behind a flag.

## Goals

- Remove every account-collection write operation and its UI, state, API job and code.
- Keep sign-in, account reading, browsing, search, playlist/album/favorites lists, playback,
  queue, lyrics, covers, offline audio cache, downloads, cache export and play reporting.
- Keep the liked state as a read-only indicator driven by `/api/song/like/get`.
- Update module documentation and tests in the same change.

## Non-goals

- Not changing sign-in, cookie import or sign-out. `/api/logout` remains a session action.
- Not removing play reporting: the 30-second `/api/feedback/weblog` report stays.
- Not removing local writes: audio/lyrics/list/cover caches, downloads, cache export,
  cookie storage and local cached-song removal stay.
- Not removing read-only library/list surfaces: My Music's Created/Subscribed playlists,
  My Albums, Favorites, track lists and read-only view/list sorting stay.
- Anti-goal: dormant write endpoints/jobs, a read-only preference or compatibility flag,
  write UI simply hidden, or changes to shared stock widgets.

## Approaches

1. **End-to-end deletion (chosen).** Delete the write path from UI assets and `nepage.c`
   through `neplay.c` to `neapi.c`, removing dead parse helpers, job kinds and tests.
2. **UI-only removal.** Smaller, but write request code would remain in the payload.
   Rejected: does not satisfy complete cleanup.
3. **Runtime or compile-time read-only switch.** Rejected: adds a flag the project rules
   forbid and leaves the write code present.

## Decisions

- **Liked state is read-only.** Keep `NE_KIND_LIKES`, `/api/song/like/get`, the liked set,
  `ne_liked`/`ne_rec_liked`, `ne_likes_gen`, `ne_likes_need`, result processing and the
  read-only sync into browse rows and Favorites. LVGL Now Playing and Queue keep showing a
  filled/empty star from `ne_rec_liked`; tapping a NetEase star becomes a no-op (no request,
  no optimistic change, no toast). Remove the Like/Unlike row-menu action.
- **Play reporting is kept.** Keep the 30-second `/api/feedback/weblog` report,
  `NE_KIND_SCROBBLE`, `ne_run_scrobble`, `ne_api_scrobble`, its timer/state and the
  `neplay.c` scrobble tick. URL keep-alive, lyric fetch and queue behavior stay.
- **Playlist/album writes are removed.** No create/delete/edit metadata/privacy/collect/
  uncollect/reorder/add-remove tracks/album add-remove. Created/Subscribed/My Albums remain
  read-only lists; playlist detail remains ordered by the read `trackIds` snapshot.
- **Auth remains.** QR login, cookie import, verification, account refresh, sign-out and
  the session cookie jar are required to read account data.
- **Local cache operations remain.** Download, pause/cancel/retry, Song cache, Move to
  Folder/export and local cache removal are local-card features, not NetEase writes.

## Inventory of files and symbols to delete

This is the approved deletion list; only these symbols are removed.

- `patch/neapi.h`, `patch/neapi.c`: kinds `NE_KIND_LIKE`,
  `NE_KIND_ALBUM_SUB`, `NE_KIND_ALBUM_UNSUB`, `NE_KIND_PLAYLIST_EDIT`,
  `NE_KIND_PLAYLIST_CREATE`, `NE_KIND_PLAYLIST_DELETE`, `NE_KIND_PLAYLIST_UPDATE`,
  `NE_KIND_PLAYLIST_SUB`, `NE_KIND_PLAYLIST_ORDER`, `NE_KIND_PLAYLIST_TRACK_ORDER`;
  `NE_PL_META_*`; write-only `ne_job_t` fields (`like`, `subop`, `privacy`, `text`,
  `order`) and `ne_result_t.id`; `ne_run_album_sub`, `ne_run_album_unsub`,
  `ne_run_like`, `ne_run_playlist_edit`, `ne_run_playlist_create`,
  `ne_run_playlist_delete`, `ne_run_playlist_update`, `ne_run_playlist_sub`,
  `ne_run_playlist_order`, `ne_run_playlist_tracks_order`, their execute switch cases and
  wrappers `ne_api_album_sub`, `ne_api_album_unsub`, `ne_api_playlist_edit`,
  `ne_api_like`, `ne_api_playlist_create`, `ne_api_playlist_delete`,
  `ne_api_playlist_meta`, `ne_api_playlist_sub`, `ne_api_playlist_order`,
  `ne_api_playlist_tracks_order`; write-only helpers `ne_pl_name_ok`, `ne_pl_text_ok`,
  `ne_pl_tags_ok`, `ne_pl_num_id_ok`, `ne_build_order_json`, `ne_csrf_form_add`; write-only
  endpoints `/api/radio/like`, `/api/album/sub`,
  `/api/album/unsub`, `/api/playlist/create`, `/api/playlist/delete`,
  `/api/playlist/update/*`, `/api/playlist/desc/update`, `/api/playlist/tags/update`,
  `/api/playlist/subscribe`, `/api/playlist/unsubscribe`, `/api/playlist/order/update`,
  `/api/playlist/manipulate/tracks`. Keep `/api/song/like/get`,
  `/api/feedback/weblog` and all read endpoints.
- `patch/neplay.h`, `patch/neplay.c`: `ne_like_toggle`, `ne_like_pending`,
  `ne_like_quiet`, `ne_likes_forget`, the optimistic like/browse pending tables and
  rollback code, `NE_LIKE_REC_ID` usage for writes. Keep read-only liked-set fetch/reset,
  `ne_liked`, `ne_likes_ready`, `ne_likes_gen`, `ne_likes_need`, `ne_rec_liked`,
  `ne_rec_song_id`, and all play-reporting scrobble code.
- `patch/neparse.h`, `patch/neparse.c`: write-only `NE_ORDER_JSON_MAX`, `NE_PL_META_*`
  consumers, `ne_parse_playlist_info`, `ne_playlist_info_free`, `ne_parse_playlist_create`
  and the `ne_playlist_info_t` write snapshot/metadata fields (`description`, `tags`,
  `owned`, `subscribed`, `privacy`, `complete`, `added_at`, `unavailable`, track ids
  snapshot) if no read-only caller uses them after `nepage.c` cleanup. Keep
  `ne_parse_ids`, row parsing and `ne_parse_likes`.
- `patch/nepage.c`: write state in `np`/frames (`write_*`, `edit_*`, `create_name`,
  `manage*`, `po_*`, `card_mode` write modes, `detail` snapshot), write functions
  (`np_create_start`/privacy/keyboard, `np_manage_*`, `np_pick_*` playlist target picker,
  `np_edit_*`, `np_add_songs_*`, `np_info_*`, `np_collect_toggle`, `np_add_album`,
  `np_remove_album`, `np_toggle_like`, `np_write_*`, `np_sort_*` and `NP_SORT_*`,
  `np_invalidate_playlist_cache/lists`, `np_likes_forget` caller, `np_like_pending`
  callers, favorite prune dependency on pending writes), playlist/sort/info frames
  (`NP_PLAYLIST_INFO`, `NP_PLAYLIST_SORT`), write action enums/rows/row-menu entries
  (`NP_RM_LIKE`, `NP_RM_ADD`, `NP_RM_RM_PL`), selection actions `ne_pladd`/`ne_pldel`,
  New Playlist/Manage/Collect/Uncollect/Edit Info/Delete Playlist/Sort/Add Songs/sheet
  Like and Remove actions, and their bindings/checks. Keep Read-only likes
  (`np_row_liked`, `np_sync_likes`, `np_likes_step`, favorites pruning as remote-state
  display), download/queue/select/export actions, read-only view-sort and list sorting.
- `patch/lvplay.c`: remove the `ne_like_toggle` call in `lvp_star`; for a NetEase record
  return without changing state or sending a request. Keep the read-only star display.
  `patch/lvqueue.c` already displays `ne_rec_liked` without a NetEase favorite action;
  verify and remove any dead NetEase write reference.
- `tools/pod.py`: remove deleted symbols from the test symbol list. `tools/pod_ui.py`:
  remove write-only NetEase widgets/panels (manage/edit bars, edit buttons, playlist
  action card entries, `ne_pladd`/`ne_pldel`, list-plus actions where no write action
  remains) and keep read/play/download/select/export widgets. `tools/pod_i18n.py` and
  `tools/mod_icons.py`: remove strings/icons referenced only by deleted write UI, keeping
  shared strings/icons and all read-only/liked labels.
- Tests: delete write assertions in `test/pod/netease.py` and any other test touching
  removed symbols. Add regression coverage that: liked state is still fetched and shown
  while a NetEase star tap sends no `/api/radio/like`; NetEase track sheets expose no
  Like/Add/Remove write actions; playlist/album views expose no create/edit/delete/
  collect/reorder/add-songs UI; playback still sends `/api/feedback/weblog` after 30 s;
  and deleted write symbols/endpoints are absent from the compiled payload.
- Docs: rewrite `docs/modules/netease.md` around read-only browsing/playback and the
  read-only liked state, removing Playlist operations, like toggling and collection
  writes while keeping play reporting described. Update `docs/architecture.md` if its
  NetEase summary still implies writes.
  No manual chapter currently documents NetEase account writes, so verify and leave the
  manual unchanged unless a reference is found.

## Constraints

- Work remains on the feature branch/worktree; do not change `VERSION`, goldens or
  history.
- No new AWTK/LVGL pages, no compatibility flags, no stock widget renames/deletions, and
  hidden widgets remain insensitive.
- NetEase UI stays as it is for read/play/queue/cache/download; only collection-write
  controls and behaviors disappear. Shared LVGL star behavior for local/Subsonic libraries
  is unchanged. Play reporting is the only retained non-read request.
- Validation: targeted NetEase/UI tests, `make format`, `make lint`, docs checks, then the
  full `make dev` once for the branch; integration owns golden acceptance.

## Left to the builder

Implementation order inside the listed files, exact helper-level cleanup in `nepage.c`,
and the test/doc wording. No open product decisions remain.
