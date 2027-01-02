/* LVGL NetEase Settings / Audio Quality / Cache cards (patch/lvneset.c, docs/modules/netease.md):
 * grouped cards on the shared lvc_view with an internal stack; the values, checks, notes and cache usage come
 * from patch/nequal.c, patch/neaudio.c and the shared card renderer. */
#include "offsets.inc"
#include "stock.h"
#include "common.h"
#include "home.h"
#include "i18n.h"
#include "nequal.h"
#include "neaudio.h"
#include "lvhost.h"
#include "lvneset.h"

#define LVNS_DEPTH 3
#define LVNS_MAX 8
#define LVNS_POLL_MS 500

enum { LVS_PAGE_SET = 0, LVS_PAGE_QUALITY = 1, LVS_PAGE_CACHE = 2 };
enum { LN_ROW_QUALITY, LN_ROW_CACHE, LN_CHECK_QUALITY, LN_CHECK_CACHE, LN_NOTE };

typedef struct {
    unsigned char kind;
    int arg;
    const char *title, *value, *glyph;
} lvns_row;

typedef struct {
    lvc_model m;
    void *win;
    int page, sp, quality, cmode;
    struct {
        int page, off;
    } stack[LVNS_DEPTH];
    lvns_row rows[LVNS_MAX];
    int nrows;
    unsigned poll_at;
    char usage[160];
} lvns_state_t;

static lvns_state_t lvns __attribute__((section(".scratch")));

static int lvns_want_page __attribute__((section(".scratch")));

static void lvn_add(unsigned char kind, int arg, const char *title, const char *value, const char *glyph) {
    if (lvns.nrows >= LVNS_MAX) return;
    lvns_row *r = &lvns.rows[lvns.nrows++];
    r->kind = kind;
    r->arg = arg;
    r->title = title;
    r->value = value;
    r->glyph = glyph;
}

static int lvn_usage_refresh(void) {
    char next[160];
    ne_cache_usage_line(next, sizeof next);
    int changed = strcmp(next, lvns.usage) != 0;
    if (changed) snprintf(lvns.usage, sizeof lvns.usage, "%s", next);
    return changed;
}

static const char *lvn_quality_text(int i) {
    const char *key = ne_quality_key(i);
    const char *s = TR(key);
    if (key[0] == 'h' && key[1] == 'r' && key[2] == 0 && strcmp(s, key) == 0) return "Hi-Res";
    return s;
}

static const char *lvn_title(int page) {
    if (page == LVS_PAGE_QUALITY) return TR("Audio Quality");
    if (page == LVS_PAGE_CACHE) return TR("NetEase Cache");
    return TR("NetEase Settings");
}

static void lvn_item(int i, lvc_item *out);

static void lvn_rebuild(void) {
    lvns.nrows = 0;
    lvns.quality = ne_quality_get();
    lvns.cmode = ne_cache_mode();
    if (lvns.page == LVS_PAGE_SET) {
        lvn_add(LN_ROW_QUALITY, 0, TR("Audio Quality"), lvn_quality_text(lvns.quality), "pod_ci_sliders_vertical");
        lvn_add(LN_ROW_CACHE, 0, TR("Cache"), TR(ne_cache_mode_key(lvns.cmode)), "pod_ci_hard_drive");
        lvn_add(LN_NOTE, 0, TR("Caches played songs on the card, up to 8 GB."), (const char *)0, (const char *)0);
    } else if (lvns.page == LVS_PAGE_QUALITY) {
        int i;
        for (i = 0; i < NE_QUALITY_N; ++i)
            lvn_add(LN_CHECK_QUALITY, i, lvn_quality_text(i), (const char *)0, (const char *)0);
    } else {
        lvn_usage_refresh();
        lvn_add(LN_CHECK_CACHE, 1, TR(ne_cache_mode_key(NE_CACHE_BACKGROUND)), (const char *)0, (const char *)0);
        lvn_add(LN_CHECK_CACHE, 0, TR(ne_cache_mode_key(NE_CACHE_OFF)), (const char *)0, (const char *)0);
        lvn_add(LN_NOTE, 0, lvns.usage, (const char *)0, (const char *)0);
    }
    lvns.m.title = lvn_title(lvns.page);
    lvns.m.large_title = 0;
    lvns.m.right_kind = 1;
    lvns.m.right_text = (const char *)0;
    lvns.m.count = lvns.nrows;
    ++lvns.m.rev;
}

static void lvn_rebuild_model(void) {
    lvn_rebuild();
    lvns.m.item = lvn_item;
    lvns.m.can_edge_pop = lvns.sp > 1;
    lvns.m.kb = 0;
    lvns.m.nav = 0;
    lvns.m.nnav = 0;
    lvns.m.title_end = 0;
    lvns.m.hold = 0;
}

static void lvn_item(int i, lvc_item *out) {
    if (i < 0 || i >= lvns.nrows) return;
    const lvns_row *r = &lvns.rows[i];
    switch (r->kind) {
    case LN_ROW_QUALITY:
    case LN_ROW_CACHE:
        out->kind = LVC_ROW;
        out->title = r->title;
        out->sub = r->value;
        out->value = r->value;
        out->glyph = r->glyph;
        out->tail = LVC_TAIL_CHEVRON;
        break;
    case LN_CHECK_QUALITY:
        out->kind = LVC_ROW;
        out->title = r->title;
        out->tail = LVC_TAIL_CHECK;
        out->val = lvns.quality == r->arg;
        break;
    case LN_CHECK_CACHE:
        out->kind = LVC_ROW;
        out->title = r->title;
        out->tail = LVC_TAIL_CHECK;
        out->val = lvns.cmode == r->arg;
        break;
    case LN_NOTE:
        out->kind = LVC_NOTE;
        out->title = r->title;
        break;
    }
}

static void lvn_push(int page) {
    if (lvns.sp >= LVNS_DEPTH || page < 0 || page > LVS_PAGE_CACHE) return;
    lvns.stack[lvns.sp - 1].off = lvc_off();
    lvns.stack[lvns.sp].page = page;
    lvns.stack[lvns.sp].off = 0;
    ++lvns.sp;
    lvns.page = page;
    if (page == LVS_PAGE_CACHE) lvns.poll_at = (unsigned)time_now_ms() + LVNS_POLL_MS;
    lvn_rebuild_model();
    lvc_reload(&lvns.m, -1, +1);
}

static void lvn_pop(void) {
    if (lvns.sp <= 1) {
        lvh_back();
        return;
    }
    --lvns.sp;
    lvns.page = lvns.stack[lvns.sp - 1].page;
    if (lvns.page == LVS_PAGE_CACHE) lvns.poll_at = (unsigned)time_now_ms() + LVNS_POLL_MS;
    lvn_rebuild_model();
    lvc_reload(&lvns.m, lvns.stack[lvns.sp - 1].off, -1);
}

static void lvn_act(int what, int arg) {
    if (lvp_act(what, arg)) return;
    if (what == LVU_BACK || what == LVC_BACK || what == LVC_BACK_POP) {
        lvn_pop();
        return;
    }
    if (what == LVC_RIGHT) {
        if (!lvh_player()) m1_open_now_playing();
        return;
    }
    if (what != LVC_TAP) return;
    int idx = arg & 0xFFF;
    if (idx < 0 || idx >= lvns.nrows) return;
    const lvns_row *r = &lvns.rows[idx];
    if (lvns.page == LVS_PAGE_SET) {
        if (r->kind == LN_ROW_QUALITY)
            lvn_push(LVS_PAGE_QUALITY);
        else if (r->kind == LN_ROW_CACHE)
            lvn_push(LVS_PAGE_CACHE);
    } else if (lvns.page == LVS_PAGE_QUALITY) {
        if (r->kind == LN_CHECK_QUALITY) {
            ne_quality_set(r->arg);
            lvn_rebuild_model();
            lvc_redraw();
        }
    } else if (lvns.page == LVS_PAGE_CACHE) {
        if (r->kind == LN_CHECK_CACHE) {
            ne_cache_set(r->arg);
            lvn_rebuild_model();
            lvc_redraw();
        }
    }
}

static int lvn_work(void) {
    if (lvp_on()) return lvp_work();
    if (!lvns.win || lvns.page != LVS_PAGE_CACHE) return 0;
    unsigned now = (unsigned)time_now_ms();
    if ((int)(now - lvns.poll_at) < 0) return 0;
    lvns.poll_at = now + LVNS_POLL_MS;
    if (!lvn_usage_refresh()) return 0;
    lvn_rebuild_model();
    lvc_redraw();
    return 1;
}

static void lvn_front(void) {
    if (lvp_front()) return;
    if (!lvns.win) return;
    if (lvns.page == LVS_PAGE_CACHE) lvns.poll_at = (unsigned)time_now_ms() + LVNS_POLL_MS;
    lvn_rebuild_model();
    lvc_redraw();
}

static lvh_park_mode lvn_park(void) { return lvns.sp > 1 ? LVH_PARK_INTERNAL : LVH_PARK_READY; }

static void lvn_suspend(void) {
    if (lvns.sp > 0) lvns.stack[lvns.sp - 1].off = lvc_off();
}

static void lvn_wake(void) {
    if (lvns.sp > 0) lvns.page = lvns.stack[lvns.sp - 1].page;
    lvn_rebuild_model();
    lvc_give(&lvns.m, lvns.sp > 0 ? lvns.stack[lvns.sp - 1].off : 0);
}

static void lvn_end(void) {
    lvp_drop();
    memset(&lvns, 0, sizeof lvns);
}

static void lvn_dark(void) { lvp_dark(); }

static int lvn_begin(void *win) {
    int page = lvns_want_page;
    lvns_want_page = -1;
    if (page < 0 || page > LVS_PAGE_CACHE) page = LVS_PAGE_SET;
    memset(&lvns, 0, sizeof lvns);
    lvns.win = win;
    lvns.sp = 1;
    lvns.stack[0].page = page;
    lvns.stack[0].off = 0;
    lvns.page = page;
    lvns.poll_at = (unsigned)time_now_ms() + LVNS_POLL_MS;
    lvn_rebuild_model();
    lvc_give(&lvns.m, -1);
    return 0;
}

static const lvh_page lvneset_page = {
    .name = "neset",
    .view = &lvc_view,
    .begin = lvn_begin,
    .act = lvn_act,
    .work = lvn_work,
    .front = lvn_front,
    .end = lvn_end,
    .dark = lvn_dark,
    .park = lvn_park,
    .suspend = lvn_suspend,
    .wake = lvn_wake,
    .player = 1,
};

int lvneset_open(int page) {
    if (page < 0 || page > LVS_PAGE_CACHE) return -1;
    lvns_want_page = page;
    int r = lvh_open(&lvneset_page);
    if (r != 0) {
        lvns_want_page = -1;
        return r;
    }
    return 0;
}

int pod_open_neset(void) { return lvneset_open(0); }
