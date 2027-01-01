# NetEase audit optimizations implementation plan

> **For agentic workers:** Execute tasks in order; keep each task independently testable. Use checkbox syntax.

**Goal:** Apply the audited NetEase Cloud Music safety, UI/UX, power and quality improvements without breaking isolation or stock fallbacks.

**Architecture:** Work by subsystem: storage/stream/export, auth/API/cover, playback/queue/lyrics, browsing/UI, power/performance, then docs/tests. Keep interfaces stable unless a task explicitly changes them.

**Tech Stack:** C payload (`patch/*.c`), AWTK assets (`tools/pod_ui.py`), Unicorn emulator tests (`test/pod/*.py`), `make test`/`make dev`.

**Spec:** `docs/superpowers/specs/2027-01-01-netease-audit-optimizations-design.md`

## Global constraints

- Read-only collections; no write requests beyond existing weblog.
- NetEase data lives under `.m1plus/`, settings under `/mnt/data/m1plus/`.
- UI changes must work in Dark and Light; update `docs/manual/` for user-visible changes.
- Every regression test fails before its fix; run targeted tests, then full `make dev`.

## Review focus

- Corrupt index / partial stream / cancel during download: no cached audio or budget is irreversibly lost.
- Logged-in offline, import-cookie account switch, logout while page closes: no session or UI state leaks.
- Selection + background refresh/sort: operations always target the user's chosen song ids.
- Light theme and long translations: readable/correct contrast and no clipped errors.
- Power: dark/background timers, cover polling, curl reuse and stream-tap audio thread behavior.

---

### Task 1: Storage, stream-tap, downloads and export safety

**Files:** `patch/neaudio.c/.h`, `patch/nestream.c/.h`, `patch/streamtap*.c/.h`, `patch/nedl.c`, `patch/neexport.c`, `patch/netfile.c`, tests `test/pod/streamtap.py`, `test/pod/neexport.py`.

- [ ] Add failing tests for corrupt index (no orphan deletion), index-unreadable adoption cleanup, stream-tap budget release after `.done`/cancel/truncate, ENOSPC mapping, trial download rejection and `Cache kept` success-with-warning.
- [ ] Fix cache load orphan cleanup, stream-tap budget accounting/release, download part return, guard ordering and stream-adoption cleanup.
- [ ] Improve download/export progress/timer adaptation and error semantics where low risk.
- [ ] Run targeted tests and commit.

### Task 2: Auth, API, cover and account state

**Files:** `patch/nelogin.c`, `patch/neapi.c`, `patch/necover.c`, `patch/net.c`, `patch/nepage.c` (root import only), tests `test/pod/netease.py`.

- [ ] Add failing tests for offline logged-in account view, logout cleanup/import file, kill-switch cancellation, cover guard/image validation, and root Import Cookie.
- [ ] Implement local-first logout cleanup, logged-in error view, direct import mode, transient QR retry/deadlines, kill-switch cancellation, cover guard/cancel/image validation, tmp cleanup and write-return fixes.
- [ ] Run targeted tests and commit.

### Task 3: Playback, queue, lyrics and qsave

**Files:** `patch/qsave.c`, `patch/neplay.c`, `patch/shuffle.c`, `patch/nelyric.c`, `patch/lvlyr.c`, `patch/lvplay.c` (NetEase guards), shared UI read-only guards, tests `test/pod/qsave.py`, `test/pod/lyrics.py`, `test/pod/netease.py`.

- [ ] Add failing tests for qsave filtering NetEase cache paths and read-only guards, current-row URL replacement/prefetch, offline Hook 51 immediate Wi-Fi error, error key mappings, lyrics state timeout, and stream-tap enable sync.
- [ ] Implement qsave/local UI isolation, URL refresh current-row/prefetch/offline behavior, lyric state/deadline, likes refresh outside browser, read-only feedback.
- [ ] Run targeted tests and commit.

### Task 4: Browsing, UI and humanization

**Files:** `patch/nepage.c`, `patch/nerowmenu.c/.h`, `patch/necompat.c`, `patch/nelogin.c`, `tools/pod_ui.py`, `tools/pod_pages.py`, tests `test/pod/netease.py`.

- [ ] Add failing tests for Light fill, spinner/status layout, error retry/wrap, selection remap, Favorites/refresh, trial download filtering, cache menu state, root import, account title/sign-out, search chip tolerance, download row tap/progress, queue lookup.
- [ ] Implement Light palette fills, loading/error/retry, selection remap, Favorites refresh, refresh entry, download/export/cache UX, settings/card lifecycle, touch targets, empty states and humanized copy.
- [ ] Run targeted tests and commit.

### Task 5: Power and performance

**Files:** `patch/net.c`, `patch/necover.c`, `patch/lvplay.c`, `patch/lvhost.c`, `patch/nepage.c`, `patch/nedl.c`, `patch/neexport.c`, `patch/neaudio.c`, `patch/neplay.c`, `patch/nelist.c`.

- [ ] Add focused tests for curl handle reuse/cleanup, cover signature polling avoidance, adaptive timers, cache-mode cache, and queue scan invalidation where practical.
- [ ] Implement curl reuse, cover polling/eventing, timer adaptation, cache-mode memory cache, reduced write amplification and repeated scan avoidance.
- [ ] Run targeted tests and commit.

### Task 6: Code quality, tests and documentation

**Files:** `patch/*` (small cleanups), `docs/modules/netease.md`, `neexport.md`, `streamtap.md`, `docs/manual/chapters/*.md`, `tools/pod.py`, `test/pod/*`.

- [ ] Fix `ne_cache_adopt_stream` contract/docs, centralize error mapping/cookie whitelist where low risk, remove prohibited headers/banners/dead code after listing, correct stale doc references and formulas.
- [ ] Add NetEase manual chapter and update Extras/Settings/Files tables; add regression tests for uncovered cross-path cases and shared layout constants.
- [ ] Run `make test TEST=docs` and targeted tests, then full `make dev`.
