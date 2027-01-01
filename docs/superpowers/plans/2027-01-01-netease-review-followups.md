# NetEase Review Follow-ups Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Apply the approved NetEase review follow-ups across durability, diagnostics, background locking, timers, cached-list work, export safety, tests and docs.

**Architecture:** Keep the existing payload modules and public contracts. Report failures before claiming success, move slow card I/O outside UI-contended queue locks, scope pooled handles by owner, cache validated rows behind invalidation, and require export durability before source-cache removal.

**Tech Stack:** C payload under `patch/`, Unicorn emulators under `test/pod/`, Python test helpers/build tools, Markdown docs, stock libcurl/pthread POSIX calls.

**Spec:** `docs/superpowers/specs/2027-01-01-netease-review-followups-design.md`

## Global Constraints

- Work on `optimize/netease-audit`; do not push or merge to `main`.
- Pin every binary edit and fail on mismatch; no new hooks, no stock widget rename/delete.
- Keep NetEase collections read-only and isolated from local/Subsonic libraries and history.
- Keep the crash guard and `/mnt/mmc/m1plus-off` kill switch; never write bootloader or recovery kernel.
- Never widen global paint or main-loop scope.
- UI changes work in Dark and Light; user-visible behavior updates the manual.
- Each regression test must fail before its fix and pass after.
- Use `LLVM_BIN=/usr/bin LLD_BIN=/usr/bin` for builds/tests. Format C with `make format`; never use `ruff format`.
- Stage explicit paths only and use the repository commit message format (`Area: subject`, `What:`, `Why:`, `How:`).

## Review Focus

- Partial card write (`m1_card_write` returns `1` after rename when dir sync fails): download clear and export must not claim durable success.
- Curl 60 (certificate rejected) vs 77 (CA missing/unreadable) on browse, playback, queue, login and download: preserve the distinction.
- Cancellation during blocked cover I/O: must not re-enter/wait on queue mutex; worker state stays consistent.
- Interleaved worker threads with pooled handles: exiting worker drops only its own idle handles.
- Wake or failed `timer_modify` with slow timer active: wake/tick retries/restores the intended period.
- Repeated cache rows, then mutation or card remount: avoid validation I/O without stale rows.
- Export directory sync failure after rename: report failure and preserve cached source.
- Paging failure after page one: visible retry cue, unchanged drag/cancel behavior.

## Files

- `patch/{nedl.h,nedl.c,nelogin.c}`: durable clear, sign-out gating, login TLS text.
- `patch/{neplay.h,neplay.c,nepage.c}`: queue cert result, playback/browse/download text, footer cue, wake retime.
- `patch/necover.c`: cover queue lock scope.
- `patch/{net.c,net.h}`: owner-scoped pooled handles.
- `patch/{lvhost.c,neaudio.h,neaudio.c,neexport.c}`: timer retry, rows snapshot, export sync.
- `test/pod/{harness.py,netease.py,neplay_audit.py,nepower.py,neexport.py}`: regressions.
- `docs/modules/{netease,network,neexport,lvgl}.md`, `docs/manual/chapters/09-streaming-and-online.md`: behavior docs.

---

### Task 1: Durable Download Queue Clear and Sign-out Gate

**Files:** `patch/nedl.h`, `patch/nedl.c`, `patch/nelogin.c`; `test/pod/netease.py` (`login_ui_tests`, `download_tests`)

**Interfaces:** Consumes `dl_save()`/existing logout failure state. Produces `int ne_dl_clear(void)` returning `0` only when empty index is durably saved, `-1` on untouched write failure or directory sync failure.

- [ ] **Step 1: Add failing tests**
In `login_ui_tests`, create logged-in state with a queued download, inject failure on download index temp write and separately on `ne-dl` directory fsync, confirm Sign Out, and assert: no `/api/logout`; cookie/session remains; status `Failed`, **Retry** visible; `ne_auth_gen` unchanged. Clear injection, click **Retry**, assert durable clear then logout/root return. Cover closed-page retry on reopen. In `download_tests`, assert direct `ne_dl_clear()` returns `-1` on write failure and `0` on success.
- [ ] **Step 2: Run failing test**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=netease/login_ui_tests,netease/download_tests` — FAIL because clear ignores save failure.
- [ ] **Step 3: Implement**
Change `ne_dl_clear` to `int`, return `dl_save() == 0 ? 0 : -1`, keep `save_dirty` for timer retry. In `nelogin.c`, clear downloads before credential removal or `/api/logout`; on failure set live/closed-page logout failure state, keep session, allow existing **Retry** to retry. Avoid silently ignored clear calls on successful logout paths; other callers rely on dirty retry.
- [ ] **Step 4: Verify**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=netease/login_ui_tests,netease/download_tests` — PASS.
- [ ] **Step 5: Commit**
```sh
git add patch/nedl.h patch/nedl.c patch/nelogin.c test/pod/netease.py
git commit -m "NetEase: require durable download queue clear"
```

### Task 2: Distinguish Missing CA from Certificate Failure

**Files:** `patch/neplay.h`, `patch/neplay.c`, `patch/nepage.c`, `patch/nelogin.c`; `test/pod/neplay_audit.py` (`error_map_tests`), `test/pod/netease.py` (`http_tests`, `paging_tests`, `download_tests`, `login_ui_tests`)

**Interfaces:** Consumes `net_tls(rc)` (`1`=`NE_CERT`, `2`=`NE_NOCERT`). Produces `NE_QUEUE_CERT (-15)`; `NE_CERT` → **Certificate problem**, `NE_NOCERT` → **Certificates missing**.

- [ ] **Step 1: Add failing tests**
In `neplay_audit.py:error_map_tests`, curl `60` expects **Certificate problem**; add curl `77` expecting **Certificates missing**. Add queue distinguish `NE_QUEUE_CERT`/`NE_QUEUE_NOCERT` and page toast text. In `netease.py`, cover browse curl 60/77, download row `Failed: Certificate problem` vs `Failed: Certificates missing`, login guard status text.
- [ ] **Step 2: Run failing test**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=neplay_audit/error_map_tests,netease/http_tests,netease/paging_tests,netease/download_tests,netease/login_ui_tests` — FAIL because `NE_CERT` folds into missing/Can't connect.
- [ ] **Step 3: Implement**
Add `NE_QUEUE_CERT` and map queue conversion separately. Map both codes in `neplay.c:err_key`, `nepage.c:{np_err_key,np_dl_err_key,queue toast}`, `nelogin.c:nl_guard_key`. Keep download retry policy unchanged unless distinct display needs it.
- [ ] **Step 4: Verify** same focused command — PASS.
- [ ] **Step 5: Commit**
```sh
git add patch/neplay.h patch/neplay.c patch/nepage.c patch/nelogin.c test/pod/neplay_audit.py test/pod/netease.py
git commit -m "NetEase: distinguish certificate and CA errors"
```

### Task 3: Keep Cover Queue Lock Free During Card I/O

**Files:** `patch/necover.c`; `test/pod/harness.py`; `test/pod/nepower.py` (`cover_lock_tests`)

**Interfaces:** `ne_cov_mu` protects queue/work transitions; `ne_cov_io_mu` serializes card I/O/accounting. Worker reserves work, releases queue mutex before `cov_store_io()`/trim/cleanup, reacquires briefly to publish state.

- [ ] **Step 1: Add failing test**
Add optional same-address nested mutex-reentry detection in `harness.py`, enabled only by this test. In `nepower.py`, queue a normal cover, set `m.on_fsync` to call `ne_cover_cancel_queued()` during temp fsync, run worker, assert no reentrant lock/deadlock, queued work canceled/removed, worker settles not stuck.
- [ ] **Step 2: Run failing test**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=nepower/cover_lock_tests` — FAIL because worker holds `ne_cov_mu` during write/sync/trim.
- [ ] **Step 3: Implement**
Capture work under `ne_cov_mu`, unlock before card I/O; hold `ne_cov_io_mu` around serialized I/O/trim/accounting. After I/O, briefly reacquire `ne_cov_mu` to check cancellation, clear work and conditionally set failure backoff. Keep generation/accounting consistent, preserve atomic writes and cached-vs-ordinary cancellation policy, avoid nested lock inversion; comment lock order.
- [ ] **Step 4: Verify**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=nepower,netease/cover_tests` — PASS.
- [ ] **Step 5: Commit**
```sh
git add patch/necover.c test/pod/harness.py test/pod/nepower.py
git commit -m "NetEase: keep cover I/O outside queue lock"
```

### Task 4: Scope Pooled Curl Cleanup to Owning Worker

**Files:** `patch/net.c`, `patch/net.h`; `test/pod/harness.py`; `test/pod/nepower.py` (`curl_owner_tests`)

**Interfaces:** Consumes stock `pthread_self()`. `net_keep_drop(void)` keeps signature but drops only caller-owned idle handles; borrowed handles become owned by returning caller.

- [ ] **Step 1: Add failing test**
Add mutable `m.thread_id` handling for `pthread_self` in harness. In `nepower.py`, owner `10` runs a successful `NET_KEEP` request leaving a pooled handle; owner `20` calls `net_keep_drop()` and must not clean it; owner `30` request reuses it without `curl_easy_init`; owner `10` exit finally drops it.
- [ ] **Step 2: Run failing test**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=nepower/curl_owner_tests` — FAIL because drop clears all idle handles.
- [ ] **Step 3: Implement**
Store owner identity from `pthread_self()` per idle handle; `net_keep_give` records caller owner; `net_keep_drop` cleans only matching owner outside spin lock; keep bounded `NET_KEEP_MAX`; update `net.h`/`net.c` comments to shared bounded pool with owner-scoped cleanup.
- [ ] **Step 4: Verify**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=nepower/curl_tests,nepower/curl_owner_tests` — PASS.
- [ ] **Step 5: Commit**
```sh
git add patch/net.c patch/net.h test/pod/harness.py test/pod/nepower.py
git commit -m "NetEase: clean pooled curl handles by owner"
```

### Task 5: Restore Timers on Wake and Retry Failed LVGL Retime

**Files:** `patch/neplay.h`, `patch/neplay.c`, `patch/nepage.c`, `patch/nelogin.c`, `patch/lvhost.c`; `test/pod/nepower.py` (`timer_tests`)

**Interfaces:** Produces `void ne_play_retime(void)` wrapping `ne_timer_update()` without starting inactive work. `lvh_retime` updates cached period only after `timer_modify(...) == RET_OK`.

- [ ] **Step 1: Add failing tests**
Extend `timer_tests` with active NetEase playback timer at dark/slow cadence; flip `m.screen(1)`, trigger NetEase/LVGL wake transition, assert playback timer immediately modifies to fast tick. Add LVGL case: set `m.timer_modify_fail=True`, dark tick attempts `1000` and fails; clear flag, next tick must attempt `1000` again.
- [ ] **Step 2: Run failing test**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=nepower/timer_tests` — FAIL because playback stays slow until callback and LVGL caches failed period.
- [ ] **Step 3: Implement**
Expose `ne_play_retime()`. Call it on NetEase browse/login/LVGL wake transitions restoring foreground cadence. Fix `lvh_retime` to assign period only on `RET_OK`, so later ticks retry.
- [ ] **Step 4: Verify**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=nepower/timer_tests,lvgl/np_entry_tests,lvgl/np_way_tests` — PASS.
- [ ] **Step 5: Commit**
```sh
git add patch/neplay.h patch/neplay.c patch/nepage.c patch/nelogin.c patch/lvhost.c test/pod/nepower.py
git commit -m "NetEase: restore timers on wake and retry retime"
```

### Task 6: Cache Validated Cached-Songs Snapshot with Invalidation

**Files:** `patch/neaudio.h`, `patch/neaudio.c`; `test/pod/netease.py` (`cache_tests`)

**Interfaces:** Unchanged `int ne_cache_rows(ne_rows_t *out)`. Internal snapshot keyed by cache generation + mounted state; out remains caller-owned copy.

- [ ] **Step 1: Add failing test**
Build multi-entry cache, call `ne_cache_rows` once, clear calls, call again and assert no per-entry audio `access`/`stat` validation while rows/order match. Then mutate via `ne_cache_touch_lazy`, remove/adopt/clear and unmount/remount with externally missing file; assert next rows reflect changes and drop missing file.
- [ ] **Step 2: Run failing test**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=netease/cache_tests` — FAIL because every call revalidates/re-sorts.
- [ ] **Step 3: Implement**
Maintain generation/mount token bumped on entry/labels/play counts/order/LRU/load/mount changes. On `ne_cache_rows`, valid snapshot→allocate/copy without validation/sort; otherwise validate/drop bad entries, sort once, build snapshot, copy. Free/replace snapshot safely on invalidation/clear; return `0` on alloc failure; keep row format/ownership.
- [ ] **Step 4: Verify**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=netease/cache_tests,netease/cached_group_tests,netease/selection_tests,neexport` — PASS.
- [ ] **Step 5: Commit**
```sh
git add patch/neaudio.h patch/neaudio.c test/pod/netease.py
git commit -m "NetEase: cache validated song-list snapshots"
```

### Task 7: Make Export Commit Durable Before Removing Cache Source

**Files:** `patch/neexport.c`; `test/pod/neexport.py` (`flow_tests`, `storage_tests`)

**Interfaces:** Internal `xe_commit(tmp, dst, dir, committed)` consumes `fsync`, `rename`, `net_sync_dir`; syncs temp data, renames, syncs destination directory; any sync failure returns `NE_XE_IO`, rolls back output and keeps cached source.

- [ ] **Step 1: Add failing tests**
In `neexport.py`, assert successful commit fsyncs destination directory after rename before cache removal; inject failure on destination dir fsync and temp file fsync separately and assert failed/Try Again row, output rolled back, `ne_cache_lookup == 1` source kept. Keep existing exact-byte/rollback/Cache-kept cases passing.
- [ ] **Step 2: Run failing test**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=neexport/flow_tests,neexport/storage_tests` — FAIL because commit does not fsync temp/dir before cache deletion.
- [ ] **Step 3: Implement**
`xe_commit(tmp,dst,dir,committed)`: open temp and `fsync` before close (failure removes temp, IO); reserve destination; rename; `net_sync_dir(dir)` failure returns `NE_XE_IO` with `committed=1` for cleanup unlink. Pass output folder for audio/LRC/cover commits. Roll back committed sidecars on any failure; report success only when all durable, so UI keeps cache on failure.
- [ ] **Step 4: Verify**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=neexport` — PASS.
- [ ] **Step 5: Commit**
```sh
git add patch/neexport.c test/pod/neexport.py
git commit -m "NetEase: sync export files before cache removal"
```

### Task 8: Paging Retry Cue, Documentation and Full Verification

**Files:** `patch/nepage.c`; `test/pod/netease.py` (`paging_tests`); `docs/modules/{netease,network,neexport,lvgl}.md`; `docs/manual/chapters/09-streaming-and-online.md`; approved spec/plan.

**Interfaces:** Uses existing `np.page_error`, footer geometry/hit-test, `np_retry_more()`, `np_err_key()`.

- [ ] **Step 1: Add failing test**
Extend `paging_tests` failed next-page assertion: footer shows mapped reason plus explicit **Tap to Retry** cue; tap inside retries, tap outside and pointer abort/drag release do not. Check Light-theme text if theme-painted.
- [ ] **Step 2: Run failing test**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=netease/paging_tests` — FAIL because footer shows only reason.
- [ ] **Step 3: Implement**
Render explicit retry cue (reuse translated `Tap to Retry`, bound/clip safely within footer geometry; expand footer height only if tests/UI require two lines). Keep existing retry gesture rules.
- [ ] **Step 4: Update docs**
`docs/modules/netease.md`: durable clear gates Sign Out; separate cert messages/`NE_QUEUE_CERT`; cover lock/I/O/cancel semantics; playback wake retime; rows snapshot invalidation; paging cue. `network.md`: owner-scoped `net_keep_drop()`. `neexport.md`: temp/destination fsync before cache removal, failure retains cache. `lvgl.md`: retry failed timer period. Manual `09-streaming-and-online.md`: Sign Out stays signed in/retry if downloads cannot clear; export failure reports and keeps cache if destination save unconfirmed; failed pages show **Tap to Retry**. Keep budgets.
- [ ] **Step 5: Docs/format/lint**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make format && LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make test TEST=docs` — PASS.
- [ ] **Step 6: Full verification/package**
`LLVM_BIN=/usr/bin LLD_BIN=/usr/bin make dev` — all tests pass, no crashes; record actual `update.bin` path/SHA-256 from output.
- [ ] **Step 7: Commit**
```sh
git add patch/nepage.c test/pod/netease.py docs/modules/netease.md docs/modules/network.md docs/modules/neexport.md docs/modules/lvgl.md docs/manual/chapters/09-streaming-and-online.md docs/superpowers/specs/2027-01-01-netease-review-followups-design.md docs/superpowers/plans/2027-01-01-netease-review-followups.md
git commit -m "NetEase: document review follow-ups and verify package"
```

## Device checks (not emulator proof)

Verify weak-Wi-Fi cancel/retry, slow-card cover latency, driver screen-wake timing, TF-card power-loss ordering around export, and full-card behavior on the device. Report these separately from test results.
