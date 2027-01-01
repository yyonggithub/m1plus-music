/* AWTK compatibility helpers for the NetEase, row-sheet, view-sort and folder-picker windows (patch/nepage.c, nelogin.c,
 * lupick.c, nerowmenu.c, viewsort.c, lift.c): the shared grid/azlist/selmode helpers these AWTK pages need. */
#include "offsets.inc"
#include "stock.h"
#include "common.h"
#include "grid.h"
#include "azlist.h"
#include "selmode.h"
#include "i18n.h"
#include "scroll.h"
#include "home.h"
#include "palette.h"
#include "utf8.h"
#include "covercache.h"
#include "nerowmenu.h"
#include "nequal.h"
#include "neaudio.h"
int ne_cards_open(int kind);

typedef struct {
    short start, len;
} pw_line_t;
void *m1_lift_sv __attribute__((section(".scratch")));
static int pod_seg2(int px, int py, int ax, int ay, int bx, int by);
static void pod_fill_row(void *canvas, int view_h, int x, int y, int w, unsigned c);
static void sm_count(m1_sel_t *s);

/* line wrapping (pcwrap.c) */
#define PW_ELLIPSIS 0x2026u

/* Characters that may break anywhere: CJK ideographs, kana and symbols (U+2E80 .. U+9FFF), the fullwidth forms (U+FF00 .. U+FFEF) and the curly double quotes. */
static int pw_cjk(unsigned c) {
    return (c >= 0x2e80 && c <= 0x9fff) || (c >= 0xff00 && c <= 0xffef) || c == 0x201c || c == 0x201d;
}

/* No line starts with these: closing punctuation, the ellipsis and the dash (tools/pod_wrap.py NO_START). */
static int pw_no_start(unsigned c) {
    static const unsigned short set[] = {0xff0c, 0x3002, 0x3001, 0xff01, 0xff1f, 0xff1b, 0xff1a, 0xff09,
                                         0x201d, 0x2019, 0x300b, 0x300d, 0x300f, 0x3011, 0x2026, 0x2014,
                                         ',',    '.',    '!',    '?',    ';',    ':',    ')'};
    unsigned i;
    for (i = 0; i < sizeof set / sizeof *set; ++i)
        if (c == set[i]) return 1;
    return 0;
}

/* No line ends with these: opening quotes and brackets (tools/pod_wrap.py NO_END). */
static int pw_no_end(unsigned c) {
    static const unsigned short set[] = {0x201c, 0x2018, 0xff08, 0x300a, 0x300c, 0x300e, 0x3010, '('};
    unsigned i;
    for (i = 0; i < sizeof set / sizeof *set; ++i)
        if (c == set[i]) return 1;
    return 0;
}

/* A line may start at s[o] (0 < o < n): after a space, before one, or next to a CJK character. */
static int pw_brk(const unsigned *s, int o) {
    return s[o - 1] == ' ' || s[o] == ' ' || pw_cjk(s[o - 1]) || pw_cjk(s[o]);
}

int pw_wrap(unsigned *s, int n, const unsigned short *adv, int room, int maxl, int ellw, pw_line_t *out) {
    int p = 0, l = 0;
    while (l < maxl) {
        int i, w = 0, q, e, o;
        while (p < n && s[p] == ' ') ++p;
        if (p >= n) break;
        for (i = p; i < n && w + adv[i] <= room; ++i)
            w += adv[i]; /* i: the first char that does not fit, n when all do */
        if (i >= n) { /* the rest fits */
            e = n;
            while (e > p && s[e - 1] == ' ') --e;
            out[l].start = (short)p, out[l].len = (short)(e - p);
            return l + 1;
        }
        if (l ==
            maxl - 1) { /* the last line and text is left: the longest prefix that fits with the ellipsis after it */
            int k = p;
            w = 0;
            while (k < n && w + adv[k] + ellw <= room) w += adv[k], ++k;
            while (k > p && (s[k - 1] == ' ' || pw_no_end(s[k - 1]))) --k;
            s[k] = PW_ELLIPSIS; /* k <= i < n */
            out[l].start = (short)p, out[l].len = (short)(k - p + 1);
            return l + 1;
        }
        q = i; /* no opportunity: break before the char that does not fit */
        for (o = i; o > p; --o)
            if (pw_brk(s, o)) {
                q = o;
                break;
            }
        if (q <= p) q = p + 1; /* a glyph wider than the line: it alone */
        while (q > p + 1 && (pw_no_start(s[q]) || pw_no_end(s[q - 1]))) --q;
        e = q;
        while (e > p && s[e - 1] == ' ') --e;
        out[l].start = (short)p, out[l].len = (short)(e - p);
        ++l;
        p = q;
    }
    return l;
}

static const char *const pill_key[5] = {"normal:", "pressed:", "over:", "focused:", "disable:"};

__attribute__((noinline)) void m1_scrim(void *scrim, int on) {
    if (!scrim) return;
    m1_show(scrim, on);
    m1_bar_scrim(on ? widget_get_window(scrim) : (void *)0, scrim, on);
}

int m1_title_gone(int off, int head) { return off >= (head ? head : SG_COLLAPSE); }

void m1_title_set(void *w, int *cur, int on) {
    if (on == *cur) return;
    *cur = on;
    if (w) widget_set_visible(w, on, 0);
}

int m1_text_wn(void *w, int dots, const char *s, unsigned n) {
    char b[M1_FIT_TAIL + 4];
    unsigned wide[M1_FIT_TAIL + 4], m = 0;
    if (dots) b[0] = b[1] = b[2] = '.', m = 3;
    if (n > M1_FIT_TAIL) n = M1_FIT_TAIL;
    memcpy(b + m, s, n);
    m += n;
    b[m] = 0;
    if (!m) return 0;
    tk_utf8_to_utf16_ex(b, m, wide, M1_FIT_TAIL + 3);
    return m1_text_w(w, wide);
}

unsigned m1_utf8_mid(const char *v, unsigned lo, unsigned hi) {
    unsigned m = (lo + hi) / 2;
    while (m < hi && m1_utf8_cont(v, m)) ++m;
    if (m >= hi || m <= lo) {
        m = lo + 1;
        while (m < hi && m1_utf8_cont(v, m)) ++m;
    }
    return m;
}

void m1_fit(void *w, const char *v, int room) {
    char l[M1_FIT_TAIL + 8];
    unsigned len = 0, lo = 0, hi, m;
    while (v[len]) ++len;
    if (len <= M1_FIT_TAIL && m1_text_wn(w, 0, v, len) <= room) { /* whole only when all of it was measured */
        widget_set_text_utf8(w, v);
        return;
    }
    hi = len > M1_FIT_TAIL ? M1_FIT_TAIL : len; /* the longest start that fits before the dots */
    while (hi && m1_utf8_cont(v, hi)) --hi;
    if (len > M1_FIT_TAIL && m1_text_wn(w, 1, v, hi) <= room)
        lo = hi; /* a longer text whose measured start fits: that start and the dots */
    while ((m = m1_utf8_mid(v, lo, hi)) < hi) {
        if (m1_text_wn(w, 1, v, m) <= room)
            lo = m;
        else
            hi = m;
    }
    while (lo && v[lo - 1] == ' ') --lo;
    memcpy(l, v, lo);
    l[lo] = l[lo + 1] = l[lo + 2] = '.';
    l[lo + 3] = 0;
    widget_set_text_utf8(w, l);
}

int m1_wrap2(void *w1, void *w2, const char *v, int room) {
    char l[M1_FIT_TAIL + 8];
    unsigned len = 0, lo, hi, m, n1, k, e;
    const char *rest;
    while (v[len]) ++len;
    widget_set_text_utf8(w2, "");
    if (len <= M1_FIT_TAIL && m1_text_wn(w1, 0, v, len) <= room) { /* one line only when all of it was measured */
        widget_set_text_utf8(w1, v);
        return 0;
    }
    lo = 0, hi = len > M1_FIT_TAIL ? M1_FIT_TAIL : len; /* the longest prefix that fits line 1 */
    while (hi < len && m1_utf8_cont(v, hi)) --hi;
    while ((m = m1_utf8_mid(v, lo, hi)) < hi) {
        if (m1_text_wn(w1, 0, v, m) <= room)
            lo = m;
        else
            hi = m;
    }
    n1 = lo;
    if (!n1) { /* a first character wider than the line: it stays alone */
        n1 = 1;
        while (m1_utf8_cont(v, n1)) ++n1;
    }
    for (k = n1; k > 0 && v[k] != ' '; --k) {
    }
    for (e = k; e > 0 && v[e - 1] == ' '; --e) {
    }
    if (!e) k = e = n1; /* no usable space: the character break */
    for (rest = v + k; *rest == ' '; ++rest) {
    }
    memcpy(l, v, e);
    l[e] = 0;
    widget_set_text_utf8(w1, l);
    m1_fit(w2, rest, room);
    return 1;
}

void m1_tap_at(m1_tap_t *t, void *e) { t->x = *(int *)((char *)e + PE_X), t->y = *(int *)((char *)e + PE_Y); }

int m1_tap_near(const m1_tap_t *t, void *e) {
    return m1_abs(*(int *)((char *)e + PE_X) - t->x) < SC_DRAG_PX &&
           m1_abs(*(int *)((char *)e + PE_Y) - t->y) < SC_DRAG_PX;
}

void m1_pill_styles(void *btn, int pw, int ph, int glyph, int gap, int tw) {
    static const char *const prop[5] = {"margin_left", "icon_at", "margin_right", "spacer", "text_align_h"};
    int margin = (pw - (glyph + gap + tw)) / 2 - (ph - glyph) / 2, i, j;
    unsigned v[4], val[5]; /* value_t: type at 0, the uint32 at 8 */
    char name[32];
    if (margin < 0) margin = 0;
    val[0] = (unsigned)margin, val[1] = 1, val[2] = 0, val[3] = (unsigned)(gap - (ph - glyph) / 2),
    val[4] = 2; /* icon_at left, text_align_h left */
    for (j = 0; j < 5; ++j) {
        memset(v, 0, sizeof v);
        value_set_uint32(v, val[j]);
        for (i = 0; i < 5; ++i) {
            unsigned k = 0, m = 0;
            while (pill_key[i][k]) name[k] = pill_key[i][k], ++k;
            while (prop[j][m]) name[k++] = prop[j][m++];
            name[k] = 0;
            widget_set_style(btn, name, v);
        }
    }
}

void m1_centre_pill(void *btn, int pw) {
    const unsigned *text = widget_get_text(btn);
    int tw = text && *text ? m1_text_w(btn, text) : 0, i;
    unsigned v[4]; /* value_t: type at 0, the uint32 at 8 */
    char name[32];
    if (!text || !*text)
        return; /* (a text that cannot be measured is taken as 0 px wide: the glyph is still put at the left, not above the text as the automatic icon position would) */
    if (tw > pw - (SG_PILL_H - SG_PILL_GLYPH) / 2 - SG_PILL_GLYPH -
                 SG_PILL_GAP) { /* too wide beside the glyph (ru "Перемешать"): the label steps down to
                                                                                      * SG_PILL_PX_SMALL, as an iOS button shrinks its title, and is measured again */
        for (i = 0; i < 5; ++i) {
            unsigned k = 0, m = 0;
            static const char fs[] = "font_size";
            while (pill_key[i][k]) name[k] = pill_key[i][k], ++k;
            while (fs[m]) name[k++] = fs[m++];
            name[k] = 0;
            memset(v, 0, sizeof v);
            value_set_uint32(v, SG_PILL_PX_SMALL);
            widget_set_style(btn, name, v);
        }
        tw = m1_text_w(btn, text);
    }
    m1_pill_styles(btn, pw, SG_PILL_H, SG_PILL_GLYPH, SG_PILL_GAP, tw);
}

int m1_make_marks(void *win, void *mark[2]) {
    mark[0] = m1_make_mark(win, "unselect");
    mark[1] = m1_make_mark(win, "selected");
    if (mark[0] && mark[1]) return 1;
    if (mark[0]) bitmap_destroy(mark[0]);
    if (mark[1]) bitmap_destroy(mark[1]);
    mark[0] = mark[1] = (void *)0;
    return 0;
}

void *m1_make_chevron(void) {
    unsigned *px, rgb = pal_map(POD_CHEV_RGB);
    int x, y, i, j, n, d;
    void *b = bitmap_create_ex(POD_CHEV_W, POD_CHEV_H, POD_CHEV_W * 4, BITMAP_RGBA8888);
    if (!b) return (void *)0;
    px = (unsigned *)bitmap_lock_buffer_for_write(b);
    if (!px || bitmap_get_line_length(b) != POD_CHEV_W * 4) {
        if (px) bitmap_unlock_buffer(b);
        bitmap_destroy(b);
        return (void *)0;
    }
    for (y = 0; y < POD_CHEV_H; ++y)
        for (x = 0; x < POD_CHEV_W; ++x) {
            for (n = 0, i = 0; i < 4; ++i)
                for (j = 0; j < 4; ++j) {
                    int sx = x * 8 + 2 * j + 1, sy = y * 8 + 2 * i + 1;
                    d = pod_seg2(sx, sy, 14, 14, 68, 64);
                    if (pod_seg2(sx, sy, 68, 64, 14, 114) < d) d = pod_seg2(sx, sy, 68, 64, 14, 114);
                    if (d <= 64) ++n; /* half the stroke's width: 1 px */
                }
            px[y * POD_CHEV_W + x] = (unsigned)(n * 255 / 16) << 24 | rgb;
        }
    bitmap_unlock_buffer(b);
    return b;
}

void *m1_sync_chevron(void *bmp, int *light) {
    int want = pal_light() != 0;
    if (bmp && light && *light == want) return bmp;
    if (bmp) bitmap_destroy(bmp);
    if (light) *light = want;
    return m1_make_chevron();
}

void m1_capsule(void *canvas, int view_h, int x, int y, int w, int h, int r, unsigned c) {
    int i, top, bottom;
    unsigned a;
    if (r > h / 2) r = h / 2;
    if (r > w / 2) r = w / 2;
    if (r < 0) r = 0;
    /* the corner rows, from the outside in: the circle's chord on the row's middle, its ends smoothed by a pixel of partial cover */
    for (i = 0; i < r; ++i) {
        int dy = 2 * (r - i) - 1, inset, x0, f;
        inset = r * 256 - (int)(m1_isqrt((unsigned)(4 * r * r - dy * dy) << 16) / 2); /* in 1/256 px */
        x0 = inset >> 8, f = inset & 255;
        a = (unsigned)(255 - f);
        top = y + i, bottom = y + h - 1 - i;
        if (f) {
            unsigned edge = (c & 0x00ffffffu) | (((c >> 24) * a / 255) << 24);
            pod_fill_row(canvas, view_h, x + x0, top, 1, edge);
            pod_fill_row(canvas, view_h, x + w - 1 - x0, top, 1, edge);
            pod_fill_row(canvas, view_h, x + x0, bottom, 1, edge);
            pod_fill_row(canvas, view_h, x + w - 1 - x0, bottom, 1, edge);
            ++x0;
        }
        pod_fill_row(canvas, view_h, x + x0, top, w - 2 * x0, c);
        pod_fill_row(canvas, view_h, x + x0, bottom, w - 2 * x0, c);
    }
    top = y + r, bottom = y + h - r;
    if (top < 0) top = 0;
    if (bottom > view_h) bottom = view_h;
    if (bottom > top) {
        ui_fill_color(canvas, c);
        canvas_fill_rect(canvas, x, top, w, bottom - top);
    }
}

static int pod_seg2(int px, int py, int ax, int ay, int bx,
                    int by) { /* the squared distance of (px, py) to the segment a-b */
    int dx = bx - ax, dy = by - ay, n = (px - ax) * dx + (py - ay) * dy, d = dx * dx + dy * dy, cx, cy, cr;
    if (n <= 0)
        cx = px - ax, cy = py - ay;
    else if (n >= d)
        cx = px - bx, cy = py - by;
    else {
        cr = (px - ax) * dy - (py - ay) * dx; /* the cross product: distance = |cr| / sqrt(d) */
        return cr * cr / d;
    }
    return cx * cx + cy * cy;
}

static void pod_fill_row(void *canvas, int view_h, int x, int y, int w, unsigned c) {
    if (w <= 0 || y < 0 || y >= view_h) return;
    ui_fill_color(canvas, c);
    canvas_fill_rect(canvas, x, y, w, 1);
}

static int grid_width(void *canvas, const unsigned *s, unsigned n) {
    float w = canvas_measure_text(canvas, s, n);
    return (int)(w + 0.999f);
}

static int grid_fit(void *canvas, unsigned *s, int maxw) {
    unsigned len = 0, lo, hi;
    while (s[len]) len++;
    if (len && grid_width(canvas, s, len) > maxw) {
        lo = 0, hi = len - 1; /* the prefix kept; the last char never fits with the ellipsis after it */
        while (lo < hi) {
            unsigned mid = (lo + hi + 1) / 2, keep = s[mid];
            s[mid] = ELLIPSIS;
            if (grid_width(canvas, s, mid + 1) <= maxw)
                lo = mid;
            else
                hi = mid - 1;
            s[mid] = keep;
        }
        s[lo] = ELLIPSIS;
        s[lo + 1] = 0;
        len = lo + 1;
    }
    return (int)len;
}

static void grid_wide(unsigned *dst, const char *s) {
    unsigned n = 0;
    while (s[n] && n < 255) n++;
    tk_utf8_to_utf16_ex(s, n, dst, GRID_TEXT);
}

void grid_set(grid_tile_t *t, const char *album, const char *artist, unsigned ckey) {
    t->ckey = ckey;
    grid_wide(t->title, album);
    grid_wide(t->artist, artist);
}

static void grid_name_at(void *canvas, grid_t *g, unsigned *s, int n, int x, int y, int view_h) {
    unsigned tmp[2], e[2];
    unsigned short adv[64];
    pw_line_t ln[2];
    int i, k, nl, inset = g->side * 8 / 100, pitch = g->side >= 120 ? 22 : 18, room = g->side - 2 * inset;
    widget_prepare_text_style(g->st_title, canvas);
    tmp[1] = 0;
    for (i = 0; i < n; ++i) tmp[0] = s[i], adv[i] = (unsigned short)m1_text_w(g->st_title, tmp);
    e[0] = ELLIPSIS, e[1] = 0;
    nl = pw_wrap(s, n, adv, room, 2, m1_text_w(g->st_title, e), ln);
    for (k = 0; k < nl; ++k) {
        const unsigned *l = s + ln[k].start;
        int len = ln[k].len, w = 0, ly = y + inset + k * pitch, rect[4];
        while (len > 0 && l[len - 1] == ' ') --len;
        for (i = 0; i < len; ++i) tmp[0] = l[i], w += m1_text_w(g->st_title, tmp);
        rect[0] = x + inset, rect[1] = ly, rect[2] = w, rect[3] = pitch;
        if (len > 0 && (view_h <= 0 || (ly >= 0 && ly + pitch <= view_h)))
            canvas_draw_text_in_rect(canvas, l, (unsigned)len, rect);
    }
}

void grid_wall_name(void *canvas, grid_t *g, const grid_tile_t *t, int x, int y) {
    unsigned s[GRID_TEXT];
    int n;
    if (g->text || t->art != 2 || t->load || g->side < GRID_NAME_MIN || !g->st_title) return;
    memcpy(s, t->title, sizeof s); /* (the wrap may cut the copy with an ellipsis: the tile's text stays whole) */
    for (n = 0; n < GRID_TEXT - 1 && s[n]; ++n) {
    }
    if (n) grid_name_at(canvas, g, s, n, x, y, 0);
}

void grid_plc_name(void *canvas, grid_t *g, const grid_tile_t *t, const char *name, int x, int y, int view_h) {
    unsigned s[64];
    int n;
    if (!t->nm || t->art != 1 || g->side < GRID_NAME_MIN || !g->st_title || !name || !*name) return;
    tk_utf8_to_utf16_ex(name, strlen(name), s, 64);
    for (n = 0; s[n] && n < 63; ++n) {
    }
    grid_name_at(canvas, g, s, n, x, y, view_h);
}

int grid_cell_x(int i) { return GRID_MARGIN + i % GRID_COLS * GRID_COL_PITCH; }

int grid_cell_y(int i, int origin_y) { return origin_y + i / GRID_COLS * GRID_PITCH; }

int grid_x(const grid_t *g, int i) { return g->margin + i % g->cols * g->colp; }

int grid_y(const grid_t *g, int i, int origin_y) { return origin_y + i / g->cols * g->pitch; }

int grid_hit(const grid_t *g, int x, int y, int origin_y, int count) {
    int cy = y - origin_y, cx = x - g->margin, row, col, a;
    if (cy < 0 || cx < 0) return -1;
    row = cy / g->pitch, col = cx / g->colp;
    if (cy % g->pitch >= g->cell_h || cx % g->colp >= g->side || col >= g->cols) return -1;
    a = row * g->cols + col;
    return a < count ? a : -1;
}

int grid_cell_at(int x, int y, int origin_y, int count) {
    int cy = y - origin_y, cx = x - GRID_MARGIN, row, col, a;
    if (cy < 0 || cx < 0) return -1;
    row = cy / GRID_PITCH, col = cx / GRID_COL_PITCH;
    if (cy % GRID_PITCH >= GRID_CELL_H || cx % GRID_COL_PITCH >= GRID_COVER || col >= GRID_COLS) return -1;
    a = row * GRID_COLS + col;
    return a < count ? a : -1;
}

void grid_text(void *canvas, grid_tile_t *t, int pass, int x, int y, int w, int h, int view_h) {
    unsigned *s = pass ? t->artist : t->title;
    int *len = pass ? &t->aw : &t->tw, fit = pass ? GRID_FIT_ARTIST : GRID_FIT_TITLE;
    int rect[4];
    rect[0] = x, rect[1] = y, rect[2] = w, rect[3] = h;
    if (!(t->fit & fit)) *len = grid_fit(canvas, s, w), t->fit |= fit;
    if (*len && (view_h <= 0 || (y >= 0 && y + h <= view_h))) canvas_draw_text_in_rect(canvas, s, (unsigned)*len, rect);
}

void grid_blit_from(void *canvas, void *bmp, int sx, int sy, int w, int h, int x, int y, int view_h) {
    int top = y < 0 ? -y : 0, bottom = view_h > 0 && y + h > view_h ? view_h - y : h;
    int src[4], dst[4];
    if (!bmp || bottom <= top) return;
    src[0] = sx, src[1] = sy + top, src[2] = w, src[3] = bottom - top;
    dst[0] = x, dst[1] = y + top, dst[2] = w, dst[3] = bottom - top;
    canvas_draw_image(canvas, bmp, src, dst);
}

void grid_mark_draw(void *canvas, void *bmp, int x, int top, int view_h) {
    int src[4], dst[4];
    if (top < 0 || top + SG_MARK > view_h) return;
    src[0] = src[1] = 0, src[2] = src[3] = SG_MARK;
    dst[0] = x, dst[1] = top, dst[2] = dst[3] = SG_MARK;
    canvas_draw_image(canvas, bmp, src, dst);
}

void grid_blit(void *canvas, grid_t *g, grid_tile_t *t, int x, int y, int view_h) {
    void *bmp = t->art == 1 ? t->bmp : g->placeholder;
    int src[4], dst[4];
    grid_blit_from(canvas, bmp, 0, 0, g->side, g->side, x, y, view_h);
    if (bmp && t->load && t->art != 1 &&
        g->spin
            [0]) { /* a source's cover on its way: the spinner on the disc, cut at the view's edges as the cover is */
        int px = g->spin_px, sy = y + (g->side - px) / 2;
        int st = sy < 0 ? -sy : 0, sb = view_h > 0 && sy + px > view_h ? view_h - sy : px;
        if (sb <= st) return;
        src[0] = 0, src[1] = st, src[2] = px, src[3] = sb - st;
        dst[0] = x + (g->side - px) / 2, dst[1] = sy + st, dst[2] = px, dst[3] = sb - st;
        canvas_draw_image(canvas, g->spin[g->spin_n & 7], src, dst);
    }
}

void grid_paint_base(void *canvas, grid_t *g, int first, int last, int base, int origin_y, int view_h,
                     grid_tile_t *(*tile_of)(void *, int), void *ctx) {
    int a, pass;
    for (a = first; a < last; ++a)
        grid_blit(canvas, g, tile_of(ctx, a), grid_x(g, a - base), grid_y(g, a - base, origin_y), view_h);
    if (!g->text) { /* the wall: no lines under the covers, the title on a cover that has none */
        for (a = first; a < last; ++a)
            grid_wall_name(canvas, g, tile_of(ctx, a), grid_x(g, a - base), grid_y(g, a - base, origin_y));
        return;
    }
    for (
        pass = 0; pass < 2;
        ++pass) { /* albums, then artists: one text style at a time, cut at the view's edges by the scroll_view's clip */
        widget_prepare_text_style(pass ? g->st_sub : g->st_title, canvas);
        for (a = first; a < last; ++a)
            grid_text(canvas, tile_of(ctx, a), pass, grid_x(g, a - base),
                      grid_y(g, a - base, origin_y) + GRID_COVER + GRID_TITLE_GAP + (pass ? GRID_TITLE_H : 0),
                      GRID_COVER, pass ? GRID_SUB_H : GRID_TITLE_H, 0);
    }
}

void grid_paint(void *canvas, grid_t *g, int first, int last, int origin_y, int view_h,
                grid_tile_t *(*tile_of)(void *, int), void *ctx) {
    grid_paint_base(canvas, g, first, last, 0, origin_y, view_h, tile_of, ctx);
}

int grid_moving(void *sv) {
    void *wa;
    if (!sv) return 0;
    if (*(unsigned char *)((char *)sv + SC_PRESSED) && *(unsigned char *)((char *)sv + SC_DRAGGED)) return 1;
    wa = *(void **)((char *)sv + SC_WA);
    return wa && *(int *)((char *)wa + SC_AN_STATE) == SC_AN_RUNNING && *(void **)((char *)wa + SC_AN_WIDGET) == sv;
}

/* azlist AWTK furniture */
#define AZ_TEXT 48 /* wide characters of a named header or its text button, the NUL included */
#define AZ_TEXT_W 200 /* a named header's text box */
#define AZ_ACT_PAD \
    16 /* the text button takes a touch this far left of its text (and to the screen's edge on the right) */

#define P(w, off) (*(void **)((char *)(w) + (off)))

#define SG_RANKS 27
#if SG_MAX_SEC < SG_RANKS
#error a section per rank does not fit
#endif

int az_bind(az_t *az, void *win) {
    az->st_hdr = widget_lookup(win, "label_hdr", 1);
    az->st_rail = widget_lookup(win, "label_rail", 1);
    az->st_rail_on = widget_lookup(win, "label_rail_on", 1);
    az->rail = widget_lookup(win, "sg_rail", 1);
    az->bubble = widget_lookup(win, "sg_bubble", 1);
    az->bubble_letter = widget_lookup(win, "sg_bubble_letter", 1);
    return az->st_hdr && az->st_rail && az->st_rail_on && az->rail && az->bubble && az->bubble_letter;
}

void az_bind_rail(az_t *az, int (*on)(void *, void *), int (*paint)(void *, void *)) {
    widget_on(az->rail, EVT_POINTER_DOWN, on, (void *)0);
    widget_on(az->rail, EVT_POINTER_MOVE, on, (void *)0);
    widget_on(az->rail, EVT_POINTER_UP, on, (void *)0);
    widget_on(az->rail, EVT_POINTER_ABORT, on, (void *)0);
    widget_on(az->rail, EVT_AFTER_PAINT, paint, (void *)0);
}

/* The sections of the stock Title order. It sorts by the whole title (toolsQueryDbTable's comparator) and the Initial is the scan's first surviving character, so the
 * two only roughly agree (a symbol that sorts after 'z', an accented letter, a dropped kana, a CJK title placed by its whole pinyin): the songs are not in runs of
 * equal letters, and a section per run would leave no headers and no rail over SG_MAX_SEC runs. The list keeps the stock order (the play queue), so the sections
 * are the non-decreasing labelling of the songs that puts the most of them under their own letter: a stray stays in the section around it and cannot open one
 * early. One pass forward keeps m[r] = the most songs labelled correctly so far with a last label <= r and, per song, a bit per rank that says the best for r
 * came from a lower label; one pass back reads the labels off; a section starts where the label changes. 4 bytes per song, for the duration of the call; no
 * memory = a plain list. At most SG_RANKS sections. */

/* The Year order's sections (Albums, list mode): the albums are already sorted by year (newest first or oldest first, the ones without a year last), so a section is a run of equal years and
 * the Unknown section, if there is one, is the last. The rail has an entry per decade that has albums (from 1900, named by its first year) and one per century before 1900 ("1800", "1700"), the
 * Unknown section none; an entry jumps to its first section. More entries than SG_RAIL_ITEMS (only years before 1900 in more than eight centuries make it) leave the surplus ones to the
 * last entry. More runs than SG_MAX_SEC (128 distinct years): a plain list. */

/* The Albums grid's sections in the Year order: the same albums (year[i], 0 = none, last) grouped by az_year_key (a decade from 1900, a century before, the Unknown ones last), each section starting a
 * new grid row of per albums. az counts grid rows (count; sec_start[s] is section s's first row, sec_year[s] its key, years 2: the headers read "2020s"), start[s] is its first album (SG_MAX_SEC entries).
 * Rows are az->row apart (the caller's). More sections than SG_MAX_SEC (not reachable with the keys' 23 values): none, a plain grid. */
void az_decade_sections(az_t *az, const unsigned short *year, int n, int per, unsigned *start) {
    int i, rows = 0;
    az->nsec = az->years = az->count = 0;
    for (i = 0; i < n; ++i) {
        int key = az_year_key(year[i]);
        if (i && key == az->sec_year[az->nsec - 1]) continue;
        if (az->nsec >= SG_MAX_SEC) {
            az->nsec = 0;
            return;
        }
        if (i) rows += (i - (int)start[az->nsec - 1] + per - 1) / per;
        start[az->nsec] = (unsigned)i, az->sec_start[az->nsec] = (unsigned)rows, az->sec_letter[az->nsec] = 0,
        az->sec_year[az->nsec++] = (unsigned short)key;
    }
    if (n) rows += (n - (int)start[az->nsec - 1] + per - 1) / per;
    az->count = rows, az->years = 2;
}

int az_rail_on(const az_t *az) { return az->nsec > 0 && !az->norail && (!az->years || az->nrail > 1); }

/* The two switches of Settings > Library, read when a page opens (set_read: one character). Index Rail and Section Headers are
 * both on unless the file says "0". A toggle saves first and changes only when the save worked: the new state, or -1. */

int az_inset(const az_t *az) { return az_rail_on(az) ? SG_RAIL_INSET : 0; }
int az_end(const az_t *az) { return LIST_HAIR_END - az_inset(az); }

/* Geometry. The rows (and the headers, with sections) start at az->top; section s's header is at az_hdr_y(s), its rows follow. */
int az_off(const az_t *az) { return az->sv ? I(az->sv, SC_YOFF) : 0; }

int az_hdr_y(const az_t *az, int s) { return az->top + s * az->hdr_h + (int)az->sec_start[s] * az->row; }

int az_sec_of(const az_t *az, int i) {
    int s = az->nsec - 1;
    while (s > 0 && (int)az->sec_start[s] > i) --s;
    return s;
}

int az_row_y(const az_t *az, int i) {
    return az->top + (az->nsec ? (az_sec_of(az, i) + 1) * az->hdr_h : 0) + i * az->row;
}
int az_rows_end(const az_t *az) { return az->top + az->nsec * az->hdr_h + az->count * az->row; }

int az_max_scroll(const az_t *az) {
    int m = az->content - GRID_VIEW_H;
    return m > 0 ? m : 0;
}

int az_row_from(const az_t *az, int y) {
    int s, i;
    if (!az->count) return 0;
    if (y < az->top) return 0;
    if (!az->nsec)
        i = (y - az->top) / az->row;
    else {
        s = az->nsec - 1;
        while (s > 0 && az_hdr_y(az, s) > y) --s;
        i = y < az_hdr_y(az, s) + az->hdr_h ? (int)az->sec_start[s]
                                            : (int)az->sec_start[s] + (y - az_hdr_y(az, s) - az->hdr_h) / az->row;
    }
    return i > az->count - 1 ? az->count - 1 : i;
}

int az_at(const az_t *az, int y) {
    int i;
    if (y < az->top || !az->count) return -1;
    i = az_row_from(az, y);
    return y >= az_row_y(az, i) && y < az_row_y(az, i) + az->row ? i : -1;
}

/* The rows [*r0, *r1] that touch the view (r1 < r0 for none), inside [0, count - 1] also while a drag pulls the list past an end. */
void az_span(const az_t *az, int *r0, int *r1) {
    int s = az_off(az), n = az->count;
    *r0 = az_row_from(az, s < 0 ? 0 : s);
    *r1 = az_row_from(az, s + GRID_VIEW_H - 1);
    if (n && az_row_y(az, *r1) > s + GRID_VIEW_H - 1)
        --*r1; /* the last pixel is in a header: the row after it is not in view */
    if (n && az_row_y(az, *r0) + az->row <= s) ++*r0;
    if (*r1 > n - 1) *r1 = n - 1;
    if (*r0 < 0) *r0 = 0;
}

/* Paint: coordinates are the window's (its top is 0): the scroll_view has moved the canvas up by yoffset, which the page's paint adds back (CANVAS_OY). */
void az_fill_h(void *canvas, int x, int y0, int y1, int w, unsigned c, int view_h) {
    if (y0 < 0) y0 = 0;
    if (y1 > view_h) y1 = view_h;
    if (y1 <= y0) return;
    ui_fill_color(canvas, c);
    canvas_fill_rect(canvas, x, y0, w, y1 - y0);
}

void az_fill(void *canvas, int x, int y0, int y1, int w, unsigned c) {
    az_fill_h(canvas, x, y0, y1, w, c, GRID_VIEW_H);
}

/* The header letter of section s with its top at window y (only when it lies wholly inside the window, as every text). */
/* A TR key as wide text; the characters. */
static unsigned az_wide(const char *key, unsigned *w, unsigned cap) {
    const char *t = TR(key);
    unsigned n = 0, len = 0;
    w[0] = 0;
    if (!t) return 0;
    while (t[len]) ++len;
    tk_utf8_to_utf16_ex(t, len, w, cap - 1);
    while (n < cap - 1 && w[n]) ++n;
    w[n] = 0;
    return n;
}

/* The text button's width (its text measured in st_act's style, 0 for none). */
static int az_act_w(const az_t *az) {
    unsigned w[AZ_TEXT];
    if (!az->sec_text || !az->sec_act || !az->st_act || !az_wide(az->sec_act, w, AZ_TEXT)) return 0;
    return m1_text_w(az->st_act, w);
}

/* A year's four digits as wide text, or the language's "Unknown" for 0; the characters. */
static unsigned az_year_wide(int year, unsigned *w) {
    unsigned i;
    if (!year) return az_wide("Unknown", w, AZ_TEXT);
    for (i = 0; i < 4; ++i, year /= 10) w[3 - i] = (unsigned)('0' + year % 10);
    w[4] = 0;
    return 4;
}

/* A decade (or century) key as wide text with its "s" ("2020s"), or "Unknown" for 0. */
static unsigned az_decade_wide(int key, unsigned *w) {
    unsigned n = az_year_wide(key, w);
    if (key) w[n++] = 's', w[n] = 0;
    return n;
}

static void az_letter_text(const az_t *az, void *canvas, int s, int y) {
    unsigned w[AZ_TEXT], n = 1;
    int rect[4], aw;
    if (y < 0 || y + az->hdr_h > GRID_VIEW_H) return;
    w[0] = az->sec_letter[s], w[1] = 0;
    rect[0] = SG_HDR_X, rect[1] = y, rect[2] = 100, rect[3] = az->hdr_h - 1;
    if (az->years) {
        n = az->years == 2 ? az_decade_wide(az->sec_year[s], w) : az_year_wide(az->sec_year[s], w);
        rect[2] = AZ_TEXT_W;
    } else if (az->sec_text)
        n = az_wide(az->sec_text[s], w, AZ_TEXT), rect[2] = AZ_TEXT_W;
    canvas_draw_text_in_rect(canvas, w, n, rect);
    if (s == 0 &&
        (aw = az_act_w(az)) >
            0) { /* the text button, right aligned at the rows' end; the header style is put back for the headers that follow */
        n = az_wide(az->sec_act, w, AZ_TEXT);
        widget_prepare_text_style(az->st_act, canvas);
        rect[0] = az_end(az) - aw, rect[2] = aw;
        canvas_draw_text_in_rect(canvas, w, n, rect);
        widget_prepare_text_style(az->st_hdr, canvas);
    }
}

/* The pinned header: the section the window's top is in, at the top; the next header, as it arrives, pushes it up. Returns its section (-1 for none)
 * and the y of its band (<= 0). */
static int az_pinned(const az_t *az, int *y) {
    int s = az_off(az), k = az->nsec - 1;
    if (!az->nsec || !az->hdr_h) return -1;
    while (k >= 0 && az_hdr_y(az, k) > s) --k;
    if (k < 0) return -1;
    *y = k + 1 < az->nsec && az_hdr_y(az, k + 1) - s < az->hdr_h ? az_hdr_y(az, k + 1) - s - az->hdr_h : 0;
    return k;
}

int az_act_hit(const az_t *az, int x, int y) {
    int aw = az_act_w(az), py = 0, top;
    if (aw <= 0 || !az->nsec || !az->hdr_h) return 0;
    top = az_pinned(az, &py) == 0 ? az_off(az) + py : az_hdr_y(az, 0);
    return x >= az_end(az) - aw - AZ_ACT_PAD && y >= top && y < top + az->hdr_h;
}

int az_pin_hit(const az_t *az, int y) {
    int py = 0, top;
    if (az_pinned(az, &py) < 0) return 0;
    top = az_off(az) + py;
    return y >= top && y < top + az->hdr_h;
}

/* The letters of the headers, then the pinned band (the page's black over the rows scrolling under it: the headers in the flow have no band) and its letter. */
void az_paint_heads(az_t *az, void *canvas) {
    int s, pin, py, off = az_off(az);
    if (!az->nsec || !az->hdr_h) return; /* Section Headers off: nothing to draw, the rows have closed up */
    widget_prepare_text_style(az->st_hdr, canvas);
    for (s = 0; s < az->nsec; ++s) az_letter_text(az, canvas, s, az_hdr_y(az, s) - off);
    pin = az_pinned(az, &py); /* over everything: the pinned band and its letter */
    if (pin >= 0) {
        az_fill(canvas, 0, py, py + az->hdr_h, 320, SG_HDR_BG);
        az_letter_text(az, canvas, pin, py);
    }
}

/* The rail. */
void az_redraw_rail(const az_t *az) { widget_invalidate_force(az->rail, (void *)0); }

/* The rail's plan (the stock page's index shows A F K P U Z with two dots between: an image, search_icon.png): the letters it draws, as section numbers in sec[],
 * and how many (the return). At most SG_RAIL_ITEMS items fit: the sections' own letters when there are that few, else every k-th section (k from 2 up, until the
 * letters with a dot between each pair fit) with the first and the last always there (a multiple of k within half a step of the last gives way to it). A rail with
 * fewer letters than sections (the return < az->nsec) has a dot between two letters: item 2j is letter j, item 2j + 1 a dot. */
/* Dots sit between two letters when the plan skips sections; the years' entries are every one drawn. */
static int az_dots(const az_t *az, int letters) { return !az->years && letters < az->nsec; }

int az_rail_plan(const az_t *az, int *sec) {
    int n = az->nsec, k, m, i;
    if (az->years) { /* the decades' entries, each at its first section: all fit (az_year_sections), no dots */
        for (i = 0; i < az->nrail; ++i) sec[i] = az->rail_sec[i];
        return az->nrail;
    }
    if (n <= SG_RAIL_ITEMS) {
        for (i = 0; i < n; ++i) sec[i] = i;
        return n;
    }
    for (k = 2;; ++k) {
        for (m = 0, i = 0; i < n - 1; i += k) sec[m++] = i;
        if (m > 1 && n - 1 - sec[m - 1] < (k + 1) / 2) --m;
        sec[m++] = n - 1;
        if (2 * m - 1 <= SG_RAIL_ITEMS) return m;
    }
}

int az_rail_span(const az_t *az, int letters) {
    return (az_dots(az, letters) ? 2 * letters - 1 : letters) * SG_RAIL_PITCH;
} /* the drawn height */

/* The rail widget is the drawn span plus SG_RAIL_PAD above and below, centred on the list of rail_h px (the bar of select mode leaves less than the window; a touch
 * further from the span reaches the rows, and the wide column takes none of the rows' right edge or the pills outside it); inside it the span starts at
 * SG_RAIL_PAD. There only when there are sections. */
void az_rail_fit(az_t *az, int rail_h) {
    int sec[SG_MAX_SEC], span;
    if (az->nsec > 0) {
        span = az_rail_span(az, az_rail_plan(az, sec));
        widget_move(az->rail, SG_RAIL_X, SG_LIST_Y + (rail_h - span) / 2 - SG_RAIL_PAD);
        widget_resize(az->rail, SG_RAIL_W, span + 2 * SG_RAIL_PAD);
    }
    m1_show(az->rail, az_rail_on(az) && az->count);
    az_redraw_rail(az);
}

static void az_bubble(az_t *az, int i) { /* the bubble shows section i's letter, or hides */
    char s[8];
    int k, small = az->years;
    if (i < 0) {
        widget_set_visible(az->bubble, 0, 0);
        return;
    }
    if (small != az->bub_small) { /* four digits are set smaller than a letter to fit the bubble */
        static const char *const key[3] = {"normal:font_size", "disable:font_size", "focused:font_size"};
        unsigned v[4];
        for (k = 0; k < 3; ++k) {
            memset(v, 0, sizeof v);
            value_set_uint32(v, small ? SG_BUBBLE_PX_YEAR : SG_BUBBLE_PX);
            widget_set_style(az->bubble_letter, key[k], v);
        }
        az->bub_small = small;
    }
    if (az->years) {
        int y = az_year_key(az->sec_year[i]);
        for (k = 0; k < 4; ++k, y /= 10) s[3 - k] = (char)('0' + y % 10);
        s[4] = 0;
    } else
        s[0] = (char)az->sec_letter[i], s[1] = 0;
    widget_set_text_utf8(az->bubble_letter, s);
    widget_set_visible(az->bubble, 1, 0);
}

/* Section i's header at the window's top (clamped); a coasting list stops first. */
static void az_jump(az_t *az, int i) {
    int v = i ? az_hdr_y(az, i) : 0,
        max = az_max_scroll(az); /* (the first section: the top, the large title and the pills with it) */
    void *wa = P(az->sv, SC_WA);
    if (wa && I(wa, SC_AN_STATE) == SC_AN_RUNNING && P(wa, SC_AN_WIDGET) == az->sv) { /* patch/scroll.c sc_down */
        widget_animator_destroy(wa);
        stock_scroll_done(az->sv, (void *)0);
    }
    widget_set_prop_int(az->sv, "yoffset", v > max ? max : v);
}

static void az_rail_set(az_t *az, int i) {
    if (i == az->rail_i && az->rail_on) return;
    az->rail_i = i;
    az->rail_on = 1;
    az_jump(az, i);
    az_bubble(az, i);
    az_redraw_rail(az);
}

void az_rail_end(az_t *az) {
    if (!az->grab) return;
    az->grab = az->rail_on = 0;
    widget_ungrab(az->win, az->rail);
    az_bubble(az, -1);
    az_redraw_rail(az);
}

/* DOWN grabs the touch (the moves and the release come here wherever they go), every position sets the letter under it (above the first and below the last: those). */
void az_rail_event(az_t *az, void *e) {
    int type, pt[2], i, l, sec[SG_MAX_SEC];
    if (!e || !az_rail_on(az)) return;
    type = I(e, 0);
    if (type == EVT_POINTER_UP || type == EVT_POINTER_ABORT) {
        az_rail_end(az);
        return;
    }
    if (type == EVT_POINTER_DOWN) {
        if (!az->grab) widget_grab(az->win, az->rail);
        az->grab = 1, az->rail_on = 0; /* a new touch: its first letter always sets */
    } else if (!az->grab)
        return;
    pt[0] = I(e, PE_X), pt[1] = I(e, PE_Y);
    widget_to_local(az->rail, pt);
    l = az_rail_plan(
        az,
        sec); /* the drawn span, however many letters it shows, is split into the sections: every one is reachable */
    if (az->years) { /* each entry's own item: its first section */
        i = pt[1] < SG_RAIL_PAD ? 0 : (pt[1] - SG_RAIL_PAD) / SG_RAIL_PITCH;
        az_rail_set(az, sec[i > l - 1 ? l - 1 : i]);
        return;
    }
    i = pt[1] < SG_RAIL_PAD ? 0
                            : (pt[1] - SG_RAIL_PAD) * az->nsec /
                                  az_rail_span(az, l); /* (the span starts SG_RAIL_PAD down the widget) */
    if (i > az->nsec - 1) i = az->nsec - 1;
    az_rail_set(az, i);
}

/* Alignment (tools/pod_ui.py rail_metrics derives the two numbers from the tree's own font and pod.py writes them to stock.h):
 * vertically the 12 px text box of a 13 px item sits at its top and the baseline int(ascender * scale) lower, so the cap ink centre is SG_RAIL_INK2 / 2 below the
 * item's top; a dot goes where the midpoint of two letters' ink centres is (one item below the upper letter's centre: the letters are two items apart), so its top is
 * (INK2 - DOT) / 2 into its item, and the disc is centred on the same line. Horizontally canvas_draw_text_in_rect puts a text of measured width lw (the truncated
 * advances + 1 px per glyph) at rect.x + (rect.w - lw) / 2, integer: so the rect is SG_RAIL_TEXT_W wide, centred on the dots' x and moved by the letter's own
 * SG_RAIL_DX so the ink (not the advance) is centred on that x within half a pixel. */
static const signed char az_rail_dx[27] = SG_RAIL_DX; /* "#", A..Z */
#define SG_RAIL_DOT_Y ((SG_RAIL_INK2 - SG_RAIL_DOT) / 2)
#define SG_RAIL_DISC_Y \
    (-((SG_RAIL_DISC - SG_RAIL_INK2 + 1) / 2)) /* floor((INK2 - DISC) / 2), negative: the disc starts above the item */

/* The pill behind the touched entry j: its label's width and 10 px, inside the touch column. */
static int az_rail_label_w(const az_t *az, int j) {
    unsigned w[8];
    int pw;
    az_year_wide(az->rail_label[j], w);
    pw = m1_text_w(az->st_rail, w) + 10;
    return pw > SG_RAIL_W ? SG_RAIL_W : pw < SG_RAIL_DISC ? SG_RAIL_DISC : pw;
}

/* The rail (its own EVT_AFTER_PAINT, the rail's coordinates, the span from SG_RAIL_PAD): the plan's letters, a dot between two of them when the plan skips sections,
 * the touched letter (when it is a drawn one) on its disc with a black letter. */
void az_rail_paint(az_t *az, void *e) {
    void *canvas = e ? *(void **)((char *)e + EVENT_PAINT_CANVAS) : (void *)0;
    int j, k, l, y0 = SG_RAIL_PAD, step, dots, pass, rect[4], sec[SG_MAX_SEC];
    unsigned w[8];
    if (!canvas || !az_rail_on(az)) return;
    if (az->disc && az->disc_fill != ui_ink(pal_fill())) {
        az_free(az);
        az_make_disc(az);
    }
    l = az_rail_plan(az, sec);
    dots = az_dots(az, l);
    step = dots ? 2 : 1; /* the items a letter takes with the dot after it */
    if (dots) {
        int x = SG_RAIL_CX - SG_RAIL_X - SG_RAIL_DOT / 2;
        ui_fill_color(canvas, SG_RAIL_DOT_RGB);
        for (j = 0; j + 1 < l; ++j) { /* a dot of four pixels: the cross of two bars cuts its corners */
            int y = y0 + (step * j + 1) * SG_RAIL_PITCH + SG_RAIL_DOT_Y;
            canvas_fill_rect(canvas, x, y + 1, SG_RAIL_DOT, SG_RAIL_DOT - 2);
            canvas_fill_rect(canvas, x + 1, y, SG_RAIL_DOT - 2, SG_RAIL_DOT);
        }
    }
    if (az->rail_on && az->disc) {
        for (j = 0; j < l; ++j) {
            if (sec[j] == az->rail_i) {
                int src[4], dst[4];
                src[0] = src[1] = 0, src[2] = src[3] = SG_RAIL_DISC;
                dst[0] = SG_RAIL_CX - SG_RAIL_X - SG_RAIL_DISC / 2,
                dst[1] = y0 + step * j * SG_RAIL_PITCH + SG_RAIL_DISC_Y, dst[2] = dst[3] = SG_RAIL_DISC;
                if (az->years) { /* the disc stretched to a pill behind the four digits: its two halves, the middle column between them */
                    int pw = az_rail_label_w(az, j), h = SG_RAIL_DISC / 2, x0 = SG_RAIL_W / 2 - pw / 2;
                    src[2] = h, dst[0] = x0, dst[2] = h;
                    canvas_draw_image(canvas, az->disc, src, dst);
                    src[0] = h, src[2] = h, dst[0] = x0 + pw - h;
                    canvas_draw_image(canvas, az->disc, src, dst);
                    src[0] = h - 1, src[2] = 1, dst[0] = x0 + h, dst[2] = pw - 2 * h;
                    if (dst[2] > 0) canvas_draw_image(canvas, az->disc, src, dst);
                } else
                    canvas_draw_image(canvas, az->disc, src, dst);
            }
        }
    }
    for (pass = 0; pass < 2; ++pass) { /* the others, then the touched one (black) */
        if (pass && !az->rail_on) break;
        widget_prepare_text_style(pass ? az->st_rail_on : az->st_rail, canvas);
        for (j = 0; j < l; ++j) {
            if ((sec[j] == az->rail_i && az->rail_on) != pass) continue;
            if (az->years) { /* the decade's four digits centred in the touch column (SG_RAIL_W): the rows have left it (SG_RAIL_INSET) */
                rect[0] = 0, rect[1] = y0 + j * SG_RAIL_PITCH, rect[2] = SG_RAIL_W, rect[3] = SG_RAIL_PITCH;
                canvas_draw_text_in_rect(canvas, w, az_year_wide(az->rail_label[j], w), rect);
                continue;
            }
            w[0] = az->sec_letter[sec[j]], w[1] = 0;
            k = w[0] >= 'A' && w[0] <= 'Z' ? (int)w[0] - 'A' + 1 : 0;
            rect[0] = SG_RAIL_CX - SG_RAIL_X - SG_RAIL_TEXT_W / 2 + az_rail_dx[k],
            rect[1] = y0 + step * j * SG_RAIL_PITCH, rect[2] = SG_RAIL_TEXT_W, rect[3] = SG_RAIL_PITCH;
            canvas_draw_text_in_rect(canvas, w, 1, rect);
        }
    }
}

/* The disc: SG_RAIL_DISC px, pal_fill() (the accent, Neutral #EEEEEC; made when the page opens) mapped through the palette (Light Neutral flips it dark),
 * the selected letter on it, four corners of radius SG_RAIL_DISC / 2 cut in the alpha (a disc). */
void az_make_disc(az_t *az) {
    unsigned char tab[(SG_RAIL_DISC / 2) * (SG_RAIL_DISC / 2)];
    unsigned *px;
    unsigned x, y, k, r = SG_RAIL_DISC / 2, fill = ui_ink(pal_fill());
    void *b = bitmap_create_ex(SG_RAIL_DISC, SG_RAIL_DISC, SG_RAIL_DISC * 4, BITMAP_RGBA8888);
    if (!b) return;
    px = (unsigned *)bitmap_lock_buffer_for_write(b);
    if (!px || bitmap_get_line_length(b) != SG_RAIL_DISC * 4) {
        if (px) bitmap_unlock_buffer(b);
        bitmap_destroy(b);
        return;
    }
    m1_corner_fill(tab, r);
    for (y = 0; y < SG_RAIL_DISC * SG_RAIL_DISC; ++y) px[y] = fill;
    for (k = 0; k < 4; ++k)
        for (y = 0; y < r; ++y)
            for (x = 0; x < r; ++x) {
                unsigned *p = px + (k & 2 ? 2 * r - 1 - y : y) * 2 * r + (k & 1 ? 2 * r - 1 - x : x);
                *p = (*p & 0xffffff) | (255u - tab[y * r + x]) << 24;
            }
    bitmap_unlock_buffer(b);
    az->disc = b, az->disc_fill = fill;
}

void az_free(az_t *az) {
    if (az->disc) bitmap_destroy(az->disc);
    az->disc = (void *)0, az->disc_fill = 0;
}

/* Titles cut to their label. */

/* The UTF-8 text on label w, cut with an ellipsis to the label's width, measured in its own style (grid_fit's rule: the longest prefix that fits with the
 * ellipsis after it, a binary search). At most SG_NAME_MAX wide chars are looked at. */
int az_fit(void *w, const char *text) { return w ? az_fit_room(w, text, I(w, W_W)) : 0; }

int az_fit_room(void *w, const char *text, int room) {
    unsigned s[SG_NAME_MAX + 1], len = 0, lo, hi, i, o = 0, c;
    char out[4 * SG_NAME_MAX + 1];
    const unsigned *t;
    if (!w) return 0;
    widget_set_text_utf8(w, text);
    t = widget_get_text(w);
    if (!t || m1_text_w(w, t) <= room) return 0;
    while (t[len] && len < SG_NAME_MAX) s[len] = t[len], ++len;
    s[len] = 0;
    lo = 0, hi = len - 1;
    while (lo < hi) {
        unsigned mid = (lo + hi + 1) / 2, k0 = s[mid], k1 = s[mid + 1];
        s[mid] = ELLIPSIS, s[mid + 1] = 0;
        if (m1_text_w(w, s) <= room)
            lo = mid;
        else
            hi = mid - 1;
        s[mid] = k0, s[mid + 1] = k1;
    }
    while (lo && s[lo - 1] == ' ') --lo; /* no space before the ellipsis */
    s[lo] = ELLIPSIS, s[lo + 1] = 0;
    for (i = 0; s[i]; ++i) { /* back to UTF-8 */
        c = s[i];
        o += m1_utf8_put(out + o, c);
    }
    out[o] = 0;
    widget_set_text_utf8(w, out);
    return 1;
}

/* selmode AWTK chrome */
static int sm_can(const m1_sel_t *s, int i) { return !s->can || s->can(s->ctx, i); }
static void sm_count(m1_sel_t *s) {
    unsigned i;
    s->nsel = s->nmark = 0;
    for (i = 0; i < s->count; ++i)
        if (sm_can(s, (int)i)) ++s->nmark;
}

int m1_sel_init(m1_sel_t *s, void *win, void *back, void *title, void *btn_selall, void *bar, void *pill0, void *pill1,
                int (*can)(void *ctx, int i), void *ctx) {
    memset(s, 0, sizeof *s);
    s->back = back, s->title = title, s->btn_selall = btn_selall, s->bar = bar;
    s->pill[0] = pill0, s->pill[1] = pill1;
    s->can = can, s->ctx = ctx;
    return m1_make_marks(win, s->mark);
}

int m1_sel_bind(m1_sel_t *s, unsigned char *bits, unsigned count) {
    if (s->own) free(s->bits);
    s->bits = bits, s->own = 0, s->count = count;
    if (bits) memset(bits, 0, (count + 7) / 8);
    sm_count(s);
    return bits != (unsigned char *)0;
}

void m1_sel_clear(m1_sel_t *s) {
    if (s->bits) memset(s->bits, 0, (s->count + 7) / 8);
    s->nsel = 0;
}

void m1_selall_fit(void *btn) {
    const unsigned *t = widget_get_text(btn);
    int w = (t && *t ? m1_text_w(btn, t) : 0) + 2 * SG_SELALL_PAD;
    widget_move(btn, SG_SELALL_R - w, SG_SELALL_Y);
    widget_resize(btn, w, SG_SELALL_H);
}

void m1_sel_head(m1_sel_t *s) {
    char buf[64];
    int i, any = s->nsel != 0;
    if (!s->on) return;
    if (any) {
        m1_fmt(buf, sizeof buf, TR("%d Selected"), (int)s->nsel);
        widget_set_text_utf8(s->title, buf);
    } else
        widget_set_text_utf8(s->title, TR("Select Items"));
    widget_set_tr_text(s->btn_selall, m1_sel_every(s) ? "Deselect All" : "Select All");
    m1_selall_fit(s->btn_selall);
    for (i = 0; i < 2; ++i)
        if (s->pill[i]) { /* enable picks the disable style (dimmed glyph and label); sensitive drops the taps */
            widget_set_prop_int(s->pill[i], "enable", any);
            widget_set_sensitive(s->pill[i], any);
        }
}

void m1_sel_enter(m1_sel_t *s, int on, int off_end) {
    s->on = on;
    m1_sel_clear(s);
    m1_show(s->btn_selall, on);
    m1_show(s->bar, on);
    grid_icons(s->back, on ? "ah_nav_close" : "ah_nav_back", on ? "ah_nav_close_down" : "ah_nav_back_down");
    grid_title_end(s->title, on ? SG_SELALL_X : off_end);
    m1_sel_head(s);
}

void m1_sel_paint(const m1_sel_t *s, void *canvas, int i, int y, int rh, int w, int mark_x, int view_h) {
    if (!s->on || !s->mark[0] || !sm_can(s, i)) return;
    if (m1_sel_is(s, i)) az_fill_h(canvas, 0, y, y + rh - 1, w, LIST_SEL_FILL, view_h);
    grid_mark_draw(canvas, s->mark[m1_sel_is(s, i)], mark_x, y + (rh - SG_MARK) / 2, view_h);
}

/* NetEase AWTK cards pages: Settings, Quality picker, Cache picker. */
static int ne_cards_win_kind __attribute__((section(".scratch")));
static void *ne_cards_win __attribute__((section(".scratch")));

static void ne_size_text(unsigned long long bytes, char *out, unsigned cap) {
    if (bytes >= (1ull << 30))
        snprintf(out, cap, "%u.%u GB", (unsigned)(bytes >> 30), (unsigned)(((bytes & ((1ull << 30) - 1)) * 10) >> 30));
    else if (bytes >= (1ull << 20))
        snprintf(out, cap, "%u.%u MB", (unsigned)(bytes >> 20), (unsigned)(((bytes & ((1ull << 20) - 1)) * 10) >> 20));
    else if (bytes >= 1024)
        snprintf(out, cap, "%u KB", (unsigned)(bytes >> 10));
    else
        snprintf(out, cap, "%u B", (unsigned)bytes);
}

static void ne_cache_info_refresh(void *win) {
    if (!win) return;
    void *w = widget_lookup(win, "pod_note0_t", 1);
    if (!w) return;
    label_set_line_wrap(w, 1);
    unsigned long long used = ne_cache_total();
    unsigned kb = 0;
    char u[32], f[32], line[160];
    unsigned long long mb = (used + 1048575ull) >> 20;
    snprintf(u, sizeof u, "%u MB", (unsigned)(mb > 0xffffffffull ? 0xffffffffu : mb));
    if (m1_free_kb("/mnt/mmc", &kb))
        ne_size_text((unsigned long long)kb << 10, f, sizeof f);
    else
        snprintf(f, sizeof f, "%s", TR("Storage unavailable"));
    snprintf(line, sizeof line, TR("%s of 8 GB · %s free"), u, f);
    widget_set_text_utf8(w, line);
}

static void ne_neset_refresh(void *win) {
    void *w;
    char buf[64];
    w = widget_lookup(win, "pod_value0", 1);
    if (w) {
        snprintf(buf, sizeof buf, "%s", TR(ne_quality_label(ne_quality_get())));
        widget_set_text_utf8(w, buf);
    }
    w = widget_lookup(win, "pod_value1", 1);
    if (w) {
        snprintf(buf, sizeof buf, "%s", TR(ne_cache_mode_key(ne_cache_mode())));
        widget_set_text_utf8(w, buf);
    }
    ne_cache_info_refresh(win);
}

static int ne_neset_fg(void *ctx, void *e) {
    (void)e;
    if (ctx) ne_neset_refresh(ctx);
    return RET_OK;
}

static int ne_cache_fg(void *ctx, void *e) {
    (void)e;
    ne_cache_info_refresh(ctx);
    return RET_OK;
}

static int ne_cards_destroy(void *ctx, void *e) {
    (void)e;
    if (ctx == ne_cards_win) {
        ne_cards_win = (void *)0;
        ne_cards_win_kind = 0;
    }
    return RET_OK;
}

static int ne_neset_row0(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    ne_cards_open(1);
    return RET_OK;
}

static int ne_neset_row1(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    ne_cards_open(2);
    return RET_OK;
}

static void ne_pick_refresh(void *win, int kind) {
    int i, n = kind == 1 ? 6 : 2, sel;
    char name[16];
    for (i = 0; i < n; ++i) {
        if (kind == 1)
            sel = ne_quality_get() == i;
        else
            sel = ne_cache_mode() == (i == 0 ? 1 : 0);
        snprintf(name, sizeof name, "pod_check%d", i);
        {
            void *w = widget_lookup(win, name, 1);
            if (w) widget_set_visible(w, sel, 0);
        }
    }
}

static int ne_pick_click(void *ctx, void *e) {
    int i = (int)(long)ctx;
    (void)e;
    if (!ne_cards_win) return RET_OK;
    if (ne_cards_win_kind == 1) {
        if (ne_quality_set(i) >= 0) ne_pick_refresh(ne_cards_win, 1);
    } else if (ne_cards_win_kind == 2) {
        if (ne_cache_set(i == 0 ? 1 : 0) >= 0) ne_pick_refresh(ne_cards_win, 2);
    }
    return RET_OK;
}

int ne_cards_open(int kind) {
    static const char *const assets[3] = {"m1plus_neset", "m1plus_netquality", "m1plus_necache"};
    static const char *const roots[3] = {"m1plus_neset_page", "m1plus_netquality_page", "m1plus_necache_page"};
    if (kind < 0 || kind > 2) return -1;
    int i, n = kind == 0 ? 2 : kind == 1 ? 6 : 2;
    void *win = m1_restack_window(roots[kind]);
    if (!win) {
        win = pd_window_open(assets[kind]);
        if (!win) return -1;
        widget_on(win, EVT_DESTROY, ne_cards_destroy, win);
        m1_bind(win, "btn_return", m1_on_back, (void *)0);
        m1_bind(win, "btn_backtoplayer", m1_on_player, (void *)0);
        if (kind == 0) {
            void *r0 = widget_lookup(win, "pod_row0", 1), *r1 = widget_lookup(win, "pod_row1", 1);
            if (r0) widget_on(r0, EVT_CLICK, ne_neset_row0, (void *)0);
            if (r1) widget_on(r1, EVT_CLICK, ne_neset_row1, (void *)0);
            widget_on(win, EVT_WINDOW_TO_FG, ne_neset_fg, win);
        } else {
            char name[16];
            for (i = 0; i < n; ++i) {
                snprintf(name, sizeof name, "pod_row%d", i);
                void *r = widget_lookup(win, name, 1);
                if (r) widget_on(r, EVT_CLICK, ne_pick_click, (void *)(long)i);
            }
            if (kind == 2) widget_on(win, EVT_WINDOW_TO_FG, ne_cache_fg, win);
        }
    }
    ne_cards_win_kind = kind;
    ne_cards_win = win;
    if (kind == 0)
        ne_neset_refresh(win);
    else if (kind == 1)
        ne_pick_refresh(win, kind);
    else {
        ne_pick_refresh(win, kind);
        ne_cache_info_refresh(win);
    }
    return 0;
}
