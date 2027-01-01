# NetEase audit follow-up design

## Intent

Apply the remaining read-only audit recommendations to NetEase Cloud Music. Prevent operations
from reporting success before card state is durable, give accurate network/storage diagnostics,
and keep background work from blocking UI or retaining the wrong timer cadence. Add regression
tests and keep user/module documentation aligned.

## Goals

- Make a cleared download queue durable before Sign Out reports success; surface and retry a
  failed save instead of silently restoring the old queue after restart.
- Distinguish a missing device CA bundle from a rejected server certificate in browse, playback,
  queue and download messages.
- Keep slow cover writes/pruning outside the queue mutex while preserving cancellation and atomic
  file behavior.
- Scope pooled curl-handle cleanup to the worker that owns an idle handle; keep reset and bounded
  pool behavior.
- Restore the NetEase playback timer promptly when the screen wakes, and retain the actual LVGL
  timer period if `timer_modify` fails so a later tick can retry.
- Reduce repeated Cached Songs validation/sort work without serving stale rows after known cache
  mutations or card remounts.
- Make a failed paging footer visibly actionable.
- Sync completed export file data and destination directory before deleting its cached source.
- Document that delayed LRU/play-count flushes can lose recent metadata on abrupt power loss;
  normal stop/background paths continue to force a flush.

## Non-goals

- No new hooks, firmware addresses, global paint scope or main-loop work.
- No writes to the bootloader, recovery kernel, or NetEase account collections.
- No claim that emulator tests prove TF-card power-loss behavior, slow-card responsiveness, or
  hardware timer cadence.
- No cache/index format migration and no change to the read-only account or local-library
  isolation contracts.

## Approaches

1. **Confirmed correctness fixes only:** repair download-clear persistence, TLS messaging and the
   cover mutex, with targeted tests/docs. This is lowest risk but leaves the timer, pool, list-scan
   and user-feedback recommendations unresolved.
2. **Complete audit follow-up (selected):** implement the confirmed fixes plus the bounded timer,
   handle-pool, cache-list and paging-footer improvements; sync export output before cache removal;
   update module docs and the user manual. Device-only behavior remains explicitly unverified.
3. **Broader subsystem redesign:** replace the cache index/list lifecycle and network-pool model
   wholesale. This increases regression scope without being needed to address the findings.

The user selected approach 2. Keep changes in the existing feature worktree and do not push.

## Design and constraints

- `ne_dl_clear` will return a durability result. Treat both an untouched write failure and
  `m1_card_write`'s “renamed, directory sync failed” result as failure. Explicit Sign Out must not
  claim queue cleanup or continue credential removal until the empty index is durably saved;
  present a retryable failure through the existing account state. Other clear callers must not
  discard the dirty result silently.
- Route `NE_CERT` to the existing translated **Certificate problem** message and `NE_NOCERT` to
  **Certificates missing** consistently. Keep downloads' retry/failure policy separate from the
  displayed diagnosis.
- Preserve `ne_cov_mu` for queue and worker-state transitions and `ne_cov_io_mu` for card I/O.
  Reserve the current work under the queue lock, release it during write/trim, then reacquire it to
  publish the result. Cancellation may mark in-flight work while I/O is running; atomic commit and
  current cancellation semantics remain authoritative.
- Keep the curl pool bounded and globally reusable, but record an owner token per idle handle.
  A worker's exit drops only handles it owns; a handle borrowed by another worker transfers
  ownership on return. Update comments/docs to match the actual scope.
- Add a playback screen-state notification/retime on wake, without broadening timer work while
  hidden. Update the LVGL cached period only after successful `timer_modify`.
- Cache the validated/sorted Cached Songs row snapshot by cache generation. Invalidate it on
  cache mutations and card mount-state changes; retain a fresh validation pass when constructing
  a new snapshot.
- Keep the paging retry affordance within the existing footer hit area and ensure drag/cancel
  gestures do not trigger it.
- Before export success can remove the source cache, ensure the output temp file is synced and
  the destination directory sync succeeds after rename. On sync failure, report failure and retain
  the cache source; do not claim durable export.
- User-visible text changes update the manual; current implementation contracts and risks belong
  in module docs. Add regression tests that fail against the current behavior before fixing it.

## Verification

- Add failure-injection tests for download-index persistence and export sync ordering.
- Add distinct curl 77/60 assertions across browse, playback/queue and download surfaces.
- Exercise cover queue/cancel while a worker is blocked in storage I/O.
- Interleave API, cover and download worker handle use/exit and verify unrelated idle handles
  remain reusable.
- Test wake retime, failed `timer_modify` retry, cache-row snapshot invalidation, and paging-footer
  text/touch behavior.
- Run affected test sections, docs checks and formatting; finish with the full `make dev`.
- Device checks remain required for weak Wi-Fi cancellation, slow-card UI latency, screen wake
  timing, export power-loss ordering and full-card behavior.
