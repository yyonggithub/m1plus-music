/* The sections of the A-Z and year lists (Songs, Albums, Artists, Genres, Composers, a server's lists, Radio's countries).
 *
 *   sections  az_sections: the non-decreasing labelling of the rows' ranks ("#" 0, A..Z 1..26) that puts the most rows under their own letter; the
 *             list keeps its order, a stray stays in the section around it. sec_start / sec_letter, at most SG_MAX_SEC (128) sections.
 *   switches  az_prefs: Index Rail (on by default; off: norail) and Section Headers (on by default: hdr_h), read when a page opens (docs/modules/artists.md).
 * The headers and the rail are drawn by LVGL (patch/lvgl/lvlist.c).
 */
#pragma once

typedef struct {
    void *win, *sv; /* (page) the window and the scroll_view the rail scrolls */
    void *rail, *bubble, *bubble_letter; /* (page) the rail widget, the bubble and its letter label */
    void *st_hdr, *st_rail, *st_rail_on; /* (page) hidden labels */
    void *disc; /* the touched letter's disc */
    int top; /* (page) content y of the first header */
    int row; /* (page) the rows' height */
    int count; /* (page) rows */
    int content; /* (page) the content's height */

    int nsec; /* 0: a plain list; else the sections */
    unsigned sec_start[SG_MAX_SEC]; /* the first row of each section */
    unsigned char sec_letter[SG_MAX_SEC];
    /* Sections that are years (az_year_sections: the Albums page's Year order): sec_year[s] is section s's year (0: the last section, "Unknown"; years 2: its decade or century key); the rail has nrail entries (decades from 1900, centuries before), each a first
     * section (rail_sec) and a four-digit label (rail_label); fewer than two entries: no rail. 0 years: letters. */
    int years, nrail;
    unsigned short sec_year[SG_MAX_SEC];
    unsigned char rail_sec[SG_RAIL_ITEMS];
    unsigned short rail_label[SG_RAIL_ITEMS];
    int bub_small; /* the bubble's letter label is at the smaller year size */
    int grab, rail_on, rail_i; /* a finger holds the rail; it has set a letter; the letter's section */
    int hdr_h; /* the section header's height: SG_HDR_H, 0 with Section Headers off (az_prefs sets it: the page calls it when it opens) */
    int norail; /* Index Rail off (az_prefs) */
    const char *const *sec_text;
    const char *sec_act;
    void *st_act;
} az_t;

/* The two switches of Settings > Library (appearance-index-rail, appearance-headers), read when a page opens: az_prefs sets hdr_h and norail. */
void az_prefs(az_t *az);
int azrail_setting(void);
int azrail_toggle(void);
int azhead_setting(void);
int azhead_toggle(void);

/* The rank of a character in the sections: 0 "#" (a digit, '*', anything else), 1..26 'A'..'Z' (either case). */
int az_rank_of(int c);
unsigned char az_rank_letter(int rank); /* the letter a rank shows */
/* The Z-A mirror: Z is rank 0 .. A rank 25 and "#" last (26), so the ranks still rise down the list. */
static inline int az_flip_rank(int k) { return k ? 26 - k : 26; }
void az_flip_letters(
    az_t *
        az); /* the headers and the rail of mirrored ranks: each section's letter (the rank az_sections labelled it with) shows as its mirror */
/* The sections of az->count rows whose ranks are the bytes rank[0], rank[stride], ...; no memory = a plain list (nsec 0). */
void az_sections(az_t *az, const unsigned char *rank, unsigned stride);

/* The sections of az->count rows whose years (year[i], 0 or outside 1000..2999 = none, last) are in runs: a section per run, the Unknown one last; the rail's decades. No section past SG_MAX_SEC: a plain list. */
void az_year_sections(az_t *az, const unsigned short *year);
int az_year_key(int year); /* a year's rail entry: its decade from 1900, its century before, 0 for none */

/* ---- NetEase compatibility: old AWTK A-Z furniture ---- */
int az_inset(const az_t *az);
int az_rail_on(const az_t *az);
int az_end(const az_t *az);
int az_bind(az_t *az, void *win);
void az_bind_rail(az_t *az, int (*on)(void *, void *), int (*paint)(void *, void *));
void az_decade_sections(az_t *az, const unsigned short *year, int n, int per, unsigned *start);
int az_off(const az_t *az);
int az_hdr_y(const az_t *az, int s);
int az_sec_of(const az_t *az, int i);
int az_row_y(const az_t *az, int i);
int az_rows_end(const az_t *az);
int az_max_scroll(const az_t *az);
int az_row_from(const az_t *az, int y);
int az_at(const az_t *az, int y);
void az_span(const az_t *az, int *r0, int *r1);
void az_fill(void *canvas, int x, int y0, int y1, int w, unsigned c);
void az_fill_h(void *canvas, int x, int y0, int y1, int w, unsigned c, int view_h);
void az_paint_heads(az_t *az, void *canvas);
int az_act_hit(const az_t *az, int x, int y);
int az_pin_hit(const az_t *az, int y);
int az_rail_plan(const az_t *az, int *sec);
int az_rail_span(const az_t *az, int letters);
void az_rail_fit(az_t *az, int rail_h);
void az_rail_paint(az_t *az, void *e);
void az_rail_event(az_t *az, void *e);
void az_rail_end(az_t *az);
void az_make_disc(az_t *az);
void az_free(az_t *az);
void az_redraw_rail(const az_t *az);
int az_fit(void *w, const char *text);
int az_fit_room(void *w, const char *text, int room);
