/* NetEase Cloud Music sign-in / account engine (patch/nelogin.c; UI in patch/lvnelogin.c; docs/modules/netease.md). */
#pragma once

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

/* What the LVGL page draws from the engine. Strings are translation keys or UTF-8 buffers owned by the engine. */
typedef struct {
    int state;
    int logged;
    int busy;
    int show_qr;
    int show_retry;
    int show_import;
    int show_logout;
    int status_import;
    int vip;
    const char *status_key;
    const char *retry_key;
    const char *nick;
    const unsigned char *qr_bits;
} nelogin_view_t;

int nelogin_open(void);
/* Open the sign-in page directly in Cookie import mode (root's Import Cookie pill). */
int nelogin_open_import(void);
int nelogin_state(void);
/* Called by patch/lvne.c's export timer bridge when export state changes; finishes a logout waiting for cleanup. */
void nelogin_export_changed(void);

/* Page/UI engine, owned by patch/lvnelogin.c. All calls are on the UI thread. */
void nelogin_ui_attach(int import);
void nelogin_ui_detach(void);
int nelogin_ui_tick(void);
unsigned nelogin_ui_rev(void);
void nelogin_ui_view(nelogin_view_t *out);
void nelogin_ui_retry(void);
void nelogin_ui_import(void);
int nelogin_ui_can_logout(void);
void nelogin_ui_logout(void);
int nelogin_ui_take_close(void);
