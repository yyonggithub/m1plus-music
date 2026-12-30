/* The track rows' "..." menu: Play Next, Play After, Add to Playlist, Favorite, Get Info (patch/nerowmenu.c, docs/modules/nerowmenu.md).
 *
 * Copyright (c) 2026 Xin. MIT licence (see LICENSE).
 * Shared by the album page (patch/albumpage.c) and the Songs page (patch/songs.c). A page paints the "..." in its own row painter (nerowmenu_paint), hit-tests the zone itself
 * with its own press and drag rules (nerowmenu_zone_x) and calls nerowmenu_open_src for the row; the scrim, the bottom sheet and its five rows are widgets of the page's asset
 * (tools/pod_ui.py row_menu, last in z-order); nothing here adds a widget per row.
 */
#pragma once
#include "offsets.inc"
#include "libsrc.h"
#include "common.h"

typedef struct nerowmenu nerowmenu_t;

/* A page's "Add to Playlist" for the row `row` (its own one-row selection and the picker, patch/songops.c so_add). Called after the menu has closed. */
typedef void (*nerowmenu_add_fn)(int row);

/* A stock playlist's "Remove from Playlist" (nerowmenu_set_remove): called after the menu has closed with the menu's own copy of the row's record (its REC_ID is the playlist row's id; freed after the call). */
typedef void (*nerowmenu_remove_fn)(void *rec);

/* The Queue page's sheet (nerowmenu_open_queue): called once the sheet has closed with the row it opened for and the row of the sheet that was tapped (RMQ_*). */
typedef void (*nerowmenu_queue_fn)(int row, int act);
#define RMQ_NEXT 0 /* Play Next */
#define RMQ_AFTER 1 /* Play After */
#define RMQ_REMOVE 2 /* Remove from Queue */
/* The Home pins' sheet (patch/pins.c, tools/pod_ui.py row_menu(pins=True)) is the same three-row sheet with other words and glyphs; its rows call back with these. */
#define RMP_PLAY RMQ_NEXT /* Play */
#define RMP_SHUFFLE RMQ_AFTER /* Shuffle */
#define RMP_UNPIN RMQ_REMOVE /* Unpin Playlist / Unpin Artist / Pin Artist (three-row sheet) */
/* The acts of a sheet opened with nerowmenu_open_rows (the album sheet: Albums page, Home pins, Recently Played, the album page's "..."): what its rows call back with. */
#define RMA_PLAY 0
#define RMA_SHUFFLE 1
#define RMA_PIN 2 /* Pin / Unpin Album (Unpin Playlist / Artist / Song on Home) */
#define RMA_ADD 3 /* Add to Playlist */
#define RMA_NEXT 4
#define RMA_AFTER 5
#define RMA_SELECT 6 /* the album page's Select */
/* A row of a sheet opened with nerowmenu_open_rows: its words, its glyph and the act it calls back with; text NULL (RM_GROUP) is a group break: a hairline between two groups, none inside one. */
typedef struct {
    const char *text, *glyph;
    int act;
} nerowmenu_row_t;
#define RM_GROUP {(const char *)0, (const char *)0, -1}

struct nerowmenu_slot {
    nerowmenu_t *rm;
    int k; /* 0 Play Next, 1 Play After, 2 Add to Playlist, 3 Favorite, 4 Get Info, 5 Pin Song, 6 Remove from Playlist */
};

struct nerowmenu {
    void *win, *scrim, *card;
    void *item[RM_MAX_ROWS];
    void *hair
        [RM_MAX_HAIRS]; /* the hairlines between groups (rm_hair0..3), placed at every open; NULL: an asset without them (no lines) */
    void *label[RM_MAX_ROWS]; /* the rows' labels (the popup measures them) */
    int nitems; /* the rows the asset has (RM_ROWS, RM_QUEUE_ROWS, RM_ALBUM_ROWS, RM_NEMUSIC_ROWS or RM_POPUP_ROWS) */
    int popup; /* bound by nerowmenu_bind_popup: the rp_* widgets, a floating card under the navbar instead of the sheet */
    signed char
        act[RM_MAX_ROWS]; /* what row i calls back with (nerowmenu_open_rows; i itself for the Queue / pins sheets) */
    void *fav_label,
        *fav_icon; /* the Favorite row's label and glyph: "Favorite" / "Undo Favorite" and the outline / filled star, set at every open */
    void *
        dots; /* the "..." as a RGBA bitmap (RM_DOTS_PX square, RM_DOTS_RGB with the image's coverage as alpha); NULL: the page has no "..." */
    void *
        rows; /* a deque of one stSongInfo, the row the open menu is for (a copy: the page's list may be replaced under the menu) */
    int fav; /* the open menu's row is a favourite (stock myfav) */
    int on; /* the "..." is shown: the assets are there */
    int open;
    int row; /* the page's index of the row */
    nerowmenu_add_fn add;
    nerowmenu_queue_fn queue; /* the Queue page's sheet is open (three rows: RMQ_*), this is what its rows call */
    int alt; /* the sheet shows rows of nerowmenu_open_rows (their acts in act[]); on the track sheet its words are put back at the next nerowmenu_open_src */
    int queued; /* bound by nerowmenu_bind_queue (three rows, the Queue page's) or nerowmenu_bind_album (six rows) */
    struct nerowmenu_slot slot[RM_MAX_ROWS];
    /* A source's row (nerowmenu_open_src): the third row is Download / Cancel Download / Remove Download in place of Add to Playlist, Favorite and its toast go through the source. */
    const lib_src_t *src; /* NULL: the stock library */
    void *dl_label, *dl_icon; /* the third row's label and glyph, set at every open */
    void *pin_label,
        *pin_icon; /* the sixth row's label and glyph (Pin Song / Unpin Song, rm_ic_pin / rm_ic_unpin), set at every open; NULL: the page's asset has no such row */
    int pin; /* the open menu has the Pin Song row: a song of the card (no source), the asset has the row */
    nerowmenu_remove_fn
        remove; /* the page's Remove from Playlist (nerowmenu_set_remove), NULL: the page has no such row */
    int rm_row; /* the open menu has the Remove from Playlist row */
    int no_next; /* set by the page before each nerowmenu_open_src: the track sheet leaves out Play Next and Play After and the break before them (the Folders page when upnext_add would refuse) */
    int dl; /* the third row's action for a source: LS_ACT_DOWNLOAD / LS_ACT_CANCEL_DL / LS_ACT_DELETE_DL */
};

/* Looks up and binds the widgets of the page's window and makes the "..." bitmap. 1 when the "..." can be shown (assets found, M1+ Music not switched off), else 0
 * (the page then paints no "..." and takes no tap for it; it works as before). Call once, after the window opened. */
int nerowmenu_bind(nerowmenu_t *rm, void *win);

/* The Queue page's menu: the same widgets and the same sheet with three rows only (Play Next, Play After, Remove from Queue; the page's asset, tools/pod_ui.py row_menu(queue=True)). */
int nerowmenu_bind_queue(nerowmenu_t *rm, void *win);

/* The album long-press sheet's widgets: RM_ALBUM_ROWS (6) rows (tools/pod_ui.py row_menu(album=True)), opened with nerowmenu_open_album or nerowmenu_open_rows. */
int nerowmenu_bind_album(nerowmenu_t *rm, void *win);

/* A sheet's widgets with `rows` rows (1..RM_MAX_ROWS; the NetEase main window binds RM_NEMUSIC_ROWS, tools/pod_ui.py row_menu(net=True)), opened with nerowmenu_open_rows. */
int nerowmenu_bind_rows(nerowmenu_t *rm, void *win, int rows);

/* The popup form (rp_scrim, rp_card, rp_item0..4, rp_hair0..1; tools/pod_ui.py popup_menu): an item's actions under a navbar "..." in the view-sort card's look, opened with nerowmenu_open_rows
 * (the same groups and hairlines; the card fitted to the language at PL_CARD_RIGHT / PL_CARD_Y). 1 when its widgets are there. */
int nerowmenu_bind_popup(nerowmenu_t *rm, void *win);

/* Opens the three-row Queue or pins sheet (rows 0 and 1, a hairline, row 2) for its row `row`; `fn(row, act)` with act the row's index (RMQ_* / RMP_*) runs after the sheet has closed, when a
 * row of it is tapped. 1 when open. */
int nerowmenu_open_queue(nerowmenu_t *rm, int row, nerowmenu_queue_fn fn);

/* Opens the sheet with the n entries of `rows` (rows and RM_GROUP breaks, top to bottom) on any bound menu with enough rows: the asset's rows are worded in order, the glass is as high as the
 * rows, a hairline marks each group break. `fn(row, act)` with the tapped row's act runs after the sheet has closed. 1 when open. */
int nerowmenu_open_rows(nerowmenu_t *rm, int row, const nerowmenu_row_t *rows, int n, nerowmenu_queue_fn fn);

/* The toast of upnext_add's return status (`r`, with `after` 0 Play Next / 1 Play After): UPNEXT_ADDED -> "Playing Next" / "Added to Queue", refusal -> translated reason, UPNEXT_STARTED -> none. */
void nerowmenu_upnext_toast(int r, int after);

/* The album sheet (Play, Shuffle | Pin Album / Unpin Album by `pinned`, Add to Playlist | Play Next, Play After) through nerowmenu_open_rows, on the album asset or the track sheet's (nerowmenu_open_src
 * puts the track words back). `fn(row, act)` with act RMA_* runs after the sheet has closed. 1 when open. */
int nerowmenu_open_album(nerowmenu_t *rm, int row, int pinned, nerowmenu_queue_fn fn);

/* The playlist sheet: the album sheet's six rows with Pin Playlist / Unpin Playlist (by `pinned`), on the album asset. `fn(row, act)` with act RMA_* runs after the sheet has closed. 1 when open. */
int nerowmenu_open_playlist(nerowmenu_t *rm, int row, int pinned, nerowmenu_queue_fn fn);

/* Frees the bitmap and the row copy (the window's destroy). */
void nerowmenu_free(nerowmenu_t *rm);

/* The "..." is shown (the page's text end and hit test follow this). */
static inline int nerowmenu_on(const nerowmenu_t *rm) { return rm->on; }

/* The left edge of the "..." zone whose right edge is `right` (RM_MORE_RIGHT, or RM_MORE_RIGHT_RAIL beside the Songs page's rail). */
int nerowmenu_zone_x(int right);

/* Where the text of a row ends: RM_INK_GAP before the glyph's ink, for the zone whose right edge is `right` and `flush` as nerowmenu_paint takes them. */
int nerowmenu_text_end(int right, int flush);

/* The long press (RM_LONG_MS): a page calls nerowmenu_hold_start from its press on a row; when the time is up `fn(row)` runs (the page clears its press and calls its open). The page stops it on a
 * release, an abort and a move of SC_DRAG_PX or more (nerowmenu_hold_move with the press point); nerowmenu_close and nerowmenu_free stop it too. */
typedef void (*nerowmenu_hold_fn)(int row);
void nerowmenu_hold_start(int row, nerowmenu_hold_fn fn);
void nerowmenu_hold_stop(void);
void nerowmenu_hold_move(const m1_tap_t *t, void *e);

/* The "..." of a row whose top is at y (the page's paint coordinates) in the zone whose right edge is `right`, cut to [0, view_h) like the chevrons. `flush` 0: centred in the
 * zone; `flush` 1: its bitmap's right edge on `right` (the Songs page beside the A-Z rail). */
void nerowmenu_paint(void *canvas, const nerowmenu_t *rm, int right, int flush, int y, int row_h, int view_h);
/* The same for a bitmap of the "..."'s size (RM_DOTS_PX square) in its place (the Add Songs page's marks, patch/songs.c). */
void nerowmenu_paint_bmp(void *canvas, void *bmp, int right, int flush, int y, int row_h, int view_h);
/* Such a bitmap from a white-on-transparent image of that size (the "...": rm_dots; the picker's tick: sg_pdone), its colour rgb (A<<24 | B<<16 | G<<8 | R, the alpha the
 * image's coverage). NULL where it cannot be made. The caller destroys it. */
void *nerowmenu_make_glyph(void *win, const char *image, unsigned rgb);
/* The same from an image `size` px square (an Edit mode's reorder handle, sg_handle: SG_HANDLE_PX). */
void *nerowmenu_make_bmp(void *win, const char *image, unsigned size, unsigned rgb);

/* Opens the sheet for the row `row` whose record is `rec`; `add` is the page's Add to Playlist; src is the row's library source (NULL or &lib_stock: the card's library).
 * 1 when the menu is open, 0 when it cannot be (no "...", no memory). The five rows: Play Next, Play After (the source's queue record through upnext_add; an undownloaded DSD row asks
 * "Download to Play?" first), Download / Cancel Download / Remove Download by the row's state, Favorite / Undo Favorite (the source's star), Get Info (the page for the source's data). */
int nerowmenu_open_src(nerowmenu_t *rm, int row, void *rec, nerowmenu_add_fn add, const lib_src_t *src);

/* Closes the menu and drops the row copy. */
void nerowmenu_close(nerowmenu_t *rm);

/* The page's Remove from Playlist (a stock playlist's songs page, patch/songs.c): the sheet then has the row last (after Pin Song when that shows) for a playlist song record (REC_ID over PL_MAX). Call after nerowmenu_bind; NULL takes it away. */
void nerowmenu_set_remove(nerowmenu_t *rm, nerowmenu_remove_fn fn);
