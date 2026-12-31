# NetEase Now Playing Lookup Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Make Now Playing's Look up Album / Look up Artist open the playing NetEase track's album or primary artist page in the NetEase browser.

**Architecture:** A dedicated lookup job fetches `/api/v3/song/detail` and parses album id plus primary artist id/name. `pm_goto` delegates NetEase records to the browser, which remembers one pending lookup, polls it on its UI timer and pushes the existing album-tracks or artist L1 frame. Cached page loading, Back and list handling are reused unchanged.

**Tech Stack:** C payload (`patch/*.c`), Python/Unicorn pod tests (`test/pod/*.py`), `uv run python -I tools/check.py`, `make test`, `make format`.

**Spec:** `docs/superpowers/specs/2026-12-31-netease-lookup-design.md`

## Global Constraints

- Work only on this feature branch/worktree; leave `VERSION`, goldens and history unchanged.
- Never widen global paint scope or add AWTK pages; reuse the existing NetEase browser window and frames.
- Keep all strings bounded by existing `NE_ID` / `NE_TITLE` / `NE_SUB` limits and never log cookies or signed URLs.
- No NetEase account/collection writes; this feature only reads `/api/v3/song/detail`, album tracks and artist pages.
- A regression test must fail without its fix: check that once per task where practical.
- Run `make format` after C edits; commits use `Area: what changed` with `What:` / `Why:` / `How:` lines.

## Review Focus

- A full eight-frame stack whose top frame is an active Move export: lookup must refuse with Not found, leaving Moving Songs and the export active.
- Lookup completing after Back, browser navigation, backgrounding or window destroy: it must not push a page or toast later.
- Export detail requests and lookup detail requests running together: different result kinds must not claim each other's results.
- Detail answers with missing/empty/`0` album or artist id, or a failed detail request: must stay put and toast, never push an empty page.
- A NetEase record without a song id: must not fall through to the local album/artist lookup.

---

### Task 1: Detail metadata and lookup API

**Files:**
- Modify: `patch/neparse.h`, `patch/neparse.c`
- Modify: `patch/neapi.h`, `patch/neapi.c`
- Test: `test/pod/neexport.py`, `test/pod/netease.py`

**Interfaces:**
- Produces: `ne_meta_t` appends `char artist_id[NE_ID], artist_name[NE_SUB];` after `year`.
- Produces: `NE_KIND_LOOKUP` (enum value 17) and `int ne_api_lookup_song(const char *id, unsigned gen);` returning `NE_OK`/`NE_ERR`/guard codes like `ne_api_song_detail`.
- Consumes: existing `/api/v3/song/detail`, `ne_parse_song_meta` and `ne_run_song_detail`.

- [ ] **Step 1: Write the failing tests**

In `test/pod/neexport.py`, update `EMPTY_META`, the song-detail fixture and `_meta_result`:
- Add `'artist_id': '', 'artist_name': ''` to `EMPTY_META`.
- Give the fixture `ar` entries ids `123` and `124`; expect joined `artist == 'A, B'`, `artist_id == '123'`, `artist_name == 'A'`.
- Read new fields in `_meta_result`: `'artist_id': text(META_OFF + 940, 32)`, `'artist_name': text(META_OFF + 972, 128)`.
- Add a song-detail case with `ar: []` / missing `ar` expecting both new fields empty and `artist == ''`.

In `test/pod/netease.py`, update `RES_SIZE` and `api_take` offsets for the larger `ne_meta_t`:
- `RES_SIZE = 284 + 1100 + 668`
- `pl` offsets: name `+1384`, desc `+1512`, tags `+1768`, track_count `+2024`, owned `+2028`, sub `+2029`, priv `+2030`, complete `+2031`, liked `+2032`, nids `+2036`, ids_p `+2040`, added_p `+2044`, unavail_p `+2048`; freed checks use the same `+2040/+2044/+2048`.

Add `lookup_tests(ctx)` to `test/pod/netease.py` and include it in `SECTIONS`. Its API portion asserts:
- `K_LOOKUP = 17`; `ne_api_lookup_song('77', 9)` queues, `/api/v3/song/detail` receives `{"c":[{"id":77}]}`, and `ne_api_take_match(17, 9, ...)` yields kind 17, gen 9, `NE_OK`, `song_id '77'`, `meta.album_id '55'`, `meta.artist_id '701'`, `meta.artist_name 'Artist A'`.
- Queueing `ne_api_song_detail('77', 9)` and `ne_api_lookup_song('77', 9)` together lets each `ne_api_take_match(kind, 9, ...)` take only its own result (export `NE_KIND_DETAIL` unchanged, lookup distinct).
- Invalid id `'77/88'` returns `NE_ERR` before queueing/starting the worker.

- [ ] **Step 2: Run the tests and verify they fail**

Run: `make test TEST=netease/lookup_tests,neexport/api_export_tests`
Expected: fail on missing `ne_api_lookup_song`/new meta fields/old offsets.

- [ ] **Step 3: Implement parser and API**

- In `patch/neparse.h`, append the two fields to `ne_meta_t` with a comment that they are the first song-detail artist entry for lookup.
- In `patch/neparse.c`, add a `ne_primary_artist(o, ol, out)` helper used by `ne_meta_song`: iterate `ar` then `artists`, take the first object with non-empty `name`, fill `artist_id` and `artist_name`. Leave `ne_artists` joined output unchanged.
- In `patch/neapi.h`, add `NE_KIND_LOOKUP` after `NE_KIND_XLYRIC`, extend the `meta` comment, and declare `ne_api_lookup_song`.
- In `patch/neapi.c`:
  - `ne_execute`: copy `job->id` into `res->song_id` for `NE_KIND_LOOKUP` too; dispatch `NE_KIND_LOOKUP` to `ne_run_song_detail`.
  - Add `ne_api_lookup_song`: validate id with `ne_id_ok`, initialize a job with `NE_KIND_LOOKUP`, copy id, enqueue with guard like `ne_api_song_detail`.

- [ ] **Step 4: Run the tests and verify they pass**

Run: `make test TEST=netease/lookup_tests,neexport/api_export_tests`
Expected: pass.

- [ ] **Step 5: Format and commit**

Run `make format`, then:
```bash
git add patch/neparse.h patch/neparse.c patch/neapi.h patch/neapi.c test/pod/neexport.py test/pod/netease.py
git commit -m "NetEase: add song-detail lookup metadata and API"
```

---

### Task 2: NetEase browser lookup flow

**Files:**
- Modify: `patch/nepage.h`, `patch/nepage.c`
- Test: `test/pod/netease.py`

**Interfaces:**
- Produces: `int nemusic_open_lookup(const char *song_id, int artist, const char *fallback_title);`
  Returns `1` once the browser opened/restacked and accepted or toasted the request; `0` when `song_id` is null/empty or `nemusic_open() < 0`.
- Consumes Task 1: `NE_KIND_LOOKUP`, `ne_api_lookup_song`, `ne_meta_t.{album,album_id,artist_id,artist_name}`.

- [ ] **Step 1: Write the failing tests**

Extend `lookup_tests(ctx)` in `test/pod/netease.py` with a route handling `/api/v3/song/detail` (song `1001`, album id `77`/name `Album X`, primary artist id `701`/name `Artist A`) and the existing album/artist routes. Add a pump helper that runs `ne_api_step` + `page_tick` until no job remains. Assert:

- `nemusic_open_lookup('1001', 0, 'Fallback')` on a closed window opens `m1plus_nemusic`, queues detail, lands on an album-tracks frame titled `Album X` (fallback `Fallback` when metadata name is empty), requests `/api/v1/album/77`, paints the album tracks, and Back returns to the root with no new request.
- `nemusic_open_lookup('1001', 1, 'Fallback')` lands on an artist L1 frame titled `Artist A` with `Hot Songs` and `Albums`; no `/api/artist/` request is made until a row is tapped; Back returns to the root.
- With the window already open on a page, a second lookup restacks and pushes on top; Back restores the previous page.
- Missing, empty or `'0'` album/artist id shows `Not found` and stays put; detail HTTP 500 shows `Can't connect` and stays put; no Wi-Fi (`m.wifi = -1`) shows `No Wi-Fi` with no request; empty song id returns 0 and opens no window.
- Timeout: start a lookup, advance `m.clock` past 30 s and `page_tick`; shows `Can't connect`, stays on current page, no page pushed.
- Cancel on Back/navigation: after an album page is open, start another lookup and click Back before its API step; `ne_api_step` returns 0 and Back's page is restored.
- Cancel on background: start a lookup, invoke bound `EVT_WINDOW_TO_BG`, verify `ne_api_step` is 0; invoke `EVT_WINDOW_TO_FG`, pump, and verify still root with no album/artist frame.
- Cancel on destroy: start a lookup, invoke bound `EVT_DESTROY`, verify `ne_api_step` is 0 and no page result is painted.
- Full stack: push seven page frames via lookups, then one more lookup; the stack depth stays seven (the top frame is replaced; seven Back presses reach the root).
- Active Move/export: with a cached song and `ne_export_arm`/`ne_export_begin`, open Moving Songs; with room, lookup pushes above it and Back returns to `Moving Songs` with `ne_export_active == 1`; with the stack full and Moving Songs on top, lookup shows `Not found`, stays on `Moving Songs` and keeps the export active.

- [ ] **Step 2: Run the tests and verify they fail**

Run: `make test TEST=netease/lookup_tests`
Expected: fail because `nemusic_open_lookup` is not implemented.

- [ ] **Step 3: Implement the browser lookup**

In `patch/nepage.h`, declare `nemusic_open_lookup` with the return contract above.

In `patch/nepage.c`:
- Add `NP_LOOKUP_NONE/ALBUM/ARTIST`, and pending state in `np`: target, `lookup_gen`, `lookup_deadline`, `lookup_title[NE_TITLE]`.
- Add `np_lookup_cancel()`: if pending, `ne_api_drop(NE_KIND_LOOKUP, np.lookup_gen)`; clear pending fields/title.
- Call `np_lookup_cancel()` at the start of `np_load`, `np_session_reset`, `neg_on_bg` and `neg_on_destroy`.
- Add `np_lookup_step(now)` called from `neg_tick`: take `ne_api_take_match(NE_KIND_LOOKUP, np.lookup_gen, &r)`. Clear pending first, copy fallback title, then:
  - `r.code != NE_OK` -> `pod_toast(TR(np_err_key(r.code)))`.
  - pick `album_id/album` or `artist_id/artist_name`; use metadata name when non-empty; missing or `"0"` id -> `pod_toast(TR("Not found"))`.
  - if `np.depth >= NP_FRAMES - 1 && np_move_kind() && ne_export_active()` -> `pod_toast(TR("Not found"))`.
  - else if `np.depth >= NP_FRAMES - 1`, `--np.depth`; then `np_push(NP_ALBUM_TRACKS, 0, title, id)` or `np_push(NP_ART_L1, 0, title, id)`.
  - free result, set `np.dirty`.
  - with no result and `now - np.lookup_deadline >= 0`: cancel, toast `Can't connect`, set `np.dirty`.
- Implement `nemusic_open_lookup`: reject null/empty id with 0; call `nemusic_open()`, return 0 on failure; cancel any previous lookup; set target/gen/deadline/fallback title; call `ne_api_lookup_song`; on immediate error cancel and toast `TR(np_err_key(r))` (return 1); call `np_arm()`; return 1. Ensure `np_lookup_cancel` runs before new fields are set so `nemusic_open`'s own load/foreground refresh cannot cancel the new lookup.

- [ ] **Step 4: Run the tests and verify they pass**

Run: `make test TEST=netease/lookup_tests,netease/ui_tests,netease/search_tests`
Expected: pass; existing browser navigation, search and cache tests stay green.

- [ ] **Step 5: Format and commit**

Run `make format`, then:
```bash
git add patch/nepage.h patch/nepage.c test/pod/netease.py
git commit -m "NetEase: open album and artist pages from a lookup"
```

---

### Task 3: Wire Now Playing Look up Album / Artist

**Files:**
- Modify: `patch/playmore.c`
- Test: `test/pod/playmore.py`

**Interfaces:**
- Consumes Task 2: `nemusic_open_lookup(const char *song_id, int artist, const char *fallback_title)`.
- Consumes existing: `ne_rec_ours(void *rec)`, `ne_rec_song_id(void *rec, char *out, unsigned cap)`, `REC_ALBUM`, `REC_ARTIST`.

- [ ] **Step 1: Write the failing tests**

In `test/pod/playmore.py`, extend `PM` with handlers for `ne_rec_ours`, `ne_rec_song_id` and `nemusic_open_lookup` (attributes `ne_ours=False`, `ne_song_id=None`, `lookup_ret=1`; log `nemusic_open_lookup` arguments). Add `netease_goto_tests` and include it in `SECTIONS`. Assert:

- For a NetEase playing record with song id `1001`, `pm_goto(0)` returns 1 and calls `nemusic_open_lookup('1001', 0, '<REC_ALBUM>')`; `pm_goto(1)` calls `nemusic_open_lookup('1001', 1, '<REC_ARTIST>')`; neither touches `sbs_playing_album`, `sbs_playing_artist`, `album_open_src`, `albums_open_src`, `albums_open_artist`, `coverflow_artist` or local navigator calls.
- Missing song id (`ne_song_id=None`) returns 0, makes no lookup call and no local fallback.
- `lookup_ret=0` returns 0 with no local fallback.
- `SONGER_FLAG` is unchanged by the NetEase branch.

- [ ] **Step 2: Run the tests and verify they fail**

Run: `make test TEST=playmore/netease_goto_tests`
Expected: fail because NetEase records still fall through to local lookup.

- [ ] **Step 3: Implement the branch**

In `patch/playmore.c` include `neplay.h` and `nepage.h`. In `pm_go_album` and `pm_go_artist`, after the null-track check and before `sbs_playing_ours()`, add the NetEase branch: if `ne_rec_ours(track)`, read `char sid[NE_ID]` via `ne_rec_song_id`; without an id return `RET_OK`; else call `nemusic_open_lookup(sid, artist, cc_str(track, artist ? REC_ARTIST : REC_ALBUM))` and return `RET_STOP` when it returns 1, else `RET_OK`. Local/Subsonic code stays below unchanged.

- [ ] **Step 4: Run the tests and verify they pass**

Run: `make test TEST=playmore,netease/lookup_tests,netease/isolation_tests`
Expected: pass; local and Subsonic lookup tests stay green.

- [ ] **Step 5: Format and commit**

Run `make format`, then:
```bash
git add patch/playmore.c test/pod/playmore.py
git commit -m "NetEase: delegate Now Playing lookups to the browser"
```

---

### Task 4: Docs and final checks

**Files:**
- Modify: `docs/modules/playmore.md`, `docs/modules/netease.md`, `docs/manual/chapters/03-playback-and-queue.md`

- [ ] **Step 1: Update the docs**

- `docs/modules/playmore.md` "Look up Album / Artist": add NetEase tracks resolve album/primary artist from song detail through a dedicated lookup API kind and open the existing NetEase album-tracks or artist L1 page; missing metadata/errors/timeout stay put with a toast; navigation/background/destroy cancels a pending lookup; active export/Move is preserved and a full stack with Move on top refuses without cancelling export.
- `docs/modules/netease.md`: mention the lookup detail kind in the API worker section and NetEase Now Playing lookup in the shared playback UI/browsing section, naming `nemusic_open_lookup` / `NE_KIND_LOOKUP` without copying signatures.
- `docs/manual/chapters/03-playback-and-queue.md` line 16: include NetEase Cloud Music tracks alongside Subsonic for **Look up Album** and **Look up Artist**.

- [ ] **Step 2: Run docs and lint checks**

Run: `make test TEST=docs` and `make lint`
Expected: both pass.

- [ ] **Step 3: Commit**

```bash
git add docs/modules/playmore.md docs/modules/netease.md docs/manual/chapters/03-playback-and-queue.md
git commit -m "Docs: document NetEase Now Playing album and artist lookup"
```
