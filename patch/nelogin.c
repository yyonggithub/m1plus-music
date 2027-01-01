/* NetEase Cloud Music sign-in / account engine (docs/modules/netease.md "Sign-in and account"):
 * the QR key/poll/verify/import/logout worker state machine and the closed-page logout bridge. Only
 * the LVGL page (patch/lvnelogin.c) draws it; every request is made by patch/neapi.c. */
#include "offsets.inc"
#include "stock.h"
#include "common.h"
#include "neapi.h"
#include "necode.h"
#include "nelogin.h"
#include "nedl.h"
#include "neexport.h"
#include "neplay.h"
#include "lvnelogin.h"

#define NL_POLL_MS 2000
#define NL_POLL_RETRY_MS 4000
#define NL_POLL_RETRY_MAX_MS 30000
#define NL_WAIT_MS 30000
#define NL_QR_TIMEOUT_MS 180000

static struct {
    int open;
    unsigned rev;
    unsigned gen;
    int state;
    int waiting_kind;
    const char *status_key;
    unsigned qr_start, next_poll, wait_start;
    int qr_ok, logout_pending, logout_failed, status_import, poll_fails, close;
    unsigned char qr_bits[NEQR_BYTES];
    char unikey[64], nick[96], uid[NE_ID];
    int vip;
} nl __attribute__((section(".scratch")));
/* Confirmed logout state that persists while the sign-in page is closed (waiting for an export or a worker result). */
static struct {
    int pending, inflight, failed;
    unsigned gen, inflight_gen;
} nllog __attribute__((section(".scratch")));

static void nl_logout_step(void);
static void nl_logout_go(void);
static void nl_start_import(void);
static void nl_fetch_account(void);

int nelogin_state(void) { return nl.state; }

static void nl_update(void) { ++nl.rev; }

static int nl_busy(void) {
    return nl.state == NL_KEY_LOADING || nl.state == NL_VERIFYING || nl.logout_pending || nllog.pending;
}

static void nl_close(void) {
    nl.close = 1;
    nl_update();
}

static const char *nl_guard_key(int code) {
    if (code == NE_NOWIFI) return "No Wi-Fi";
    if (code == NE_NOCLOCK) return "Set the date first";
    if (code == NE_NOCERT) return "Certificates missing";
    if (code == NE_CERT) return "Certificate problem";
    if (code == NE_BLOCKED) return "NetEase requested verification. Import a cookie file.";
    if (code == NE_AUTH) return "Could not sign in";
    return "Could not sign in";
}

static int nl_fail(int code) {
    nl.waiting_kind = 0;
    nl.wait_start = 0;
    nl.poll_fails = 0;
    nl.logout_failed = 0;
    nl.state = (code == NE_BLOCKED) ? NL_BLOCKED : NL_ERROR;
    nl.status_key = nl_guard_key(code);
    nl.status_import = (code == NE_BLOCKED);
    nl_update();
    return RET_OK;
}

static void nl_verify(void) {
    int r = ne_api_verify(nl.gen);
    if (r == NE_OK) {
        nl.waiting_kind = NE_KIND_VERIFY;
        nl.wait_start = time_now_ms();
        nl.state = NL_VERIFYING;
        nl.status_key = 0;
        nl.status_import = 0;
        nl.logout_failed = 0;
        nl_update();
    } else {
        nl_fail(r);
    }
}

static void nl_drop_wait(void) {
    if (nl.waiting_kind == NE_KIND_LOGOUT) return;
    if (nl.waiting_kind && nl.gen) ne_api_drop(nl.waiting_kind, nl.gen);
    nl.waiting_kind = 0;
    nl.wait_start = 0;
}

static unsigned nl_poll_wait_ms(void) {
    unsigned ms = NL_POLL_RETRY_MS;
    for (int i = 1; i < nl.poll_fails && ms < NL_POLL_RETRY_MAX_MS; ++i) ms *= 2;
    return ms > NL_POLL_RETRY_MAX_MS ? NL_POLL_RETRY_MAX_MS : ms;
}

static void nl_poll_defer(void) {
    nl.poll_fails++;
    nl.next_poll = time_now_ms() + nl_poll_wait_ms();
    nl.waiting_kind = 0;
    nl.wait_start = 0;
    if (nl.state == NL_SHOW_QR || nl.state == NL_SCANNED) nl.status_key = 0;
    nl_update();
}

static void nl_start_key(void) {
    if (nl.logout_pending) return;
    nl_drop_wait();
    nl.gen++;
    nl.status_key = 0;
    nl.status_import = 0;
    nl.logout_failed = 0;
    nl.poll_fails = 0;
    nl.qr_ok = 0;
    nl.qr_start = nl.next_poll = 0;
    nl.unikey[0] = 0;
    nl.state = NL_KEY_LOADING;
    nl_update();
    int g = ne_api_guard();
    if (g != NE_OK) {
        nl_fail(g);
        return;
    }
    int r = ne_api_key(nl.gen);
    if (r != NE_OK) {
        nl_fail(r);
        return;
    }
    nl.waiting_kind = NE_KIND_KEY;
    nl.wait_start = time_now_ms();
    nl_update();
}

static void nl_start_import(void) {
    if (!nl.open || nl.logout_pending) return;
    nl_drop_wait();
    nl.gen++;
    nl.status_key = 0;
    nl.status_import = 0;
    nl.logout_failed = 0;
    nl.state = NL_VERIFYING;
    nl_update();
    int r = ne_api_import(nl.gen);
    if (r != NE_OK) {
        nl.state = ne_api_logged_in() ? NL_LOGGED_IN_VIEW : NL_ERROR;
        nl.status_key = r == NE_ERR ? "Import failed" : nl_guard_key(r);
        nl.status_import = (r == NE_ERR || r == NE_BLOCKED);
        nl_update();
        return;
    }
    nl.waiting_kind = NE_KIND_IMPORT;
    nl.wait_start = time_now_ms();
}

static void nl_start_logout(void) {
    if (!nl.open || nl.logout_pending) return;
    nl_drop_wait();
    nl.gen++;
    nl.status_key = 0;
    nl.status_import = 0;
    int r = ne_api_logout(nl.gen);
    if (r != NE_OK) {
        nl.logout_pending = 0;
        nl.logout_failed = 1;
        nllog.failed = 1;
        nl.state = NL_LOGGED_IN_VIEW;
        nl.status_key = "Failed";
        nl.status_import = 0;
        nl_update();
        return;
    }
    nl.waiting_kind = NE_KIND_LOGOUT;
    nl.wait_start = time_now_ms();
    nl.logout_pending = 1;
    nl.logout_failed = 0;
    nllog.failed = 0;
    nl.status_key = "Loading…";
    nl_update();
}

static void nl_logout_go(void) {
    if (ne_playing_ours()) stop_player();
    ne_play_stop();
    /* Drop a pending account refresh first: a late result must not overwrite the clear failure state. */
    nl_drop_wait();
    if (ne_dl_clear() != 0) {
        nllog.failed = 1;
        if (nl.open) {
            nl.logout_pending = 0;
            nl.logout_failed = 1;
            nl.state = NL_LOGGED_IN_VIEW;
            nl.status_key = "Failed";
            nl.status_import = 0;
            nl_update();
        }
        return;
    }
    if (nl.open) {
        nl_start_logout();
    } else {
        ++nllog.gen;
        nllog.inflight = 0;
        int r = ne_api_logout(nllog.gen);
        if (r != NE_OK) {
            nllog.failed = 1;
        } else {
            nllog.failed = 0;
            nllog.inflight = 1;
            nllog.inflight_gen = nllog.gen;
        }
    }
}

static void nl_logout_step(void) {
    if (!nllog.pending || ne_export_active()) return;
    nllog.pending = 0;
    nl_logout_go();
}

void nelogin_export_changed(void) { nl_logout_step(); }

void nelogin_ui_retry(void) {
    if (!nl.open || nl_busy()) return;
    if (nl.state == NL_LOGGED_IN_VIEW && !nl.logout_pending) {
        if (nl.logout_failed) {
            nl.logout_failed = 0;
            nl_logout_go();
            return;
        }
        if (nl.status_key) {
            nl_fetch_account();
            return;
        }
    }
    nl_start_key();
}

void nelogin_ui_import(void) {
    if (!nl.open || nl_busy()) return;
    nl_start_import();
}

int nelogin_ui_can_logout(void) {
    return nl.open && !nl_busy() && nl.state == NL_LOGGED_IN_VIEW && !nl.logout_pending && !nllog.pending;
}

void nelogin_ui_logout(void) {
    if (!nelogin_ui_can_logout()) return;
    ne_export_cancel();
    if (ne_export_active()) {
        nllog.pending = 1;
        nl.status_key = "Loading…";
        nl_update();
        return;
    }
    nl_logout_go();
}

int nelogin_ui_take_close(void) {
    int v = nl.close;
    nl.close = 0;
    return v;
}

static void nl_handle(ne_result_t *r) {
    if (!nl.open || r->gen != nl.gen || r->kind != nl.waiting_kind) return;
    nl.waiting_kind = 0;
    nl.wait_start = 0;
    if (r->kind == NE_KIND_KEY) {
        if (r->code != NE_OK) {
            nl_fail(r->code);
            return;
        }
        char text[160];
        snprintf(text, sizeof text, "https://music.163.com/login?codekey=%s", r->unikey);
        if (neqr_make(text, nl.qr_bits) != NEQR_SIDE) {
            nl_fail(NE_ERR);
            return;
        }
        nl.qr_ok = 1;
        nl.poll_fails = 0;
        unsigned i = 0;
        while (r->unikey[i] && i + 1 < sizeof nl.unikey) nl.unikey[i] = r->unikey[i], ++i;
        nl.unikey[i] = 0;
        unsigned now = time_now_ms();
        nl.qr_start = now;
        nl.next_poll = now + NL_POLL_MS;
        nl.state = NL_SHOW_QR;
        nl.status_key = 0;
        nl_update();
        return;
    }
    if (r->kind == NE_KIND_POLL) {
        if (r->code == NE_BLOCKED) {
            nl_fail(NE_BLOCKED);
            return;
        }
        if (r->code != NE_OK) {
            if (r->code == NE_AUTH || r->login_code == 803) {
                nl_fail(r->code == NE_AUTH ? NE_AUTH : NE_ERR);
                return;
            }
            nl_poll_defer();
            return;
        }
        if (r->login_code == 803) {
            nl.poll_fails = 0;
            nl.state = NL_VERIFYING;
            nl.status_key = 0;
            nl.status_import = 0;
            nl_update();
            nl_verify();
        } else if (r->login_code == 801) {
            nl.poll_fails = 0;
            nl.state = NL_SHOW_QR;
            nl.status_key = 0;
            nl.next_poll = time_now_ms() + NL_POLL_MS;
            nl_update();
        } else if (r->login_code == 802) {
            nl.poll_fails = 0;
            nl.state = NL_SCANNED;
            nl.status_key = 0;
            nl.next_poll = time_now_ms() + NL_POLL_MS;
            nl_update();
        } else if (r->login_code == 800) {
            nl.poll_fails = 0;
            nl.state = NL_EXPIRED;
            nl.status_key = 0;
            nl.qr_ok = 0;
            nl_update();
        } else {
            nl_fail(r->login_code == -462 || r->login_code == 8821 || r->login_code == 8810 ? NE_BLOCKED : NE_ERR);
        }
        return;
    }
    if (r->kind == NE_KIND_VERIFY) {
        if (r->code == NE_OK) {
            nl_close();
        } else if (ne_api_logged_in()) {
            nl.state = NL_LOGGED_IN_VIEW;
            nl.status_key = nl_guard_key(r->code);
            nl.status_import = (r->code == NE_BLOCKED);
            nl.logout_failed = 0;
            nl_update();
        } else {
            nl_fail(r->code);
        }
        return;
    }
    if (r->kind == NE_KIND_IMPORT) {
        if (r->code == NE_OK) {
            nl_close();
        } else {
            int logged = ne_api_logged_in();
            nl.state = logged ? NL_LOGGED_IN_VIEW : (r->code == NE_BLOCKED ? NL_BLOCKED : NL_ERROR);
            nl.status_key = r->code == NE_BLOCKED ? nl_guard_key(r->code) : "Import failed";
            nl.status_import = 1;
            nl.logout_failed = 0;
            nl_update();
        }
        return;
    }
    if (r->kind == NE_KIND_ACCOUNT || r->kind == NE_KIND_ACCOUNT_LOGIN) {
        if (r->code == NE_OK) {
            unsigned i = 0;
            while (r->nick[i] && i + 1 < sizeof nl.nick) nl.nick[i] = r->nick[i], ++i;
            nl.nick[i] = 0;
            for (i = 0; r->uid[i] && i + 1 < sizeof nl.uid; ++i) nl.uid[i] = r->uid[i];
            nl.uid[i] = 0;
            nl.vip = r->vip;
            nl.status_key = 0;
            nl.status_import = 0;
            nl.logout_failed = 0;
            nl_update();
        } else if (nl.state == NL_LOGGED_IN_VIEW) {
            nl.status_key = nl_guard_key(r->code);
            nl.status_import = (r->code == NE_BLOCKED);
            nl_update();
        }
        return;
    }
    if (r->kind == NE_KIND_LOGOUT) {
        nl.logout_pending = 0;
        nllog.inflight = 0;
        nllog.inflight_gen = 0;
        if (r->code != NE_OK) {
            nl.logout_failed = 1;
            nllog.failed = 1;
            nl.state = NL_LOGGED_IN_VIEW;
            nl.status_key = "Failed";
            nl.status_import = 0;
            nl_update();
            return;
        }
        nl.logout_failed = 0;
        nllog.failed = 0;
        nl.nick[0] = 0;
        nl.vip = 0;
        nl_close();
        return;
    }
}

static void nl_wait_timeout(unsigned now) {
    int kind = nl.waiting_kind;
    if (!kind || !nl.wait_start || now - nl.wait_start < NL_WAIT_MS) return;
    if (kind == NE_KIND_POLL) {
        nl_drop_wait();
        nl_poll_defer();
        return;
    }
    if (kind == NE_KIND_LOGOUT) {
        ne_api_drop(NE_KIND_LOGOUT, nl.gen);
        nl.waiting_kind = 0;
        nl.wait_start = 0;
        nl.logout_pending = 0;
        if (ne_api_logged_in()) {
            nl.state = NL_LOGGED_IN_VIEW;
            nl.logout_failed = 1;
            nl.status_key = "Failed";
            nl.status_import = 0;
            nl_update();
        } else {
            nl.logout_failed = 0;
            nl.nick[0] = 0;
            nl.vip = 0;
            nl_close();
        }
        return;
    }
    nl_drop_wait();
    if (kind == NE_KIND_KEY) {
        nl.gen++;
        nl_fail(NE_ERR);
    } else if (kind == NE_KIND_IMPORT) {
        nl.gen++;
        nl.state = ne_api_logged_in() ? NL_LOGGED_IN_VIEW : NL_ERROR;
        nl.status_key = "Import failed";
        nl.status_import = 1;
        nl.logout_failed = 0;
        nl_update();
    } else if (kind == NE_KIND_VERIFY) {
        nl.gen++;
        if (ne_api_logged_in()) {
            nl.state = NL_LOGGED_IN_VIEW;
            nl.status_key = "Could not sign in";
            nl.status_import = 0;
            nl.logout_failed = 0;
            nl_update();
        } else {
            nl_fail(NE_ERR);
        }
    } else if (kind == NE_KIND_ACCOUNT || kind == NE_KIND_ACCOUNT_LOGIN) {
        if (nl.state == NL_LOGGED_IN_VIEW) {
            nl.status_key = "Could not sign in";
            nl.status_import = 0;
            nl_update();
        } else {
            nl_fail(NE_ERR);
        }
    } else {
        nl_fail(NE_ERR);
    }
}

int nelogin_ui_tick(void) {
    if (!nl.open) return 0;
    unsigned before = nl.rev;
    nl_logout_step();
    if (nl.waiting_kind) {
        ne_result_t r;
        while (nl.waiting_kind && ne_api_take_match(nl.waiting_kind, nl.gen, &r)) {
            nl_handle(&r);
            ne_result_free(&r);
            if (!nl.open) return nl.rev != before;
        }
    }
    if (!nl.open) return nl.rev != before;
    unsigned now = time_now_ms();
    if (nl.waiting_kind) nl_wait_timeout(now);
    if (!nl.open) return nl.rev != before;
    if ((nl.state == NL_SHOW_QR || nl.state == NL_SCANNED) && nl.qr_start &&
        (unsigned)(now - nl.qr_start) >= NL_QR_TIMEOUT_MS) {
        nl_drop_wait();
        ne_api_login_invalidate();
        nl.gen++;
        nl.state = NL_EXPIRED;
        nl.qr_ok = 0;
        nl.status_key = 0;
        nl_update();
        return nl.rev != before;
    }
    if ((nl.state == NL_SHOW_QR || nl.state == NL_SCANNED) && !nl.waiting_kind && nl.qr_ok && now >= nl.next_poll) {
        int r = ne_api_poll_qr(nl.unikey, nl.gen);
        if (r == NE_OK) {
            nl.waiting_kind = NE_KIND_POLL;
            nl.wait_start = now;
            nl.next_poll = now + NL_POLL_MS;
        } else if (r == NE_AUTH || r == NE_BLOCKED) {
            nl_fail(r);
        } else {
            nl.poll_fails++;
            nl.next_poll = now + nl_poll_wait_ms();
            nl_update();
        }
    }
    return nl.rev != before;
}

static void nl_fetch_account(void) {
    int g = ne_api_guard();
    if (g != NE_OK) {
        nl.waiting_kind = 0;
        nl.wait_start = 0;
        if (nl.state == NL_LOGGED_IN_VIEW) {
            nl.status_key = nl_guard_key(g);
            nl.status_import = (g == NE_BLOCKED);
        } else {
            nl.state = NL_ERROR;
            nl.status_key = nl_guard_key(g);
            nl.status_import = (g == NE_BLOCKED);
        }
        nl_update();
        return;
    }
    nl.gen++;
    int r = ne_api_account_login(nl.gen);
    if (r == NE_OK) {
        nl.waiting_kind = NE_KIND_ACCOUNT_LOGIN;
        nl.wait_start = time_now_ms();
    } else {
        nl.waiting_kind = 0;
        nl.wait_start = 0;
        if (nl.state == NL_LOGGED_IN_VIEW) {
            nl.status_key = nl_guard_key(r);
            nl.status_import = (r == NE_BLOCKED);
        } else {
            nl.state = NL_ERROR;
            nl.status_key = nl_guard_key(r);
            nl.status_import = (r == NE_BLOCKED);
        }
        nl_update();
    }
}

void nelogin_ui_attach(int import) {
    memset(&nl, 0, sizeof nl);
    nl.open = 1;
    nl.state = NL_IDLE;
    if (nllog.inflight) {
        ne_result_t r;
        if (ne_api_take_match(NE_KIND_LOGOUT, nllog.inflight_gen, &r)) {
            int code = r.code;
            ne_result_free(&r);
            nllog.inflight = 0;
            nllog.inflight_gen = 0;
            nllog.failed = code != NE_OK;
        } else {
            nl.waiting_kind = NE_KIND_LOGOUT;
            nl.gen = nllog.inflight_gen;
            nl.logout_pending = 1;
            nl.state = NL_LOGGED_IN_VIEW;
            nl.status_key = "Loading…";
            nl.wait_start = time_now_ms();
            nl_update();
            nllog.inflight = 0;
            nllog.inflight_gen = 0;
            return;
        }
    }
    if (nllog.failed) {
        nllog.failed = 0;
        if (ne_api_logged_in()) {
            nl.state = NL_LOGGED_IN_VIEW;
            nl.logout_failed = 1;
            nl.status_key = "Failed";
            nl.status_import = 0;
            nl_update();
            return;
        }
    }
    nl_logout_step();
    if (nl.logout_pending) {
        nl_update();
        return;
    }
    if (nllog.pending) {
        nl_update();
        return;
    }
    if (import) {
        nl_start_import();
        return;
    }
    if (ne_api_logged_in()) {
        nl.state = NL_LOGGED_IN_VIEW;
        nl.status_key = 0;
        nl.status_import = 0;
        nl.logout_failed = 0;
        nl_update();
        nl_fetch_account();
    } else {
        nl_start_key();
    }
}

void nelogin_ui_detach(void) {
    /* A confirmed logout must still clear the session even if its page is closed while the request
     * runs; other pending requests are safe to cancel with the page. */
    if (nl.waiting_kind == NE_KIND_LOGOUT) {
        nllog.inflight = 1;
        nllog.inflight_gen = nl.gen;
    } else {
        nl_drop_wait();
    }
    memset(&nl, 0, sizeof nl);
}

unsigned nelogin_ui_rev(void) { return nl.rev; }

void nelogin_ui_view(nelogin_view_t *v) {
    if (!v) return;
    memset(v, 0, sizeof *v);
    int logged = nl.state == NL_LOGGED_IN_VIEW;
    int busy = nl_busy();
    v->state = nl.state;
    v->logged = logged;
    v->busy = busy;
    v->show_qr = nl.qr_ok && (nl.state == NL_SHOW_QR || nl.state == NL_SCANNED);
    v->show_retry = !busy;
    v->show_import = !busy;
    v->show_logout = logged && !busy;
    v->status_import = nl.status_import;
    v->vip = nl.vip;
    v->nick = nl.nick;
    v->qr_bits = nl.qr_bits;
    const char *key = nl.status_key;
    if (!logged && !key) {
        if (nl.state == NL_KEY_LOADING)
            key = "Loading…";
        else if (nl.state == NL_SHOW_QR || nl.state == NL_IDLE)
            key = "Scan with NetEase Cloud Music";
        else if (nl.state == NL_SCANNED)
            key = "Scanned, confirm on phone";
        else if (nl.state == NL_EXPIRED)
            key = "QR code expired";
        else if (nl.state == NL_VERIFYING)
            key = "Verifying…";
        else if (nl.state == NL_BLOCKED)
            key = "NetEase requested verification. Import a cookie file.";
        else
            key = "Could not sign in";
    }
    v->status_key = key;
    if (logged)
        v->retry_key = (nl.status_key && !nl.logout_pending) ? "Retry" : "Scan Again";
    else
        v->retry_key = "Refresh QR Code";
}

int nelogin_open(void) { return lvnelogin_open(0); }

int nelogin_open_import(void) { return lvnelogin_open(1); }
