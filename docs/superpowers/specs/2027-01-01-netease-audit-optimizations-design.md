# NetEase audit optimization design

## Intent

Apply the read-only audit findings to the NetEase Cloud Music chain in three safe batches. Keep the existing read-only account contract, stock-page fallbacks, and card state isolation. Changes stay on a feature branch until integration.

## Scope

1. **Correctness and data safety**
   - Cache index corruption must not delete orphan audio files.
   - Stream-tap budget must be returned for adopted, discarded and cancelled downloads; an unreadable index must disable the tap and stream adoption must clean up part/done files.
   - `qsave` must not persist NetEase cache paths as local queue tracks; shared playback UI treats those paths read-only if they appear.
   - Logout clears local session state immediately and removes the import cookie file; logged-in offline/guard errors preserve the account view; root Import Cookie opens import directly.
   - Kill switch cancels in-flight API/cover work; cover downloads use the same network guard and reject non-image 200 responses.
   - Selection flags are remapped by song id across refresh/prune/sort/paging changes.
   - Favorites/liked pages follow TTL and forced refresh like other lists; refresh is reachable on sortable pages.
   - URL refresh can update the current/queued row safely; prefetch starts immediately and offline queue playback reports Wi-Fi immediately.
2. **UI and humanized interaction**
   - Light-mode raw fills go through the palette.
   - Loading, error and retry states are readable and actionable; blocked/auth errors lead to login/import.
   - Account title, Sign Out semantics and confirmations describe effects.
   - Downloads/export/cache cleanup show progress, path, space and clear consequences.
   - Lyrics distinguish loading/failure/no-lyrics; NetEase likes load outside the browser page; Queue rows can look up album/artist; disabled actions explain why.
3. **Power, performance and code quality**
   - Reuse curl easy handles per thread with reset and idle cleanup.
   - Reduce NetEase cover polling I/O, adapt UI timers while hidden/dark, cache cache-mode setting reads, reduce cache index/list write amplification, and avoid repeated queue scans.
   - Centralize error messages and cookie whitelist handling; fix documented contract mismatches; add the NetEase manual chapter; remove prohibited headers/banners; add focused regression tests and shared test layout helpers.

## Constraints

- Pin every binary edit; no new hooks; no stock widget renames/deletions.
- Preserve read-only NetEase collections and local library isolation.
- Any UI change works in Dark and Light; user-visible changes update the manual.
- Each regression test must fail without the fix; run targeted tests during work and `make dev` once at the end.
