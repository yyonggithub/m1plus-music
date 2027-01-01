/* LVGL Edit / Reorder pages and Update Library Folder Picker (patch/lvedit.c):
 *   - lvedit_mainmenu_open: Settings > Home Screen > Main Menu
 *   - lvedit_extras_open:   Settings > Home Screen > Extras
 *   - lvedit_sections_open: Settings > Home Screen > Sections
 *   - lvedit_pulldown_open: Settings > Appearance > Control Center
 *   - lvlupick_open:        Update Library > Choose Folders
 *   - lvlupick_open_destination: shared destination picker (NetEase Move to Folder): Move Here hands the
 *                             current folder path (including empty/leaf folders) to chosen; nonzero accepts/close */
#pragma once

int lvedit_mainmenu_open(void);
int lvedit_extras_open(void);
int lvedit_sections_open(void);
int lvedit_pulldown_open(void);
int lvlupick_open(void);
/* Destination mode: starts at start (under /mnt/mmc, else /mnt/mmc), enters any folder; Move Here calls chosen
 * with the current full path and closes when it returns nonzero; closing without choosing disarms the export. */
int lvlupick_open_destination(int (*chosen)(const char *path), const char *start);
void lvlupick_scan_done(void); /* free scan deque once scanSpecFolder finishes (patch/libupdate.c lu_scan_finish) */
