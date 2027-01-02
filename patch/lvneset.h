/* LVGL NetEase Settings / Audio Quality / Cache stock side (patch/lvneset.c, docs/modules/netease.md). */
#pragma once
int lvneset_open(int page); /* 0 NetEase Settings, 1 Audio Quality, 2 Cache; -1 when LVGL cannot open */
int pod_open_neset(void); /* lvneset_open(0), the NetEase Settings LVGL cards page */
