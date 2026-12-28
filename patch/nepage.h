/* NetEase Cloud Music browse pages (patch/nepage.c, docs/modules/netease.md): the m1plus_nemusic window. */
#pragma once
int nemusic_open(void);
int nemusic_active(void);
/* Called on the UI thread by patch/neexport.c when export progress or completion changes. */
void nemusic_export_changed(void);
/* The View & Sort group of a list level (NP_LIST_*), or -1 for an excluded level. */
int np_list_group(int kind);
