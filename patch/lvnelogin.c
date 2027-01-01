/* LVGL NetEase Sign In / Account page (patch/lvnelogin.c, docs/modules/netease.md "Sign-in and account"):
 * grouped cards on the shared lvc_view. The QR hero, wrapping notes, action pills and account/destructive rows
 * come from the shared card renderer; patch/nelogin.c owns the API/state machine. */
#include "offsets.inc"
#include "stock.h"
#include "common.h"
#include "home.h"
#include "i18n.h"
#include "neapi.h"
#include "necode.h"
#include "neplay.h"
#include "nelogin.h"
#include "lvhost.h"
#include "lvnelogin.h"

#define LVNL_MAX 12

enum { LN_QR, LN_NOTE, LN_GAP, LN_PILL_RETRY, LN_PILL_IMPORT, LN_ACCOUNT, LN_LOGOUT };

typedef struct {
    unsigned char kind;
    const char *title, *sub;
} lvnl_row;

static struct {
    void *win;
    lvc_model m;
    lvnl_row rows[LVNL_MAX];
    int nrows;
    int off;
    int modal;
    unsigned seen_rev;
    const unsigned char *qr;
    char note[512];
} lvnl_s __attribute__((section(".scratch")));

static int lvnl_want_import __attribute__((section(".scratch")));

static void lvnl_add(unsigned char kind, const char *title, const char *sub) {
    if (lvnl_s.nrows >= LVNL_MAX) return;
    lvnl_s.rows[lvnl_s.nrows].kind = kind;
    lvnl_s.rows[lvnl_s.nrows].title = title;
    lvnl_s.rows[lvnl_s.nrows].sub = sub;
    ++lvnl_s.nrows;
}

static void lvnl_note_text(const nelogin_view_t *v) {
    lvnl_s.note[0] = 0;
    if (!v->status_key) return;
    if (v->status_import)
        snprintf(lvnl_s.note, sizeof lvnl_s.note, "%s\n%s", TR(v->status_key), NE_COOKIE_IMPORT);
    else
        snprintf(lvnl_s.note, sizeof lvnl_s.note, "%s", TR(v->status_key));
}

static void lvnl_item(int i, lvc_item *out) {
    if (i < 0 || i >= lvnl_s.nrows) return;
    const lvnl_row *r = &lvnl_s.rows[i];
    switch (r->kind) {
    case LN_QR:
        out->kind = LVC_HERO;
        out->qr = lvnl_s.qr;
        out->qr_size = NEQR_SIDE;
        break;
    case LN_NOTE:
        out->kind = LVC_NOTE;
        out->title = r->title;
        out->flags = LVC_F_CENTER;
        break;
    case LN_GAP:
        out->kind = LVC_GAP;
        break;
    case LN_PILL_RETRY:
        out->kind = LVC_PILL;
        out->title = r->title;
        out->flags = LVC_F_ACCENT;
        break;
    case LN_PILL_IMPORT:
        out->kind = LVC_PILL;
        out->title = r->title;
        break;
    case LN_ACCOUNT:
        out->kind = LVC_ROW;
        out->title = r->title;
        out->sub = r->sub;
        out->flags = LVC_F_NOTAP;
        out->tail = LVC_TAIL_NONE;
        break;
    case LN_LOGOUT:
        out->kind = LVC_ROW;
        out->title = r->title;
        out->flags = LVC_F_RED;
        out->tail = LVC_TAIL_NONE;
        break;
    }
}

static void lvnl_rebuild(void) {
    nelogin_view_t v;
    nelogin_ui_view(&v);
    lvnl_s.nrows = 0;
    lvnl_s.qr = 0;
    lvnl_s.note[0] = 0;
    if (!v.logged) {
        lvnl_s.qr = v.show_qr ? v.qr_bits : 0;
        if (v.show_qr) lvnl_add(LN_QR, 0, 0);
        lvnl_note_text(&v);
        if (v.status_key) lvnl_add(LN_NOTE, lvnl_s.note, 0);
        if (v.show_retry) lvnl_add(LN_PILL_RETRY, TR(v.retry_key), 0);
        if (v.show_import) lvnl_add(LN_PILL_IMPORT, TR("Import Cookie"), 0);
    } else {
        lvnl_add(LN_ACCOUNT, v.nick && v.nick[0] ? v.nick : TR("Account"), TR(v.vip ? "VIP member" : "Standard"));
        if (v.status_key) {
            lvnl_note_text(&v);
            lvnl_add(LN_NOTE, lvnl_s.note, 0);
        }
        if (v.show_retry) lvnl_add(LN_PILL_RETRY, TR(v.retry_key), 0);
        if (v.show_import) lvnl_add(LN_PILL_IMPORT, TR("Import Cookie"), 0);
        if (v.show_logout) {
            lvnl_add(LN_GAP, 0, 0);
            lvnl_add(LN_LOGOUT, TR("Sign Out"), 0);
        }
    }
    lvnl_s.m.title = TR(v.logged ? "Account" : "Sign In");
    lvnl_s.m.large_title = 0;
    lvnl_s.m.right_kind = 1;
    lvnl_s.m.right_text = 0;
    lvnl_s.m.count = lvnl_s.nrows;
    lvnl_s.m.item = lvnl_item;
    lvnl_s.m.can_edge_pop = 0;
    lvnl_s.m.kb = 0;
    lvnl_s.m.nav = 0;
    lvnl_s.m.nnav = 0;
    lvnl_s.m.title_end = 0;
    lvnl_s.m.hold = 0;
    ++lvnl_s.m.rev;
}

static void lvnl_refresh(void) {
    if (!lvnl_s.win) return;
    lvnl_s.seen_rev = nelogin_ui_rev();
    lvnl_rebuild();
    lvc_redraw();
}

static void lvnl_act(int what, int arg) {
    if (lvp_act(what, arg)) return;
    if (what == LVU_BACK || what == LVC_BACK || what == LVC_BACK_POP) {
        lvh_back();
        return;
    }
    if (what == LVC_RIGHT) {
        if (!lvh_player()) m1_open_now_playing();
        return;
    }
    if (what != LVC_TAP || lvnl_s.modal) return;
    int idx = arg & 0xFFF;
    if (idx < 0 || idx >= lvnl_s.nrows) return;
    unsigned char kind = lvnl_s.rows[idx].kind;
    if (kind == LN_PILL_RETRY) {
        nelogin_ui_retry();
    } else if (kind == LN_PILL_IMPORT) {
        nelogin_ui_import();
    } else if (kind == LN_LOGOUT) {
        int yes = 0;
        if (nelogin_ui_can_logout()) {
            lvnl_s.modal = 1;
            yes = pod_confirm(TR("Sign out? Playback stops and downloads are cleared."));
            lvnl_s.modal = 0;
        }
        if (yes) nelogin_ui_logout();
    }
    if (nelogin_ui_take_close()) {
        lvh_back();
        return;
    }
    lvnl_refresh();
}

static int lvnl_work(void) {
    if (lvp_on()) return lvp_work();
    if (!lvnl_s.win || lvnl_s.modal) return 0;
    int changed = nelogin_ui_tick();
    if (nelogin_ui_take_close()) {
        lvh_back();
        return 1;
    }
    if (changed || nelogin_ui_rev() != lvnl_s.seen_rev) {
        lvnl_refresh();
        return 1;
    }
    return 0;
}

static void lvnl_front(void) {
    if (lvp_front()) return;
    if (!lvnl_s.win) return;
    lvnl_s.modal = 0;
    nelogin_ui_tick();
    /* A close requested by a result waits for lvnl_work: front() runs before the host relocks the
     * bitmap (and on the tick-away path without a post-front guard), so lvh_back here is unsafe. */
    ne_play_retime();
    lvnl_refresh();
}

static void lvnl_suspend(void) {
    if (lvnl_s.win) lvnl_s.off = lvc_off();
}

static void lvnl_wake(void) {
    lvnl_s.seen_rev = nelogin_ui_rev();
    lvnl_rebuild();
    lvc_give(&lvnl_s.m, lvnl_s.off);
}

static void lvnl_end(void) {
    nelogin_ui_detach();
    lvp_drop();
    memset(&lvnl_s, 0, sizeof lvnl_s);
}

static void lvnl_dark(void) { lvp_dark(); }

static int lvnl_begin(void *win) {
    int want = lvnl_want_import;
    lvnl_want_import = 0;
    memset(&lvnl_s, 0, sizeof lvnl_s);
    lvnl_s.win = win;
    nelogin_ui_attach(want);
    lvnl_s.seen_rev = nelogin_ui_rev();
    lvnl_rebuild();
    lvc_give(&lvnl_s.m, -1);
    return 0;
}

static const lvh_page lvnl_page = {
    .name = "signin",
    .view = &lvc_view,
    .begin = lvnl_begin,
    .act = lvnl_act,
    .work = lvnl_work,
    .front = lvnl_front,
    .end = lvnl_end,
    .dark = lvnl_dark,
    .suspend = lvnl_suspend,
    .wake = lvnl_wake,
    .player = 1,
};

int lvnelogin_open(int import) {
    lvnl_want_import = import;
    int r = lvh_open(&lvnl_page);
    if (r != 0) {
        lvnl_want_import = 0;
        return r;
    }
    if (lvnl_want_import) {
        lvnl_want_import = 0;
        nelogin_ui_import();
        if (nelogin_ui_take_close())
            lvh_back();
        else
            lvnl_refresh();
    }
    return 0;
}
