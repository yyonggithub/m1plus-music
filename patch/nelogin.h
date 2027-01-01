/* NetEase Cloud Music sign-in / account page (patch/nelogin.c; docs/modules/netease.md). */
#pragma once

#define NEQR_CARD 288 /* white rounded QR card */
#define NEQR_VIEW 270 /* 37 modules * 6 + 4-module quiet zone each side (24 px) */
#define NEQR_PX 6
#define NEQR_QUIET 4

enum {
    NL_IDLE,
    NL_KEY_LOADING,
    NL_SHOW_QR,
    NL_SCANNED,
    NL_EXPIRED,
    NL_VERIFYING,
    NL_BLOCKED,
    NL_ERROR,
    NL_LOGGED_IN_VIEW
};

int nelogin_open(void);
/* Open the sign-in page directly in Cookie import mode (root's Import Cookie pill). */
int nelogin_open_import(void);
int nelogin_state(void);
/* Called by patch/nepage.c's export timer bridge when export state changes; finishes a logout waiting for cleanup. */
void nelogin_export_changed(void);
