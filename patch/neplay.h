/* NetEase Cloud Music playback bridge, URL keep-alive and Hook 51 (patch/neplay.c; docs/modules/netease.md "Playback"). */
#pragma once
#include "neparse.h"

#define NE_REC_ID_BASE 0x60000000
#define NE_LIKE_REC_ID \
    0x7e000000 /* a synthetic record id for reading the liked state of a browse row (the song id in REC_NAME; no playback slot) */
#define NE_QUEUE_MAX 500
#define NE_URL_AGE_MAX 600000u
#define NE_QUEUE_PENDING 3 /* a URL request for an uncached row is in flight */
#define NE_QUEUE_BUSY 4 /* another start or queue-add request is pending */
#define NE_QUEUE_OFF 5 /* the kill switch refuses new queue work */
/* ne_queue_take_result()'s failure answers below the UPNEXT_* refusals; each maps to an existing toast key. */
#define NE_QUEUE_NOWIFI (-9) /* Connect to Wi-Fi first */
#define NE_QUEUE_NOCLOCK (-10) /* Set the date first */
#define NE_QUEUE_NOCERT (-11) /* Certificates missing */
#define NE_QUEUE_AUTH (-12) /* Could not sign in */
#define NE_QUEUE_BLOCKED (-13) /* NetEase requested verification. Import a cookie file. */
#define NE_QUEUE_FAILED (-14) /* Try Again */
#define NE_QUEUE_CERT (-15) /* Certificate problem */

int ne_play_start(const ne_row_t *rows, int n, int start, int shuffle);
int ne_play_start_cached(const ne_row_t *rows, int n, int start, int shuffle);
/* Play Next (after == 0) / Play After (after != 0) for NetEase rows: 0 is refused by ne_queue_refusal(), UPNEXT_* or
 * NE_QUEUE_* status returned; rows keep their order. */
int ne_queue_refusal(void);
int ne_queue_add(const ne_row_t *rows, int n, int after);
/* Takes the completed async queue-add result (0: none; UPNEXT_ADDED or a refusal/error; *after gets 0 Play Next / 1 Play After). */
int ne_queue_take_result(int *after);
/* Drops any pending async queue add and its unconsumed result (page destroy / logout reset). */
void ne_queue_cancel(void);
unsigned ne_play_gen(void);
int ne_rec_ours(void *rec);
int ne_playing_ours(void);
int ne_rec_cover(void *rec, char *path, unsigned cap);
unsigned ne_rec_cover_ver(void *rec); /* cheap slot art/cached token; changes when the cover path can change */
int ne_rec_thumb(void *rec, char *path, unsigned cap);
int ne_rec_size(void *rec);
int ne_rec_level(void *rec, char *out, unsigned cap);
const char *
ne_now_cover(void *rec); /* cached file path of the playing NetEase record's cover, NULL until it lands or when none */
int ne_rec_song_id(void *rec, char *out,
                   unsigned cap); /* copies the stable NetEase song id of a queue record; 1 when written */
int ne_rec_liked(void *rec);
int ne_liked(const char *song_id); /* the current account's liked set (0 unset/unknown/absent) */
int ne_likes_ready(void); /* 1 once the current account's liked set loaded (0 unloaded/fetching/failed) */
unsigned ne_likes_gen(void); /* bumps whenever the liked set changes */
void ne_likes_need(const char *uid); /* UI-thread: fetch the liked set once per account when it can */
void ne_likes_need_at(const char *uid,
                      unsigned now_ms); /* same with the page tick's clock (no time read on the hot path) */
int ne_likes_sync(
    void); /* UI-thread: fetch the liked set for the signed-in account when its uid is known; 1 when ready */
void ne_play_cache_dropped(const char *song_id); /* cache file removed/evicted: invalidate matching playback slots */
int ne_start_playqueue(
    int idx); /* stock start_playqueue (patch/neplay.c): a stale NetEase row defers its jump, else stock's trampoline */
void ne_play_step(unsigned now_ms);
void ne_play_retime(void); /* wake/foreground: recompute the cadence; an inactive session stays stopped */
int ne_play_timer_active(void);
void ne_play_stop(void); /* explicit stop / logout: drop the session without writing the queue */
