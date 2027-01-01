/* NetEase cache export session and move destination (patch/neexport.h; docs/modules/neexport.md).
 *
 * Copyright (c) 2026 Xin. MIT licence (see LICENSE).
 */
#include "offsets.inc"
#include "stock.h"
#include "common.h"
#include "home.h"
#include "i18n.h"
#include "lvne.h"
#include "neaudio.h"
#include "necover.h"
#include "nelyric.h"
#include "neapi.h"
#include "netag.h"
#include "netfile.h"
#include "neexport.h"
#include "lvedit.h"

#define XE_MAX 2048
#define XE_TICK_MS 50u
#define XE_SLOW_MS 1000u
#define XE_COVER_WAIT_MAX 600u
#define XE_CHUNK 65536u
#define XE_ENOSPC 28
#define XE_EDQUOT 1133
#define XE_EEXIST 17

static int xe_space(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

static int xe_illegal(unsigned char c) {
    return c < 0x20 || c == 0x7f || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
           c == '>' || c == '|';
}

/* The length 2..4 that a UTF-8 lead byte opens, 0 when it opens none. */
static unsigned xe_utf8_expect(unsigned char c) {
    if (c >= 0xc2 && c <= 0xdf) return 2;
    if (c >= 0xe0 && c <= 0xef) return 3;
    if (c >= 0xf0 && c <= 0xf4) return 4;
    return 0;
}

/* The length of the well-formed UTF-8 sequence of at most n bytes at s, 0 when it is not one. */
static unsigned xe_utf8(const unsigned char *s, unsigned n) {
    unsigned len = xe_utf8_expect(s[0]), i;
    if (!len) return 0;
    if (n < len) return 0;
    for (i = 1; i < len; ++i)
        if ((s[i] & 0xc0) != 0x80) return 0;
    if (len == 3) {
        if (s[0] == 0xe0 && s[1] < 0xa0) return 0;
        if (s[0] == 0xed && s[1] >= 0xa0) return 0;
    } else if (len == 4) {
        if (s[0] == 0xf0 && s[1] < 0x90) return 0;
        if (s[0] == 0xf4 && s[1] >= 0x90) return 0;
    }
    return len;
}

static void xe_unknown(char *out, unsigned cap) {
    static const char unknown[] = "Unknown";
    unsigned i, n = cap - 1;
    for (i = 0; i < n && unknown[i]; ++i) out[i] = unknown[i];
    out[i] = 0;
}

void ne_export_component(const char *in, char *out, unsigned cap) {
    const char *s = in ? in : "";
    unsigned n = 0, a, b, o = 0, i, limit;
    int leading = 1;
    if (!out || !cap) return;
    while (s[n]) ++n;
    a = 0;
    b = n;
    while (a < b && xe_space((unsigned char)s[a])) ++a;
    while (b > a && (xe_space((unsigned char)s[b - 1]) || s[b - 1] == '.')) --b;
    if (a == b || (b - a == 1 && s[a] == '.') || (b - a == 2 && s[a] == '.' && s[a + 1] == '.')) {
        xe_unknown(out, cap);
        return;
    }
    limit = cap - 1;
    for (i = a; i < b;) {
        unsigned char c = (unsigned char)s[i];
        if (c == '.') {
            if (leading) {
                if (o < limit) out[o++] = '_';
                ++i;
                while (i < b && s[i] == '.') ++i;
                leading = 0;
                continue;
            }
            if (o >= limit) break;
            out[o++] = '.';
            ++i;
            continue;
        }
        leading = 0;
        if (c < 0x80) {
            if (o >= limit) break;
            out[o++] = xe_illegal(c) ? '_' : (char)c;
            ++i;
            continue;
        }
        {
            unsigned len = xe_utf8((const unsigned char *)s + i, b - i);
            if (!len) {
                unsigned expect = xe_utf8_expect(c), skip = 1;
                if (o >= limit) break;
                out[o++] = '_';
                while (skip < expect && i + skip < b && ((unsigned char)s[i + skip] & 0xc0) == 0x80) ++skip;
                i += skip;
                continue;
            }
            if (o + len > limit) break;
            for (unsigned k = 0; k < len; ++k) out[o++] = s[i + k];
            i += len;
        }
    }
    while (o && (out[o - 1] == ' ' || out[o - 1] == '.')) --o;
    if (!o) {
        xe_unknown(out, cap);
        return;
    }
    out[o] = 0;
}

static unsigned xe_len(const char *s) {
    unsigned n = 0;
    while (s && s[n]) ++n;
    return n;
}

static void xe_copy(char *dst, unsigned cap, const char *src) {
    unsigned n = 0;
    if (!cap) return;
    if (src)
        while (src[n] && n + 1 < cap) {
            dst[n] = src[n];
            ++n;
        }
    dst[n] = 0;
}

static int xe_root_ok(const char *root, unsigned *len) {
    static const char prefix[] = "/mnt/mmc";
    unsigned i, n, start = 0;
    if (!root) return 0;
    for (i = 0; i < 8; ++i)
        if (root[i] != prefix[i]) return 0;
    if (root[8] != '\0' && root[8] != '/') return 0;
    n = 8;
    while (root[n]) ++n;
    for (i = 0; i <= n; ++i) {
        if (i == n || root[i] == '/') {
            if (i - start == 2 && root[start] == '.' && root[start + 1] == '.') return 0;
            start = i + 1;
        }
    }
    while (n > 8 && root[n - 1] == '/') --n;
    *len = n;
    return 1;
}

/* Canonical extension for an accepted audio type, NULL otherwise. */
static const char *xe_type(const char *type) {
    unsigned i;
    static const char *const names[] = {"mp3", "flac", "m4a"};
    if (!type) return 0;
    for (unsigned t = 0; t < 3; ++t) {
        for (i = 0; type[i] && names[t][i]; ++i) {
            unsigned c = (unsigned char)type[i];
            if (c >= 'A' && c <= 'Z') c += 32;
            if (c != (unsigned char)names[t][i]) break;
        }
        if (!type[i] && !names[t][i]) return names[t];
    }
    return 0;
}

static int xe_build(char *out, unsigned cap, const char *root, unsigned rl, const char *artist, unsigned al,
                    const char *album, unsigned bl, const char *name, unsigned nl, const char *ext) {
    unsigned el = xe_len(ext), len = rl + 1 + al + 1 + bl + 1 + nl + 1 + el, p = 0, i;
    if (len >= NE_EXPORT_PATH || len >= cap) return 0;
    for (i = 0; i < rl; ++i) out[p++] = root[i];
    out[p++] = '/';
    for (i = 0; i < al; ++i) out[p++] = artist[i];
    out[p++] = '/';
    for (i = 0; i < bl; ++i) out[p++] = album[i];
    out[p++] = '/';
    for (i = 0; i < nl; ++i) out[p++] = name[i];
    out[p++] = '.';
    for (i = 0; i < el; ++i) out[p++] = ext[i];
    out[p] = 0;
    return 1;
}

int ne_export_paths(const char *root, const char *artist, const char *album, const char *title, const char *type,
                    char *audio, char *lrc, char *cover, unsigned cap) {
    char ar[NE_EXPORT_NAME], al[NE_EXPORT_NAME], ti[NE_EXPORT_NAME];
    const char *ext = xe_type(type);
    unsigned rl, alen, all, tlen;
    if (audio && cap) audio[0] = 0;
    if (lrc && cap) lrc[0] = 0;
    if (cover && cap) cover[0] = 0;
    if (!audio || !lrc || !cover || !cap || !ext || !xe_root_ok(root, &rl)) return 0;
    ne_export_component(artist, ar, sizeof ar);
    ne_export_component(album, al, sizeof al);
    ne_export_component(title, ti, sizeof ti);
    alen = xe_len(ar);
    all = xe_len(al);
    tlen = xe_len(ti);
    if (!xe_build(audio, cap, root, rl, ar, alen, al, all, ti, tlen, ext) ||
        !xe_build(lrc, cap, root, rl, ar, alen, al, all, ti, tlen, "lrc") ||
        !xe_build(cover, cap, root, rl, ar, alen, al, all, "cover", 5, "jpg")) {
        audio[0] = lrc[0] = cover[0] = 0;
        return 0;
    }
    return 1;
}

/* -------------------------------------------------------------------------------------------------------------------------------------------- session */

enum {
    XS_WAIT = 0,
    XS_DETAIL_REQ,
    XS_DETAIL_WAIT,
    XS_ALBUM_REQ,
    XS_ALBUM_WAIT,
    XS_COVER,
    XS_LYRIC,
    XS_LYRIC_WAIT,
    XS_WRITE,
    XS_WORKER,
};

typedef struct {
    char id[NE_ID];
    char title[NE_TITLE]; /* row title, updated by a successful detail */
    char cache_title[NE_TITLE], cache_artist[NE_SUB], cache_album[NE_SUB], cache_art[NE_ART], cache_type[8];
    char src[NE_AUDIO_PATH];
    char meta_title[NE_TITLE], meta_artist[NE_ARTISTS_MAX], meta_album[NE_SUB], meta_album_artist[NE_SUB];
    char meta_album_id[NE_ID], meta_cover[NE_ART];
    unsigned track, disc, year;
    char cover_cache[96], lrc_cache[96];
    int state, err, warned, stage, lyric_tried;
    unsigned pct, gen, cover_waits;
} xe_song_t;

typedef struct {
    volatile int cancel, done;
    int rc;
    volatile unsigned pct;
    char src[NE_AUDIO_PATH], type[8];
    char audio[NE_EXPORT_PATH], lrc[NE_EXPORT_PATH], cover[NE_EXPORT_PATH];
    char audio_tmp[NE_EXPORT_PATH + 8], lrc_tmp[NE_EXPORT_PATH + 8], cover_tmp[NE_EXPORT_PATH + 8];
    char cover_src[96], lrc_src[96];
    char title[NE_TITLE], artist[NE_ARTISTS_MAX], album[NE_SUB], album_artist[NE_SUB];
    unsigned track, disc, year;
} xe_job_t;

static struct {
    xe_song_t *songs;
    int n, cur, active, armed, cancel, finished;
    unsigned timer, timer_ms, auth_gen, seq, req_gen, ui_gen;
    int req_kind;
    char target[NE_EXPORT_PATH];
    xe_job_t *job;
} xe __attribute__((section(".scratch")));
static unsigned xe_mu[8] __attribute__((section(".scratch"), aligned(8)));

static int xe_timer_cb(const void *unused);
static void xe_step(void);
static void xe_update_timer(void);
static void xe_finish(void);
static void xe_cleanup_temps(const xe_job_t *j);
static void *xe_worker(void *arg);

static void xe_changed(void) { ++xe.ui_gen; }

static void xe_free_songs(void) {
    if (xe.songs) free(xe.songs);
    xe.songs = (xe_song_t *)0;
    xe.n = 0;
    xe.cur = 0;
    xe.target[0] = 0;
}

static void xe_drop_req(void) {
    if (xe.req_kind) ne_api_drop(xe.req_kind, xe.req_gen);
    xe.req_kind = 0;
    xe.req_gen = 0;
}

static unsigned xe_want_ms(void) { return m1_screen_lit() && nemusic_visible() ? XE_TICK_MS : XE_SLOW_MS; }

static void xe_update_timer(void) {
    if (!xe.active) {
        if (xe.timer) m1_timer_stop(&xe.timer);
        xe.timer = 0;
        xe.timer_ms = 0;
        return;
    }
    unsigned want = xe_want_ms();
    if (!xe.timer) {
        xe.timer = timer_add(xe_timer_cb, (void *)0, want);
        xe.timer_ms = xe.timer ? want : 0;
    } else if (xe.timer_ms != want && timer_modify(xe.timer, want) == RET_OK) {
        xe.timer_ms = want;
    }
}

void ne_export_retime(void) {
    if (xe.active) xe_update_timer();
}

void ne_export_sync(void) {
    if (!xe.active) return;
    unsigned g = xe.ui_gen;
    xe_step();
    if (xe.ui_gen != g) nemusic_export_changed();
    xe_update_timer();
}

static void xe_finish(void) {
    if (xe.timer) m1_timer_stop(&xe.timer);
    xe.timer = 0;
    xe.timer_ms = 0;
    xe_drop_req();
    if (xe.job) {
        xe.job->cancel = 1;
        xe.job = (xe_job_t *)0;
    }
    xe.active = 0;
    xe.armed = 0;
    xe.finished = 1;
    xe.cancel = 0;
    ne_cache_export_clear();
    xe_changed();
}

static int xe_type_supported(const char *type) { return xe_type(type) != (const char *)0; }

int ne_export_arm(const char *const *ids, int n) {
    if (xe.active) return 0;
    xe_free_songs();
    xe.armed = 0;
    xe.finished = 0;
    ne_cache_export_clear();
    if (!ids || n <= 0) return 0;
    if (n > XE_MAX) n = XE_MAX;
    xe_song_t *songs = (xe_song_t *)calloc((unsigned)n, sizeof *songs);
    if (!songs) return 0;
    int k = 0;
    for (int i = 0; i < n; ++i) {
        if (!ids[i] || !ids[i][0]) continue;
        int dup = 0;
        for (int j = 0; j < k; ++j)
            if (strcmp(songs[j].id, ids[i]) == 0) {
                dup = 1;
                break;
            }
        if (dup) continue;
        ne_cache_ent_t ent;
        memset(&ent, 0, sizeof ent);
        if (!ne_cache_lookup(ids[i], &ent)) continue;
        xe_song_t *s = &songs[k++];
        xe_copy(s->id, sizeof s->id, ent.song_id[0] ? ent.song_id : ids[i]);
        xe_copy(s->cache_title, sizeof s->cache_title, ent.title[0] ? ent.title : s->id);
        xe_copy(s->title, sizeof s->title, s->cache_title);
        xe_copy(s->cache_artist, sizeof s->cache_artist, ent.sub);
        xe_copy(s->cache_album, sizeof s->cache_album, ent.album);
        xe_copy(s->cache_art, sizeof s->cache_art, ent.art);
        xe_copy(s->cache_type, sizeof s->cache_type, ent.type);
        xe_copy(s->src, sizeof s->src, ent.path);
        xe_copy(s->meta_title, sizeof s->meta_title, s->cache_title);
        xe_copy(s->meta_artist, sizeof s->meta_artist, s->cache_artist);
        xe_copy(s->meta_album, sizeof s->meta_album, s->cache_album);
        xe_copy(s->meta_cover, sizeof s->meta_cover, s->cache_art);
    }
    if (k <= 0) {
        free(songs);
        return 0;
    }
    const char **ptrs = (const char **)calloc((unsigned)k, sizeof *ptrs);
    if (!ptrs) {
        free(songs);
        return 0;
    }
    for (int i = 0; i < k; ++i) ptrs[i] = songs[i].id;
    int protected_all = ne_cache_export_protect(ptrs, k);
    free(ptrs);
    if (!protected_all) {
        ne_cache_export_clear();
        free(songs);
        return 0;
    }
    {
        unsigned long long need = 0;
        for (int i = 0; i < k; ++i) {
            ne_cache_ent_t ent;
            if (ne_cache_lookup(songs[i].id, &ent)) need += ent.size;
        }
        unsigned kb = 0;
        if (m1_free_kb("/mnt/mmc", &kb) && ((unsigned long long)kb << 10) < need) {
            ne_cache_export_clear();
            free(songs);
            return 0;
        }
    }
    xe.songs = songs;
    xe.n = k;
    xe.cur = 0;
    xe.armed = 1;
    xe.finished = 0;
    return k;
}

void ne_export_disarm(void) {
    if (xe.active || !xe.armed) return;
    xe_free_songs();
    xe.armed = 0;
    ne_cache_export_clear();
}

int ne_export_begin(const char *target) {
    if (xe.active) return 0;
    if (!xe.armed || !xe.songs || xe.n <= 0) return 0;
    if (!m1_card_mounted()) return 0;
    unsigned rl = 0;
    if (!xe_root_ok(target, &rl) || rl >= sizeof xe.target) return 0;
    memcpy(xe.target, target, rl);
    xe.target[rl] = 0;
    xe.cur = 0;
    xe.cancel = 0;
    xe.req_kind = 0;
    xe.req_gen = 0;
    xe.job = (xe_job_t *)0;
    xe.auth_gen = ne_auth_gen();
    xe.active = 1;
    xe.armed = 0;
    xe.finished = 0;
    xe_update_timer();
    if (!xe.timer) {
        xe.active = 0;
        xe.armed = 1;
        return 0;
    }
    return 1;
}

int ne_export_move_open(const char *start) { return lvlupick_open_destination(ne_export_begin, start); }

int ne_export_active(void) { return xe.active; }

const char *ne_export_target(void) { return xe.target[0] ? xe.target : (const char *)0; }

int ne_export_count(void) { return xe.songs ? xe.n : 0; }

int ne_export_row(int i, ne_export_row_t *out) {
    if (!out || !xe.songs || i < 0 || i >= xe.n) return 0;
    const xe_song_t *s = &xe.songs[i];
    memset(out, 0, sizeof *out);
    xe_copy(out->id, sizeof out->id, s->id);
    xe_copy(out->title, sizeof out->title, s->title);
    out->state = s->state;
    out->pct = s->pct;
    out->err = s->err;
    return 1;
}

unsigned ne_export_fail_count(void) {
    unsigned n = 0;
    if (xe.songs)
        for (int i = 0; i < xe.n; ++i)
            if (xe.songs[i].state == 3) ++n;
    return n;
}

unsigned ne_export_warn_count(void) {
    unsigned n = 0;
    if (xe.songs)
        for (int i = 0; i < xe.n; ++i)
            if (xe.songs[i].state == 2 && xe.songs[i].warned) ++n;
    return n;
}

void ne_export_cancel(void) {
    if (!xe.active) {
        if (xe.armed) ne_export_disarm();
        return;
    }
    xe.cancel = 1;
    if (xe.job) {
        __sync_synchronize();
        xe.job->cancel = 1;
        return;
    }
    xe_drop_req();
    if (xe.songs && xe.cur >= 0 && xe.cur < xe.n) {
        xe_song_t *s = &xe.songs[xe.cur];
        if (s->state == 1) {
            s->state = 0;
            s->pct = 0;
            s->err = 0;
            s->stage = XS_WAIT;
        }
    }
    xe_finish();
}

void ne_export_close(void) {
    if (xe.active) return;
    xe_free_songs();
    xe.armed = 0;
    xe.finished = 0;
    xe.req_kind = 0;
    xe.req_gen = 0;
    ne_cache_export_clear();
}

int ne_export_retry(void) {
    if (xe.active || !xe.songs || xe.n <= 0) return 0;
    int first = -1;
    for (int i = 0; i < xe.n; ++i) {
        xe_song_t *s = &xe.songs[i];
        if (s->state != 3 || s->err == NE_XE_KEPT) continue;
        s->state = 0;
        s->pct = 0;
        s->err = 0;
        s->warned = 0;
        s->stage = XS_WAIT;
        s->cover_waits = 0;
        s->lyric_tried = 0;
        s->cover_cache[0] = 0;
        s->lrc_cache[0] = 0;
        if (first < 0) first = i;
    }
    if (first < 0) return 0;
    xe.cur = first;
    xe.cancel = 0;
    xe.finished = 0;
    xe.active = 1;
    xe_update_timer();
    if (!xe.timer) {
        xe.active = 0;
        return 0;
    }
    xe_changed();
    return 1;
}

const char *ne_export_err_key(int err) {
    switch (err) {
    case NE_XE_EXISTS:
        return "File exists";
    case NE_XE_FORMAT:
        return "Unsupported format";
    case NE_XE_CARD:
        return "Card is full";
    case NE_XE_IO:
    case NE_XE_TRY:
        return "Try Again";
    case NE_XE_KEPT:
        return "Cache kept";
    default:
        return (const char *)0;
    }
}

/* -------------------------------------------------------------------------------------------------------------------------------------------- UI step */

static void xe_announce(void) {
    unsigned moved = 0;
    if (xe.songs)
        for (int i = 0; i < xe.n; ++i)
            if (xe.songs[i].state == 2) ++moved;
    unsigned fail = ne_export_fail_count(), warn = ne_export_warn_count();
    char msg[192], part[64];
    if (moved == 1)
        snprintf(msg, sizeof msg, "%s", TR("Moved 1 song"));
    else
        m1_fmt(msg, sizeof msg, TR("Moved %d songs"), (int)moved);
    if (fail) {
        m1_fmt(part, sizeof part, TR("%d failed"), (int)fail);
        m1_cat(msg, sizeof msg, " \xc2\xb7 ");
        m1_cat(msg, sizeof msg, part);
    }
    if (warn) {
        if (warn == 1)
            snprintf(part, sizeof part, "%s", TR("1 warning"));
        else
            m1_fmt(part, sizeof part, TR("%d warnings"), (int)warn);
        m1_cat(msg, sizeof msg, " \xc2\xb7 ");
        m1_cat(msg, sizeof msg, part);
    }
    pod_toast(msg);
}

static unsigned xe_next_gen(void) { return ++xe.seq; }

static void xe_merge_detail(xe_song_t *s, const ne_meta_t *m) {
    if (m->title[0]) {
        int changed = strcmp(s->title, m->title) != 0;
        xe_copy(s->meta_title, sizeof s->meta_title, m->title);
        xe_copy(s->title, sizeof s->title, m->title);
        if (changed) xe_changed();
    }
    if (m->artist[0]) xe_copy(s->meta_artist, sizeof s->meta_artist, m->artist);
    if (m->album[0]) xe_copy(s->meta_album, sizeof s->meta_album, m->album);
    if (m->album_artist[0]) xe_copy(s->meta_album_artist, sizeof s->meta_album_artist, m->album_artist);
    if (m->album_id[0]) xe_copy(s->meta_album_id, sizeof s->meta_album_id, m->album_id);
    if (m->cover_url[0]) xe_copy(s->meta_cover, sizeof s->meta_cover, m->cover_url);
    if (m->track) s->track = m->track;
    if (m->disc) s->disc = m->disc;
    if (m->year) s->year = m->year;
}

static void xe_merge_album(xe_song_t *s, const ne_meta_t *m) {
    if (m->album_artist[0]) xe_copy(s->meta_album_artist, sizeof s->meta_album_artist, m->album_artist);
    if (m->album[0]) xe_copy(s->meta_album, sizeof s->meta_album, m->album);
    if (m->cover_url[0] && !s->meta_cover[0]) xe_copy(s->meta_cover, sizeof s->meta_cover, m->cover_url);
    if (m->track) s->track = m->track;
    if (m->disc) s->disc = m->disc;
    if (m->year) s->year = m->year;
}

static int xe_tmp_path(char *out, unsigned cap, const char *base) {
    static const char suf[] = ".m1tmp";
    unsigned n = xe_len(base);
    if (n + 6 >= cap) return 0;
    memcpy(out, base, n);
    memcpy(out + n, suf, 7);
    return 1;
}

static void xe_song_fail(xe_song_t *s, int err) {
    s->state = 3;
    s->err = err;
    xe_changed();
}

static int xe_job_start(xe_song_t *s) {
    xe_job_t *j = (xe_job_t *)calloc(1, sizeof *j);
    if (!j) return 0;
    if (!ne_export_paths(xe.target, s->meta_artist, s->meta_album, s->meta_title, s->cache_type, j->audio, j->lrc,
                         j->cover, NE_EXPORT_PATH) ||
        !xe_tmp_path(j->audio_tmp, sizeof j->audio_tmp, j->audio) ||
        !xe_tmp_path(j->lrc_tmp, sizeof j->lrc_tmp, j->lrc) ||
        !xe_tmp_path(j->cover_tmp, sizeof j->cover_tmp, j->cover)) {
        free(j);
        return 0;
    }
    xe_copy(j->src, sizeof j->src, s->src);
    xe_copy(j->type, sizeof j->type, s->cache_type);
    xe_copy(j->cover_src, sizeof j->cover_src, s->cover_cache);
    xe_copy(j->lrc_src, sizeof j->lrc_src, s->lrc_cache);
    xe_copy(j->title, sizeof j->title, s->meta_title);
    xe_copy(j->artist, sizeof j->artist, s->meta_artist);
    xe_copy(j->album, sizeof j->album, s->meta_album);
    xe_copy(j->album_artist, sizeof j->album_artist, s->meta_album_artist);
    j->track = s->track;
    j->disc = s->disc;
    j->year = s->year;
    xe.job = j;
    s->stage = XS_WORKER;
    xe_cleanup_temps(j);
    unsigned long th = 0;
    if (pthread_create(&th, (const void *)0, xe_worker, j) != 0) {
        xe.job = (xe_job_t *)0;
        free(j);
        return 0;
    }
    pthread_detach(th);
    if (xe.cancel) j->cancel = 1;
    return 1;
}

static void xe_step(void) {
    if (!xe.active) return;
    if (!xe.cancel && (home_off() || ne_auth_gen() != xe.auth_gen)) {
        xe.cancel = 1;
        xe_drop_req();
        if (xe.job) {
            __sync_synchronize();
            xe.job->cancel = 1;
        }
    }
    if (xe.job) {
        xe_job_t *j = xe.job;
        int done, rc;
        unsigned pct;
        pthread_mutex_lock(xe_mu);
        done = j->done;
        rc = j->rc;
        pct = j->pct;
        pthread_mutex_unlock(xe_mu);
        xe_song_t *s = (xe.cur >= 0 && xe.cur < xe.n) ? &xe.songs[xe.cur] : (xe_song_t *)0;
        if (s && pct < 100 && s->pct != pct) {
            s->pct = pct;
            xe_changed();
        }
        if (!done) {
            xe_update_timer();
            return;
        }
        xe.job = (xe_job_t *)0;
        if (s) {
            if (rc == NE_XE_OK) {
                int removed = ne_cache_remove(s->id);
                int kept = 0;
                if (!removed) {
                    if (!m1_card_mounted())
                        kept = 1;
                    else if (ne_cache_lookup(s->id, (ne_cache_ent_t *)0) || access(s->src, F_OK) == 0)
                        kept = 1;
                }
                if (kept) {
                    s->state = 2;
                    s->pct = 100;
                    s->err = NE_XE_KEPT;
                    s->warned = 1;
                } else {
                    s->state = 2;
                    s->pct = 100;
                    s->err = 0;
                }
                xe.cur++;
                xe_changed();
                if (xe.cancel) {
                    free(j);
                    xe_finish();
                    return;
                }
            } else if (rc == NE_XE_CANCEL || xe.cancel) {
                s->state = 0;
                s->pct = 0;
                s->err = 0;
                s->stage = XS_WAIT;
                free(j);
                xe_finish();
                return;
            } else {
                s->state = 3;
                s->err = rc;
                xe.cur++;
                xe_changed();
            }
        }
        free(j);
    }
    if (xe.cancel) {
        if (xe.songs && xe.cur >= 0 && xe.cur < xe.n) {
            xe_song_t *s = &xe.songs[xe.cur];
            if (s->state == 1) {
                s->state = 0;
                s->pct = 0;
                s->err = 0;
                s->stage = XS_WAIT;
            }
        }
        xe_finish();
        return;
    }
    for (;;) {
        if (xe.cur >= xe.n) {
            xe_announce();
            xe_finish();
            return;
        }
        xe_song_t *s = &xe.songs[xe.cur];
        if (s->state == 2) {
            xe.cur++;
            continue;
        }
        if (s->stage == XS_WAIT) {
            s->state = 1;
            s->pct = 0;
            s->err = 0;
            s->warned = 0;
            s->cover_cache[0] = 0;
            s->lrc_cache[0] = 0;
            s->cover_waits = 0;
            s->lyric_tried = 0;
            xe_changed();
            if (!xe_type_supported(s->cache_type)) {
                xe_song_fail(s, NE_XE_FORMAT);
                xe.cur++;
                continue;
            }
            s->stage = XS_DETAIL_REQ;
        }
        switch (s->stage) {
        case XS_DETAIL_REQ: {
            unsigned gen = xe_next_gen();
            s->gen = gen;
            if (ne_api_song_detail(s->id, gen) == NE_OK) {
                xe.req_kind = NE_KIND_DETAIL;
                xe.req_gen = gen;
                s->stage = XS_DETAIL_WAIT;
                xe_update_timer();
                return;
            }
            s->stage = XS_COVER;
            break;
        }
        case XS_DETAIL_WAIT: {
            ne_result_t r;
            if (!ne_api_take_match(NE_KIND_DETAIL, s->gen, &r)) {
                xe_update_timer();
                return;
            }
            xe.req_kind = 0;
            xe.req_gen = 0;
            if (r.code == NE_OK) xe_merge_detail(s, &r.meta);
            ne_result_free(&r);
            s->stage = s->meta_album_id[0] ? XS_ALBUM_REQ : XS_COVER;
            break;
        }
        case XS_ALBUM_REQ: {
            unsigned gen = xe_next_gen();
            s->gen = gen;
            if (ne_api_album_detail(s->meta_album_id, s->id, gen) == NE_OK) {
                xe.req_kind = NE_KIND_ALBUM_META;
                xe.req_gen = gen;
                s->stage = XS_ALBUM_WAIT;
                xe_update_timer();
                return;
            }
            s->stage = XS_COVER;
            break;
        }
        case XS_ALBUM_WAIT: {
            ne_result_t r;
            if (!ne_api_take_match(NE_KIND_ALBUM_META, s->gen, &r)) {
                xe_update_timer();
                return;
            }
            xe.req_kind = 0;
            xe.req_gen = 0;
            if (r.code == NE_OK) xe_merge_album(s, &r.meta);
            ne_result_free(&r);
            s->stage = XS_COVER;
            break;
        }
        case XS_COVER: {
            s->cover_cache[0] = 0;
            if (!s->meta_cover[0] || s->cover_waits >= XE_COVER_WAIT_MAX) {
                s->warned = 1;
                s->stage = XS_LYRIC;
                break;
            }
            int cr = ne_cached_cover_get(s->meta_cover, s->cover_cache, sizeof s->cover_cache);
            if (cr == 1) {
                s->stage = XS_LYRIC;
                break;
            }
            if (cr == 0) {
                s->cover_waits++;
                xe_update_timer();
                return;
            }
            s->cover_cache[0] = 0;
            s->warned = 1;
            s->stage = XS_LYRIC;
            break;
        }
        case XS_LYRIC: {
            s->lrc_cache[0] = 0;
            if (ne_lyric_cache_exists(s->id)) {
                ne_lyric_cache_path(s->id, s->lrc_cache, sizeof s->lrc_cache);
                s->stage = XS_WRITE;
                break;
            }
            if (!s->lyric_tried) {
                s->lyric_tried = 1;
                unsigned gen = xe_next_gen();
                s->gen = gen;
                if (ne_api_export_lyric(s->id, gen) == NE_OK) {
                    xe.req_kind = NE_KIND_XLYRIC;
                    xe.req_gen = gen;
                    s->stage = XS_LYRIC_WAIT;
                    xe_update_timer();
                    return;
                }
                s->warned = 1;
            }
            s->stage = XS_WRITE;
            break;
        }
        case XS_LYRIC_WAIT: {
            ne_result_t r;
            if (!ne_api_take_match(NE_KIND_XLYRIC, s->gen, &r)) {
                xe_update_timer();
                return;
            }
            xe.req_kind = 0;
            xe.req_gen = 0;
            int have = r.code == NE_OK && ne_lyric_cache_exists(s->id);
            if (have)
                ne_lyric_cache_path(s->id, s->lrc_cache, sizeof s->lrc_cache);
            else
                s->warned = 1;
            ne_result_free(&r);
            s->stage = XS_WRITE;
            break;
        }
        case XS_WRITE: {
            if (!xe_job_start(s)) {
                xe_song_fail(s, NE_XE_IO);
                xe.cur++;
                continue;
            }
            xe_update_timer();
            return;
        }
        case XS_WORKER:
            xe_update_timer();
            return;
        default:
            xe_song_fail(s, NE_XE_IO);
            xe.cur++;
            break;
        }
    }
}

static int xe_timer_cb(const void *unused) {
    (void)unused;
    xe.timer = 0;
    xe.timer_ms = 0;
    unsigned g = xe.ui_gen;
    xe_step();
    if (xe.ui_gen != g) nemusic_export_changed();
    xe_update_timer();
    return RET_OK;
}

/* -------------------------------------------------------------------------------------------------------------------------------------------- worker */

static int xe_errno_code(void) {
    int e = *__errno_location();
    return e == XE_ENOSPC || e == XE_EDQUOT ? NE_XE_CARD : NE_XE_IO;
}

static int xe_mkdirs(const char *file) {
    char dir[NE_EXPORT_PATH];
    unsigned slash = 0, i;
    for (i = 0; file[i]; ++i)
        if (file[i] == '/') slash = i;
    if (!slash) return 0;
    for (i = 1; i <= slash; ++i) {
        if (i != slash && file[i] != '/') continue;
        if (i >= sizeof dir) return 0;
        memcpy(dir, file, i);
        dir[i] = 0;
        if (i <= 8) continue; /* /mnt/mmc itself */
        if (access(dir, F_OK) == 0) continue;
        if (mkdir(dir, 0755) != 0 && access(dir, F_OK) != 0) return 0;
    }
    return 1;
}

static void xe_cleanup_temps(const xe_job_t *j) {
    unlink(j->audio_tmp);
    unlink(j->lrc_tmp);
    unlink(j->cover_tmp);
}

/* Atomically reserve dst with an empty exclusive file; NE_XE_EXISTS when something already exists. */
static int xe_reserve(const char *dst) {
    int fd = open(dst, O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0) {
        int e = *__errno_location();
        return e == XE_EEXIST ? NE_XE_EXISTS : e == XE_ENOSPC || e == XE_EDQUOT ? NE_XE_CARD : NE_XE_IO;
    }
    if (close(fd) != 0) {
        int rc = xe_errno_code();
        unlink(dst);
        return rc;
    }
    return NE_XE_OK;
}

/* Destination folder of an export file (same folder for audio, .lrc and cover). */
static void xe_out_dir(const char *file, char *dir, unsigned cap) {
    unsigned slash = 0, i;
    for (i = 0; file[i]; ++i)
        if (file[i] == '/') slash = i;
    if (slash >= cap) slash = cap - 1;
    for (i = 0; i < slash; ++i) dir[i] = file[i];
    dir[slash] = 0;
}

/* Sync tmp, reserve dst (never replacing an existing file), then rename tmp over our own reservation and sync its
 * folder. A failure after the rename leaves committed=1 so the worker unlinks the output and keeps the cache. */
static int xe_commit(const char *tmp, const char *dst, const char *dir, int *committed) {
    int fd = open(tmp, O_RDWR, 0);
    int synced = fd >= 0 && fsync(fd) == 0;
    if (fd >= 0 && close(fd) != 0) synced = 0;
    if (!synced) {
        unlink(tmp);
        return NE_XE_IO;
    }
    int rc = xe_reserve(dst);
    if (rc != NE_XE_OK) return rc;
    if (rename(tmp, dst) != 0) {
        rc = xe_errno_code();
        unlink(dst);
        return rc;
    }
    *committed = 1;
    return net_sync_dir(dir) ? NE_XE_OK : NE_XE_IO;
}

/* Copy one small sidecar (cover or cached LRC) through a temp file, checking cancel on 64 KiB boundaries. */
static int xe_copy_cancel(xe_job_t *j, const char *src, const char *dst, unsigned char *buf) {
    int sfd = open(src, O_RDONLY, 0), dfd = -1, rc = NE_XE_OK;
    if (sfd < 0) return xe_errno_code();
    dfd = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (dfd < 0) {
        rc = xe_errno_code();
        goto done;
    }
    for (;;) {
        if (j->cancel) {
            rc = NE_XE_CANCEL;
            break;
        }
        int r = read(sfd, buf, XE_CHUNK);
        if (r < 0) {
            rc = xe_errno_code();
            break;
        }
        if (r == 0) break;
        if (j->cancel) {
            rc = NE_XE_CANCEL;
            break;
        }
        if (!m1_write_all(dfd, buf, (unsigned)r)) {
            rc = xe_errno_code();
            break;
        }
    }
    if (rc == NE_XE_OK && fsync(dfd) != 0) rc = xe_errno_code();
done:
    if (dfd >= 0 && close(dfd) != 0 && rc == NE_XE_OK) rc = xe_errno_code();
    close(sfd);
    if (rc != NE_XE_OK) unlink(dst);
    return rc;
}

static void xe_job_finish(xe_job_t *j, int rc) {
    pthread_mutex_lock(xe_mu);
    j->rc = rc;
    if (rc == NE_XE_OK) j->pct = 100;
    __sync_synchronize();
    j->done = 1;
    pthread_mutex_unlock(xe_mu);
}

static int xe_audio_step(void *ctx, unsigned long long done, unsigned long long total) {
    xe_job_t *j = (xe_job_t *)ctx;
    if (j->cancel) return 1;
    if (total && j->pct < 65) {
        unsigned t = total > 0xffffffffull ? 0xffffffffu : (unsigned)total;
        unsigned d = done > 0xffffffffull ? 0xffffffffu : (unsigned)done;
        unsigned step = t / 200u;
        if (!step) step = 1;
        unsigned add = d / step; /* 0..200 -> half percent */
        if (add > 90u) add = 90u;
        unsigned pct = 20u + add / 2u;
        if (pct > 65u) pct = 65u;
        if (pct > j->pct) j->pct = pct;
    }
    return 0;
}

static void *xe_worker(void *arg) {
    xe_job_t *j = (xe_job_t *)arg;
    int rc = NE_XE_OK;
    int lrc_committed = 0, cover_committed = 0, audio_committed = 0;
    int cover_written = 0, lrc_written = 0;
    char *lyrics = (char *)0;
    unsigned char *buf = (unsigned char *)0;
    char out_dir[NE_EXPORT_PATH];
    int typ = nt_type_of(j->type);

    if (j->cancel) {
        rc = NE_XE_CANCEL;
        goto done;
    }
    if (!typ) {
        rc = NE_XE_FORMAT;
        goto done;
    }
    if (access(j->src, F_OK) != 0) {
        rc = NE_XE_TRY;
        goto done;
    }
    if (access(j->audio, F_OK) == 0 || access(j->lrc, F_OK) == 0) {
        rc = NE_XE_EXISTS;
        goto done;
    }
    if (!xe_mkdirs(j->audio)) {
        rc = xe_errno_code();
        goto done;
    }
    if (j->cancel) {
        rc = NE_XE_CANCEL;
        goto done;
    }
    j->pct = 5;
    xe_out_dir(j->audio, out_dir, sizeof out_dir);

    int have_cover = j->cover_src[0] && access(j->cover_src, F_OK) == 0;
    int have_lrc = j->lrc_src[0] && access(j->lrc_src, F_OK) == 0;
    buf = (unsigned char *)calloc(XE_CHUNK, 1);
    if (!buf) {
        rc = NE_XE_IO;
        goto done;
    }
    if (have_lrc) {
        unsigned ln = 0;
        lyrics = m1_read_file(j->lrc_src, NE_LYRIC_CAP + 4, &ln);
        if (!lyrics) have_lrc = 0;
    }
    if (have_cover && access(j->cover, F_OK) != 0) {
        rc = xe_copy_cancel(j, j->cover_src, j->cover_tmp, buf);
        if (rc != NE_XE_OK) goto done;
        cover_written = 1;
        j->pct = 15;
    }
    if (j->cancel) {
        rc = NE_XE_CANCEL;
        goto done;
    }
    {
        nt_job_t nt;
        memset(&nt, 0, sizeof nt);
        nt.src = j->src;
        nt.dst = j->audio_tmp;
        nt.type = typ;
        nt.title = j->title;
        nt.artist = j->artist;
        nt.album_artist = j->album_artist;
        nt.album = j->album;
        nt.lyrics = lyrics;
        nt.track = j->track;
        nt.disc = j->disc;
        nt.year = j->year;
        nt.cover_path = have_cover ? j->cover_src : (const char *)0;
        int wr = nt_write_step(&nt, xe_audio_step, j);
        if (wr != NT_OK) {
            if (wr == NT_ECANCEL || j->cancel)
                rc = NE_XE_CANCEL;
            else if (access(j->src, F_OK) != 0)
                rc = NE_XE_TRY;
            else if (wr == NT_ENOSPC)
                rc = NE_XE_CARD;
            else if (wr == NT_EFORMAT)
                rc = NE_XE_FORMAT;
            else
                rc = xe_errno_code();
            goto done;
        }
        j->pct = 65;
    }
    if (j->cancel) {
        rc = NE_XE_CANCEL;
        goto done;
    }
    if (have_lrc) {
        rc = xe_copy_cancel(j, j->lrc_src, j->lrc_tmp, buf);
        if (rc != NE_XE_OK) goto done;
        lrc_written = 1;
        j->pct = 80;
    }
    if (j->cancel) {
        rc = NE_XE_CANCEL;
        goto done;
    }
    if (lrc_written) {
        rc = xe_commit(j->lrc_tmp, j->lrc, out_dir, &lrc_committed);
        if (rc != NE_XE_OK) goto done;
    }
    if (cover_written) {
        if (j->cancel) {
            rc = NE_XE_CANCEL;
            goto done;
        }
        rc = xe_commit(j->cover_tmp, j->cover, out_dir, &cover_committed);
        if (rc == NE_XE_EXISTS) {
            unlink(j->cover_tmp); /* another writer created cover.jpg meanwhile: keep it */
            rc = NE_XE_OK;
        } else if (rc != NE_XE_OK) {
            goto done;
        }
    }
    if (j->cancel) {
        rc = NE_XE_CANCEL;
        goto done;
    }
    j->pct = 90;
    rc = xe_commit(j->audio_tmp, j->audio, out_dir, &audio_committed);
    if (rc != NE_XE_OK) goto done;
    rc = NE_XE_OK;
done:
    if (lyrics) free(lyrics);
    if (buf) free(buf);
    if (rc != NE_XE_OK) {
        xe_cleanup_temps(j);
        if (lrc_committed) unlink(j->lrc);
        if (cover_committed) unlink(j->cover);
        if (audio_committed) unlink(j->audio);
    }
    xe_job_finish(j, rc);
    return (void *)0;
}
