/* NetEase Cloud Music browse pages (patch/nepage.c, docs/modules/netease.md): the m1plus_nemusic window. */
#pragma once
int nemusic_open(void);
int nemusic_active(void);
int nemusic_visible(void); /* the NetEase page window is open and not in the background */
/* Open or restack the NetEase browser and push the album (artist=0) or artist page of song_id after
 * resolving it through song detail; 1 once accepted or toasted, 0 for an empty id or open failure. */
int nemusic_open_lookup(const char *song_id, int artist, const char *fallback_title);
/* Called on the UI thread by patch/neexport.c when export progress or completion changes. */
void nemusic_export_changed(void);
/* The View & Sort group of a list level (NP_LIST_*), or -1 for an excluded level. */
int np_list_group(int kind);
