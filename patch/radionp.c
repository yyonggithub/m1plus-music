/* M1+ Music Radio & Now Playing stock entry hook (docs/modules/radio.md).
 *
 * Routes stock Now Playing buttons (on_backtoplayer_onclick, hook 17) and radio Now Playing requests
 * to standalone LVGL Now Playing; AirPlay, DLNA, kill-switch and fallback open pure stock.
 */
#include "offsets.inc"
#include "stock.h"
#include "home.h"
#include "covercache.h"
#include "radio.h"
#include "lvhost.h"

int rn_open(void) { return home_ready() && !home_off() ? lvplay_open_radio() : -1; }

int rn_open_if_active(void) { return rd_running() && rn_open() == 0; }

/* Active local, Subsonic or NetEase playback opens standalone LVGL Now Playing. A stock playing_page round trip would create
 * and close one window while an LVGL Now Playing window is already underneath the calling page (Now Playing lookup). */
int rn_open_track(void) {
    int pt;
    if (!home_ready() || home_off() || !cc_playing()) return 0;
    pt = mclGetPlayType();
    if (pt != QP_STREAM_A && pt != QP_STREAM_B && pt != QP_STREAM_C && pt != QP_STREAM_D && lvplay_open_page(0) == 0)
        return 1;
    return 0;
}

/* Hook 17: stock's on_backtoplayer_onclick, every stock page's Now Playing button. Radio opens LVGL Radio Now Playing;
 * active local/Subsonic playback opens standalone LVGL Now Playing; AirPlay, DLNA, HiFi, Tidal and fallback run stock. */
int rn_backtoplayer(void *ctx, void *e) {
    if (rn_open_if_active() || rn_open_track()) return RET_OK;
    return stock_backtoplayer_trampoline(ctx, e);
}
