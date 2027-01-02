/* NetEase Cloud Music browsing pages, whose view is LVGL (patch/lvne.c, patch/lvgl/lvlist.c, docs/modules/netease.md). */
#pragma once
int nemusic_open(void);
int nemusic_active(void);
int pod_open_nemusic(void); /* patch/lvne.c: nemusic_open, the NetEase Cloud Music page */
int nemusic_visible(void); /* the NetEase page is open and in front */
/* Open or bring up the NetEase page and push the album (artist=0) or artist page of song_id after resolving it
 * through song detail; 1 once accepted or toasted, 0 for an empty id or open failure. */
int nemusic_open_lookup(const char *song_id, int artist, const char *fallback_title);
/* Called on the UI thread by patch/neexport.c when export progress or completion changes. */
void nemusic_export_changed(void);
