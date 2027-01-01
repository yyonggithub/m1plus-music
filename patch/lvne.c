/* NetEase Cloud Music browsing drawn by LVGL, stock side (patch/lvne.c, docs/modules/netease.md "Browsing"): the main
 * page, its eight-frame levels, the root account / recommendations / podcasts / My Music entries, API lists through
 * patch/neapi.c, cache/search/download/export state and the shared list menus. patch/lvgl/lvlist.c draws the frames;
 * every API result is taken by the page's work callback on the UI thread and ignored once the page or level is gone. */
#include "offsets.inc"
#include "stock.h"
#include "common.h"
#include "palette.h"
#include "home.h"
#include "i18n.h"
#include "favset.h"
#include "libsrc.h"
#include "upnext.h"
#include "covercache.h"
#include "azlist.h"
#include "fnv.h"
#include "necover.h"
#include "neaudio.h"
#include "nedl.h"
#include "neapi.h"
#include "nelist.h"
#include "neplay.h"
#include "qsave.h"
#include "nelogin.h"
#include "neexport.h"
#include "rowmenu.h"
#include "selmode.h"
#include "keyboard.h"
#include "lupick.h"
#include "lvlists.h"
#include "lvne.h"

#define NE_PAGE_RETRY_MS 30000u
#define NE_LIST_TTL_S 300u
#define NE_LIST_SAVE_MS 5000u
#define NP_MOVE_MAX 2048
#define NP_FRAMES 8
#define NP_ROW_LIKED 0x40
#define NP_PAGE_NEAR 240
#define NP_ART_BAR_Y 54
#define NP_ART_CHIP_H 26
#define NP_ART_BAR_PITCH 28
#define NP_ART_AREA_N 6
#define NP_ART_TYPE_N 4
#define NP_ART_INIT_N 28
#define NP_ART_FILTER_STRIDE 32
#define NP_ART_LEFT 5
#define NP_ART_RIGHT 315
#define NP_ART_CHIP_PAD 12
#define NP_ART_PACK_PAD 4
#define NP_ART_CHIP_GAP 2
enum { NP_SCAT_ARTISTS, NP_SCAT_ALBUMS, NP_SCAT_SONGS, NP_SCAT_PLAYLISTS };
#define NP_SEARCH_CAT_N 4

enum { NP_LIST_PLAYLIST, NP_LIST_ALBUM, NP_LIST_SONG, NP_LIST_N };
enum { NP_VIEW_GRID, NP_VIEW_LIST };
enum { NP_LOOKUP_NONE, NP_LOOKUP_ALBUM, NP_LOOKUP_ARTIST };

enum {
    NP_ROOT,
    NP_REC_L1,
    NP_REC_PLAYLISTS,
    NP_REC_DAILY,
    NP_POD_L1,
    NP_POD_SUB,
    NP_POD_HOT,
    NP_POD_PROGRAMS,
    NP_MY_L1,
    NP_MY_RECENT,
    NP_MY_CREATED,
    NP_MY_SUBSCRIBED,
    NP_MY_ALBUMS,
    NP_PLAYLIST_TRACKS,
    NP_ALBUM_TRACKS,
    NP_CHART_L1,
    NP_CHART_MAIN,
    NP_CHART_OTHER,
    NP_CACHED,
    NP_DOWNLOADS,
    NP_ARTISTS,
    NP_ART_L1,
    NP_ARTIST_SONGS,
    NP_ARTIST_ALBUMS,
    NP_SEARCH_RESULTS,
    NP_CACHED_ALBUMS,
    NP_CACHED_TRACKS,
    NP_MOVE
};

/* The page's own actions start above the shared list's and filter's. */
enum { LVNE_BACK = LVL_FILTER + 1, LVNE_RETRY, LVNE_PLAY, LVNE_SHUFFLE, LVNE_SELECT, LVNE_CANCEL };

enum { NP_PICK_NONE, NP_PICK_SORT, NP_PICK_POPUP, NP_PICK_SHEET, NP_PICK_QUEUE };
enum {
    NP_RM_PLAY = 0,
    NP_RM_REMOVE = 1,
    NP_RM_DL = 2,
    NP_RM_DLCANCEL = 3,
    NP_RM_NEXT = 4,
    NP_RM_AFTER = 5,
};
typedef struct {
    int kind, title_key;
    char id[NE_ID], title[NE_TITLE], query[KB_MAX + 1];
    int scroll;
    int area, type, initial;
    int search_cat;
    int favorites;
    int owned; /* a playlist the signed-in user owns (read-only detail flag) */
    int subscribed, privacy, liked; /* playlist detail metadata/source flags (NP_PLAYLIST_TRACKS) */
    char cache_artist[NE_SUB], cache_album[NE_SUB];
} np_frame_t;

/* NetEase artist filter rows (value keys); the model builds shared filter chips from these. */
static const int np_art_areas[NP_ART_AREA_N] = {-1, 7, 96, 8, 16, 0};
static const char *const np_art_area_keys[NP_ART_AREA_N] = {"All", "Chinese", "Western", "Japanese", "Korean", "Other"};
static const int np_art_types[NP_ART_TYPE_N] = {-1, 1, 2, 3};
static const char *const np_art_type_keys[NP_ART_TYPE_N] = {"All", "Male", "Female", "Group"};
static const int np_art_initials[NP_ART_INIT_N] = {
    -1, 65, 66, 67, 68, 69, 70, 71, 72, 73, 74, 75, 76, 77, 78, 79, 80, 81, 82, 83, 84, 85, 86, 87, 88, 89, 90, 0,
};
static const char *const np_art_init_keys[NP_ART_INIT_N] = {
    "Popular", "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
    "N",       "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z", "#",
};
static const char *const np_search_cat_keys[NP_SEARCH_CAT_N] = {"Artists", "Albums", "Songs", "Playlists"};
static const char *const np_search_cat_slugs[NP_SEARCH_CAT_N] = {"artists", "albums", "songs", "playlists"};

static unsigned np_seq __attribute__((section(".scratch")));
/* Pending actions that must survive the NetEase page being closed and reopened. */
static struct {
    int clear, reset, reset_clear, move_close;
} npx __attribute__((section(".scratch")));

static struct {
    void *win;
    lvl_model m;
    lvs_t art;
    lvl_empty eb;
    lvl_modal md;
    lvl_choice choices[16];
    int pick_kind, menu_row;
    lvu_nav nav[4], selnav;
    lvs_head head;
    lvl_chip chips[NP_ART_AREA_N + NP_ART_TYPE_N + NP_ART_INIT_N];
    lvl_filter_row frows[3];
    const char *seg_labels[NP_SEARCH_CAT_N];
    lvk_cfg kb;
    az_t az;
    int az_ok;
    int view_ready, again, again_dir, again_off;
    int kb_shown, kb_view, woke, saved_kb_shown, saved_off, pills_on;
    unsigned char az_rail[SG_MAX_SEC];
    char saved_kb[KB_MAX + 1];
    int art_n, art_side, art_radius, art_fade;
    char title_buf[NE_TITLE], line_buf[256], notes_buf[512], foot_buf[256], empty_buf[256], modal_count[32];
    char item_title[NE_TITLE], item_sub[NE_SUB], item_desc[NE_SUB], item_pill[64], badge[2][20];
    char full_id[NE_ID];
    int line_loaded, refresh_pending;
    /* the page's state (moved from the AWTK page) */
    int scroll_restore, scroll_restore_on, scroll_req, scroll_req_on;
    m1_sel_t sel;
    int select;
    ne_playlist_info_t detail;
    char detail_pid[NE_ID];
    int detail_fresh, detail_need_pending, cache_detail_flags;
    int lview[NP_LIST_N], lsort[NP_LIST_N], lrev[NP_LIST_N];
    unsigned *order;
    int order_n;
    const char **ord_key, **ord_tkey;
    int ord_field, ord_group, ord_sort, ord_rev;
    ne_rows_t rows;
    np_frame_t stack[NP_FRAMES];
    int depth;
    unsigned gen, req_gen, auth_gen;
    int waiting_kind, loading, account_pending, account_loaded, logged, vip;
    const char *error_key;
    int error_code, account_error;
    int explicit_refresh, refresh_toast;
    char uid[NE_ID], nick[96];
    char fav_id[NE_ID];
    int fav_resolve, fav_prune;
    char search[KB_MAX + 1];
    int search_cat, search_kb_cat, search_kb_changed;
    int qpending;
    unsigned account_gen, account_deadline, wait_deadline;
    int lookup_target, lookup_keep;
    unsigned lookup_gen, lookup_deadline;
    char lookup_title[NE_TITLE];
    int cover_wait;
    int page_offset, page_more, page_loading_more, page_error;
    unsigned page_retry_at, refresh_retry_at, dl_ver, dl_struct_ver;
    int dl_shown;
    int refreshing, cache_stale, cache_first_n, cache_first_more, cache_ok, cache_hit, force_refresh, cache_dirty, dark;
    int visible;
    unsigned cache_dirty_ms;
    char cache_key[NE_LIST_KEY_MAX];
    int cache_sort, cache_count, cache_used, cache_free_kb, cache_stats_ok;
    char cache_line[160], dl_summary[160];
    unsigned likes_ver;
    int dirty;
    int move_seen, move_close, move_bg, move_root;
} np __attribute__((section(".scratch")));

static void np_lookup_cancel(void);
static void np_load(int keep);
static void np_push(int kind, int title_key, const char *title, const char *id);
static void np_push_playlist(const char *title, const char *id, unsigned char flags, int owned_known);
static int np_favorites_prune(void);
static void np_redraw(void);
static int np_request_more(void);
static void np_retry_more(void);
static void np_filter_rows(ne_rows_t *rows, int kind);
static void np_cache_sort_pick(int value);
static void np_search_done(const char *text);
static void np_open_search(void);
static int np_favorites_prune(void);
static int np_on_back(void);
static void np_order_free(void);
static void np_explicit_refresh(void);
static void np_select_enter(int on);
static void np_select_toggle(int row);
static int np_sel_can(void *ctx, int i);
static int np_sel_kind(int kind);
static int np_select_available(int kind);
static void np_sel_sync_actions(void);
static void np_sel_queue(int after);
static void np_queue_toast(int r, int after);
static int np_row_liked(const ne_row_t *row);
static void np_download_all_rows(void);
static void np_dl_toast_add(int added, const ne_row_t *row);
static void np_dl_toggle(const ne_row_t *row);
static void np_bytes_text(unsigned long long bytes, char *out, unsigned cap);
static void np_cache_stats_refresh(void);
static void np_build_downloads_summary(void);
static void np_dl_refresh(void);
static int np_cache_sel_ids(char (**out)[NE_ID]);
static int np_is_cached_page(void);
static void np_move_sync(void);
static void np_move_push(void);
static void np_move_leave(int cancel);
static void np_move_root_sync(int active);
static void np_move_rows_fill(void);
static int np_move_rows_sync(void);
static void np_cached_refresh(void);
static void np_clear_cached_apply(void);
static void np_session_reset(int clear);
static int np_display_n(void);
static void np_detail_clear(void);
static int np_detail_fresh_for(const char *pid);
static void np_detail_take(const char *pid, ne_playlist_info_t *pl);
static int np_detail_flags(const np_frame_t *f);
static int np_is_favorites_page(void);
static void np_build_model(void);
static void np_commit(void);
static int np_off(void);
static void np_item(int item, lvl_item *out);
static const unsigned *np_cover(int item, int *state);
static void np_heading(int s, char out[32]);
static void np_rail_text(int i, char out[8]);
static void np_art_config(int shape, int side, int radius, int fade);
static void np_retry_more(void);
static void np_filter_rows(ne_rows_t *rows, int kind);
static void np_cache_sort_pick(int value);
static int np_mark(int item);
static void lvne_act(int what, int arg);
static void lvne_front(void);

enum { NP_CACHE_SORT_RECENT = 0, NP_CACHE_SORT_PLAYED, NP_CACHE_SORT_AZ, NP_CACHE_SORT_N };

static void np_copy(char *d, unsigned cap, const char *s) {
    unsigned n = 0;
    if (!cap) return;
    if (!s) s = "";
    while (s[n] && n + 1 < cap) d[n] = s[n], ++n;
    d[n] = 0;
}

static int np_is_cache_kind(int k) { return k == NP_CACHED || k == NP_CACHED_ALBUMS || k == NP_CACHED_TRACKS; }
static int np_move_kind(void) { return np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_MOVE; }
static int np_display_n(void) { return np.rows.n; }
static int np_is_track_kind(int k) {
    return k == NP_REC_DAILY || k == NP_POD_PROGRAMS || k == NP_MY_RECENT || k == NP_PLAYLIST_TRACKS ||
           k == NP_ALBUM_TRACKS || k == NP_CACHED_TRACKS || k == NP_DOWNLOADS || k == NP_ARTIST_SONGS ||
           k == NP_SEARCH_RESULTS || k == NP_MOVE;
}
/* The list views that share View & Sort state (docs/superpowers/specs design section 2): playlist lists, album lists and song lists;
 * the Root, search, charts, podcasts, Cached Songs and Downloads levels have no card (-1). */
int np_list_group(int kind) {
    switch (kind) {
    case NP_REC_PLAYLISTS:
    case NP_MY_CREATED:
    case NP_MY_SUBSCRIBED:
        return NP_LIST_PLAYLIST;
    case NP_MY_ALBUMS:
    case NP_ARTIST_ALBUMS:
        return NP_LIST_ALBUM;
    case NP_PLAYLIST_TRACKS:
    case NP_ALBUM_TRACKS:
    case NP_ARTIST_SONGS:
    case NP_REC_DAILY:
        return NP_LIST_SONG;
    default:
        return -1;
    }
}

/* The song/program lists that offer multi-select: cloud playlist/album/artist/daily, recently played,
 * podcast episodes, search Songs, and the three Cached Songs levels. Downloads stays out. */
static int np_sel_kind(int kind) {
    switch (kind) {
    case NP_PLAYLIST_TRACKS:
    case NP_ALBUM_TRACKS:
    case NP_ARTIST_SONGS:
    case NP_REC_DAILY:
    case NP_MY_RECENT:
    case NP_POD_PROGRAMS:
    case NP_CACHED:
    case NP_CACHED_ALBUMS:
    case NP_CACHED_TRACKS:
        return 1;
    case NP_SEARCH_RESULTS:
        return np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].search_cat == NP_SCAT_SONGS;
    default:
        return 0;
    }
}

static int np_select_available(int kind) {
    if (!np_sel_kind(kind) || np.rows.n <= 0) return 0;
    if (kind == NP_PLAYLIST_TRACKS) return 1; /* (cached detail rows stay selectable during a detail refresh/error) */
    return !np.loading && !np.error_key;
}

static void np_view_reset(void) {
    memset(np.lview, 0, sizeof np.lview);
    memset(np.lsort, 0, sizeof np.lsort);
    memset(np.lrev, 0, sizeof np.lrev);
    np.lview[NP_LIST_SONG] = NP_VIEW_LIST;
}
static int np_display_raw(int i) {
    if (!np.order || i < 0 || i >= np.order_n) return i;
    return (int)np.order[i];
}
static void np_order_free(void) {
    free(np.order);
    np.order = (unsigned *)0;
    np.order_n = 0;
}

static int np_is_chart_list_kind(int k) { return k == NP_CHART_MAIN || k == NP_CHART_OTHER; }

static int np_is_api_menu_kind(int k) {
    return k == NP_REC_PLAYLISTS || k == NP_POD_SUB || k == NP_POD_HOT || k == NP_MY_CREATED || k == NP_MY_SUBSCRIBED ||
           k == NP_MY_ALBUMS || k == NP_ARTIST_ALBUMS;
}

static int np_search_songs(int kind) {
    if (kind != NP_SEARCH_RESULTS) return 1;
    return np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].search_cat == NP_SCAT_SONGS;
}

static int np_scope_for(int kind);

static int np_paged_kind(int k) { return ne_scope_paged(np_scope_for(k)); }
static int np_sort_effective(int kind, int group) {
    int s = np.lsort[group];
    return group == NP_LIST_ALBUM && kind == NP_ARTIST_ALBUMS && s == 2 ? 0 : s;
}
static int np_is_grid_kind(int kind) {
    int group = np_list_group(kind);
    return (group == NP_LIST_PLAYLIST || group == NP_LIST_ALBUM) && np.lview[group] == NP_VIEW_GRID;
}
static int np_is_song_row(const ne_row_t *r) { return r && (r->kind == NE_ROW_SONG || r->kind == NE_ROW_PROGRAM); }
static int np_is_favorites_page(void) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_TRACKS) return 0;
    return f->favorites || (f->id[0] && np.fav_id[0] && !strcmp(f->id, np.fav_id));
}
static int np_is_track_row(const ne_row_t *r) { return np_is_song_row(r); }
static void np_az_rebuild(void) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind);
    np.az.count = (unsigned)np_display_n();
    np.az.nsec = np.az.years = np.az.nrail = 0;
    if (group >= 0 && !np_is_grid_kind(kind) && np.rows.n > 0 && np_sort_effective(kind, group) == 1) {
        unsigned char *rank = (unsigned char *)calloc((unsigned)np.rows.n, 1);
        if (rank) {
            int rev = np.lrev[group];
            for (int i = 0; i < np.rows.n; ++i) {
                int raw = np_display_raw(i);
                const char *title = raw >= 0 && raw < np.rows.n ? np.rows.v[raw].title : "";
                int k = az_rank_of(cc_name_initial(title));
                rank[i] = (unsigned char)(rev ? az_flip_rank(k) : k);
            }
            az_sections(&np.az, rank, 1);
            free(rank);
            if (rev) az_flip_letters(&np.az);
            for (int s = 0; s < np.az.nsec && s < SG_MAX_SEC; ++s) np.az_rail[s] = (unsigned char)s;
        }
    }
}
static void np_tiles_drop(void) { lvs_empty(&np.art); }

/* Static menu levels use the shared 24 px row glyphs at x 16; API cover pages keep 40 px tiles at x 8. */
static int np_menu_kind(int kind) {
    return kind == NP_ROOT || kind == NP_REC_L1 || kind == NP_POD_L1 || kind == NP_MY_L1 || kind == NP_CHART_L1 ||
           kind == NP_ART_L1 || kind == NP_CACHED;
}
static int np_off(void) { return np.view_ready ? lvl_off() : 0; }
static void np_redraw(void) { np.dirty = 1; }
/* ---------------------------------------------------------------------------
 * Display order (docs chapters "Browsing"): np.rows stays in API order; np.order maps display positions to raw rows.
 */
enum { NP_KEY_TITLE, NP_KEY_SUB, NP_KEY_ALBUM };

static const char *np_name_field(const void *ctx, unsigned i) {
    const ne_row_t *rows = np.rows.v;
    (void)ctx;
    if (np.ord_field == NP_KEY_SUB) return rows[i].sub;
    if (np.ord_field == NP_KEY_ALBUM) return rows[i].album;
    return rows[i].title;
}
static int np_text_missing(const char *s) {
    const char *k = cc_name_key(s ? s : "");
    return !k || !k[0];
}
static int np_title_tie(unsigned a, unsigned b) {
    const ne_row_t *ra = &np.rows.v[a], *rb = &np.rows.v[b];
    int ma = np_text_missing(ra->title), mb = np_text_missing(rb->title), d;
    if (ma != mb) return ma - mb;
    d = cc_key_cmp(np.ord_tkey[a], np.ord_tkey[b]);
    if (d) return d;
    return a < b ? -1 : a > b;
}
static int np_ord_cmp(unsigned a, unsigned b) {
    const ne_row_t *ra = &np.rows.v[a], *rb = &np.rows.v[b];
    int rev = np.ord_rev, sort = np.ord_sort, d = 0;
    if (np.ord_group == NP_LIST_PLAYLIST) {
        if (sort == 1) {
            int ma = np_text_missing(ra->title), mb = np_text_missing(rb->title);
            if (ma != mb) return ma - mb;
            d = cc_key_cmp(np.ord_key[a], np.ord_key[b]);
            if (d) return rev ? -d : d;
        } else {
            unsigned va = sort == 2 ? ra->track_count : ra->play_count;
            unsigned vb = sort == 2 ? rb->track_count : rb->play_count;
            if (va != vb) {
                d = va < vb ? -1 : 1;
                return rev ? d : -d;
            }
            d = np_title_tie(a, b);
            if (d) return d;
        }
    } else if (np.ord_group == NP_LIST_ALBUM) {
        if (sort == 1) {
            int ma = np_text_missing(ra->title), mb = np_text_missing(rb->title);
            if (ma != mb) return ma - mb;
            d = cc_key_cmp(np.ord_key[a], np.ord_key[b]);
            if (d) return rev ? -d : d;
        } else if (sort == 2) {
            int ma = np_text_missing(ra->sub), mb = np_text_missing(rb->sub);
            if (ma != mb) return ma - mb;
            d = cc_key_cmp(np.ord_key[a], np.ord_key[b]);
            if (d) return rev ? -d : d;
            d = np_title_tie(a, b);
            if (d) return d;
        } else {
            unsigned ya = ra->year, yb = rb->year;
            int ma = ya < 1000 || ya > 2999, mb = yb < 1000 || yb > 2999;
            if (ma != mb) return ma - mb;
            if (!ma && ya != yb) {
                d = ya < yb ? -1 : 1;
                return rev ? d : -d;
            }
            d = np_title_tie(a, b);
            if (d) return d;
        }
    } else if (np.ord_group == NP_LIST_SONG) {
        const char *sa = sort == 2 ? ra->sub : sort == 3 ? ra->album : ra->title;
        const char *sb = sort == 2 ? rb->sub : sort == 3 ? rb->album : rb->title;
        int ma = np_text_missing(sa), mb = np_text_missing(sb);
        if (ma != mb) return ma - mb;
        d = cc_key_cmp(np.ord_key[a], np.ord_key[b]);
        if (d) return rev ? -d : d;
    }
    return a < b ? -1 : a > b;
}

/* Selection follows a stable row key (song id, or a cache group's key) across refresh, prune, sort and paging changes. */
static unsigned long long np_row_key(const ne_row_t *r) {
    unsigned long long h = 1469598103934665603ull;
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    const char *parts[4];
    int np_ = 0;
    if (r->id[0]) {
        parts[np_++] = "i";
        parts[np_++] = r->id;
    } else {
        parts[np_++] = "k";
        parts[np_++] = r->title;
        parts[np_++] = r->album;
        if (np_is_cache_kind(kind) && np.depth >= 0 && np.depth < NP_FRAMES)
            parts[np_++] = np.stack[np.depth].cache_artist;
    }
    (void)kind;
    for (int pi = 0; pi < np_; ++pi) {
        const unsigned char *p = (const unsigned char *)parts[pi];
        while (p && *p) h = (h ^ *p++) * 1099511628211ull;
        h ^= 0xffull;
        h *= 1099511628211ull;
    }
    return h;
}

static int np_sel_snapshot(unsigned long long **out) {
    if (out) *out = (unsigned long long *)0;
    if (!np.select || !np.sel.bits || np.rows.n <= 0) return 0;
    unsigned long long *keys = (unsigned long long *)calloc((unsigned)np.rows.n, sizeof *keys);
    if (!keys) return 0;
    int n = 0;
    for (int i = 0; i < np.rows.n; ++i) {
        if (!m1_sel_is(&np.sel, i)) continue;
        int raw = np_display_raw(i);
        if (raw < 0 || raw >= np.rows.n) continue;
        keys[n++] = np_row_key(&np.rows.v[raw]);
    }
    if (!n) {
        free(keys);
        return 0;
    }
    if (out) *out = keys;
    return n;
}

/* Rebuilds the selection bitmap for the current rows/order, keeping the rows whose key was selected; if every selected
 * row vanished the mode exits safely. Consumes keys. */
static void np_sel_restore(unsigned long long *keys, int n) {
    if (!np.select) {
        if (keys) free(keys);
        return;
    }
    int had = n > 0;
    if (np.rows.n <= 0 || !m1_sel_reset(&np.sel, (unsigned)np.rows.n)) {
        if (keys) free(keys);
        if (had) np_select_enter(0);
        return;
    }
    if (keys && n > 0) {
        unsigned char *used = (unsigned char *)calloc((unsigned)n, 1);
        if (used) {
            for (int i = 0; i < np.rows.n; ++i) {
                if (!np_sel_can((void *)0, i)) continue;
                int raw = np_display_raw(i);
                if (raw < 0 || raw >= np.rows.n) continue;
                unsigned long long k = np_row_key(&np.rows.v[raw]);
                for (int j = 0; j < n; ++j)
                    if (!used[j] && keys[j] == k) {
                        used[j] = 1;
                        m1_sel_toggle(&np.sel, i);
                        break;
                    }
            }
            free(used);
        }
    }
    if (keys) free(keys);
    if (np.select) {
        if (had && np.sel.nsel == 0)
            np_select_enter(0);
        else
            np_sel_sync_actions();
    }
}

static void np_order_sync_ex(int reset_scroll, unsigned long long *keys, int keys_n) {
    int n = np.rows.n, kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind), sort = group >= 0 ? np.lsort[group] : 0;
    int rev = group >= 0 ? np.lrev[group] : 0;
    int total = n;
    if (group == NP_LIST_ALBUM && kind == NP_ARTIST_ALBUMS && sort == 2) sort = 0;
    unsigned *nv = (unsigned *)0;
    const char **key = (const char **)0, **tkey = (const char **)0;
    int changed = 0, ok = 1;
    if (n > 0) {
        nv = (unsigned *)calloc((unsigned)n, sizeof *nv);
        if (!nv)
            ok = 0;
        else
            for (int i = 0; i < n; ++i) nv[i] = (unsigned)i;
    }
    if (nv && n > 0 && group >= 0 && sort > 0) {
        int primary = -1, need_title = 0;
        if (group == NP_LIST_PLAYLIST) {
            if (sort == 1)
                primary = NP_KEY_TITLE;
            else
                need_title = 1;
        } else if (group == NP_LIST_ALBUM) {
            if (sort == 1)
                primary = NP_KEY_TITLE;
            else if (sort == 2)
                primary = NP_KEY_SUB;
            need_title = sort != 1;
        } else if (group == NP_LIST_SONG) {
            primary = sort == 1 ? NP_KEY_TITLE : sort == 2 ? NP_KEY_SUB : sort == 3 ? NP_KEY_ALBUM : -1;
        }
        if (primary >= 0 && ok) {
            np.ord_field = primary;
            key = cc_name_keys((unsigned)n, np_name_field, (const void *)0);
            if (!key) ok = 0;
        }
        if (need_title && ok) {
            np.ord_field = NP_KEY_TITLE;
            tkey = cc_name_keys((unsigned)n, np_name_field, (const void *)0);
            if (!tkey) ok = 0;
        }
        if (ok) {
            np.ord_key = key, np.ord_tkey = tkey;
            np.ord_group = group, np.ord_sort = sort, np.ord_rev = rev;
            cc_heapsort(nv, (unsigned)n, np_ord_cmp);
            np.ord_key = np.ord_tkey = (const char **)0;
        } else {
            free(key);
            free(tkey);
            key = tkey = (const char **)0;
        }
    }
    if (nv) {
        changed = !np.order || np.order_n != total;
        if (!changed)
            for (int i = 0; i < total; ++i)
                if (np.order[i] != nv[i]) {
                    changed = 1;
                    break;
                }
        if (changed) {
            free(np.order);
            np.order = nv;
            np.order_n = total;
        } else
            free(nv);
    } else {
        changed = np.order != (unsigned *)0 || total != 0;
        np_order_free();
    }
    if (changed) {
        np_tiles_drop();
        np.dirty = 1;
    }
    np_az_rebuild();
    if (reset_scroll) {
        np.again = 1;
        np.again_off = 0;
        np.dirty = 1;
    }
    if (np.select) np_sel_restore(keys, keys_n);
}

static void np_order_sync(int reset_scroll) {
    unsigned long long *keys = (unsigned long long *)0;
    int keys_n = np_sel_snapshot(&keys);
    np_order_sync_ex(reset_scroll, keys, keys_n);
}

static int np_likes_step(unsigned now) {
    if (np.logged && np.uid[0]) ne_likes_need_at(np.uid, now);
    int changed = 0;
    unsigned v = ne_likes_gen();
    if (v != np.likes_ver) {
        np.likes_ver = v;
        np.fav_prune = 1;
        changed = 1;
    }
    if (np_is_favorites_page() && (np.fav_prune || changed)) {
        if (ne_likes_ready()) {
            np.fav_prune = 0;
            if (np_favorites_prune()) changed = 1;
        } else
            np.fav_prune = 1;
    }
    if (changed) np.dirty = 1;
    return changed;
}

static void np_clear_rows(void) {
    if (np.rows.v) ne_rows_free(&np.rows);
    memset(&np.rows, 0, sizeof np.rows);
    np_order_free();
    np_tiles_drop();
}

static const char *np_err_key(int code) {
    if (code == NE_NOWIFI) return "No Wi-Fi";
    if (code == NE_NOCLOCK) return "Set the date first";
    if (code == NE_NOCERT) return "Certificates missing";
    if (code == NE_CERT) return "Certificate problem";
    if (code == NE_AUTH) return "Could not sign in";
    if (code == NE_BLOCKED) return "NetEase requested verification. Import a cookie file.";
    return "Can't connect";
}

static void np_clear_error(void) {
    np.error_key = 0;
    np.error_code = 0;
}

static void np_set_error(int code) {
    np.error_code = code;
    np.error_key = np_err_key(code);
}

/* Account failures only belong to pages that cannot work without the uid: root, unresolved Favorites and account
 * playlist lists. Every other level keeps its own state. */
static int np_account_error_scope(void) {
    if (!np.account_error) return 0;
    if (np.depth <= 0) return np.depth == 0 ? 1 : 0;
    if (np.depth >= NP_FRAMES) return 0;
    const np_frame_t *f = &np.stack[np.depth];
    if (f->kind == NP_PLAYLIST_TRACKS && f->favorites && !f->id[0]) return 1;
    if ((f->kind == NP_MY_CREATED || f->kind == NP_MY_SUBSCRIBED) && np.logged && !np.uid[0]) return 1;
    return 0;
}

static void np_stack_full(void) { pod_toast(TR("Page stack is full")); }

static int np_visible_error_code(void) {
    if (np.error_code) return np.error_code;
    if (np_account_error_scope()) return np.account_error;
    return 0;
}

static void np_lookup_cancel(void) {
    if (np.lookup_keep || np.lookup_target == NP_LOOKUP_NONE) return;
    if (np.lookup_gen) ne_api_drop(NE_KIND_LOOKUP, np.lookup_gen);
    np.lookup_target = NP_LOOKUP_NONE;
    np.lookup_gen = 0;
    np.lookup_deadline = 0;
    np.lookup_title[0] = 0;
}

static int np_detail_flags(const np_frame_t *f) {
    if (!f) return 0;
    return (f->liked ? NE_ROW_LIKED : 0) | (f->owned ? NE_ROW_OWNED : 0) | (f->subscribed ? NE_ROW_SUBSCRIBED : 0) |
           (f->privacy ? NE_DETAIL_PRIVATE : 0);
}

static void np_detail_clear(void) {
    ne_playlist_info_free(&np.detail);
    np.detail_pid[0] = 0;
    np.detail_fresh = 0;
    np.detail_need_pending = 0;
}

static int np_detail_fresh_for(const char *pid) {
    return pid && pid[0] && np.detail_fresh && !strcmp(np.detail_pid, pid);
}

/* Moves a detail result's metadata/snapshot into the page state and applies its flags/title to matching playlist frames. */
static void np_detail_take(const char *pid, ne_playlist_info_t *pl) {
    if (!pid || !pid[0] || !pl) return;
    int has_meta = pl->name[0] || pl->owned || pl->subscribed || pl->privacy || pl->liked || pl->description[0] ||
                   pl->tags[0] || pl->nids > 0;
    ne_playlist_info_free(&np.detail);
    np.detail = *pl;
    memset(pl, 0, sizeof *pl);
    np_copy(np.detail_pid, sizeof np.detail_pid, pid);
    np.detail_fresh = has_meta ? 1 : 0;
    if (!has_meta) return;
    int fl = (np.detail.liked ? NE_ROW_LIKED : 0) | (np.detail.owned ? NE_ROW_OWNED : 0) |
             (np.detail.subscribed ? NE_ROW_SUBSCRIBED : 0) | (np.detail.privacy == 10 ? NE_DETAIL_PRIVATE : 0);
    np.cache_detail_flags = fl;
    for (int i = 0; i <= np.depth && i < NP_FRAMES; ++i) {
        np_frame_t *g = &np.stack[i];
        if (g->kind != NP_PLAYLIST_TRACKS || strcmp(g->id, pid)) continue;
        if (g->kind == NP_PLAYLIST_TRACKS && g->favorites) {
            g->owned = 1;
            g->subscribed = 0;
            g->privacy = 0;
            g->liked = 1;
        } else {
            g->owned = np.detail.owned ? 1 : 0;
            g->subscribed = np.detail.subscribed ? 1 : 0;
            g->privacy = np.detail.privacy == 10 ? 1 : 0;
            g->liked = np.detail.liked ? 1 : 0;
        }
        if (np.detail.name[0] && !(g->kind == NP_PLAYLIST_TRACKS && g->favorites)) {
            np_copy(g->title, sizeof g->title, np.detail.name);
            g->title_key = 0;
        }
    }
}

static void np_update_layout(void) { np.dirty = 1; }
static void np_update_status(void) { np.dirty = 1; }
static void np_title_update(void) { np.dirty = 1; }
static void np_card_close(void) {
    if (lvm_up()) lvm_close();
}
static int np_pick_new(int kind) {
    np.pick_kind = kind;
    return LVL_PICK;
}

static void np_card_open(void) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind), n = 0, i, sort;
    static const char *const word[NP_LIST_N][4] = {
        {"Default", "Title", "Tracks", "Plays"},
        {"Default", "Title", "Artist", "Year"},
        {"Default", "Title", "Artist", "Album"},
    };
    if (group < 0 || np.select) return;
    memset(np.choices, 0, sizeof np.choices);
    if (group != NP_LIST_SONG) {
        np.choices[n++] =
            (lvl_choice)LVS_CHOICE("Grid", "pod_ic_vsgrid", 100, 1 + (np.lview[group] == NP_VIEW_GRID), 0);
        np.choices[n++] =
            (lvl_choice)LVS_CHOICE("List", "pod_ic_vslist", 101, 1 + (np.lview[group] == NP_VIEW_LIST), 0);
    }
    sort = np_sort_effective(kind, group);
    for (i = 0; i < 4; ++i) {
        if (group == NP_LIST_ALBUM && kind == NP_ARTIST_ALBUMS && i == 2) continue;
        lvl_choice *c = &np.choices[n++];
        c->label = TR(word[group][i]);
        c->id = (short)i;
        c->tick = (unsigned char)(1 + (i == sort));
        c->hair = (unsigned char)(!i && group != NP_LIST_SONG && n > 2);
        if (i == sort) {
            if (i == 0)
                c->sub = (const char *)0;
            else if (group == NP_LIST_PLAYLIST && i >= 2)
                c->sub = np.lrev[group] ? TR("Fewest First") : TR("Most First");
            else if (group == NP_LIST_ALBUM && i == 3)
                c->sub = np.lrev[group] ? TR("Oldest First") : TR("Newest First");
            else
                c->sub = np.lrev[group] ? TR("Z–A") : TR("A–Z");
        }
    }
    if (np_select_available(kind)) np.choices[n++] = (lvl_choice)LVS_CHOICE("Select", "pod_ic_vsselect", 102, 0, 1);
    np.choices[n++] = (lvl_choice)LVS_CHOICE("Refresh Data", "pod_ic_vsrefresh", 103, 0, 0);
    lvm_card(np.choices, n, np_pick_new(NP_PICK_SORT));
}

static void np_vs_sort_pick(int row) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind), changed = 0;
    if (group < 0 || row < 0 || row >= 4) return;
    if (group == NP_LIST_ALBUM && kind == NP_ARTIST_ALBUMS && row == 2) return;
    if (row == 0) {
        if (np.lsort[group] != 0 || np.lrev[group] != 0) np.lsort[group] = 0, np.lrev[group] = 0, changed = 1;
    } else if (np.lsort[group] == row) {
        np.lrev[group] = !np.lrev[group];
        changed = 1;
    } else {
        np.lsort[group] = row;
        np.lrev[group] = 0;
        changed = 1;
    }
    if (!changed) return;
    np_order_sync(1);
    np.dirty = 1;
}

static void np_view_pick(int view) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind), v;
    if (group < 0 || group == NP_LIST_SONG) return;
    v = view == NP_VIEW_LIST ? NP_VIEW_LIST : NP_VIEW_GRID;
    if (np.lview[group] == v) return;
    np.lview[group] = v;
    np.az.nsec = 0;
    np_tiles_drop();
    np_az_rebuild();
    np.dirty = 1;
}

static int np_sel_can(void *ctx, int i) {
    (void)ctx;
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (!np_sel_kind(kind) || i < 0 || i >= np.rows.n) return 0;
    int raw = np_display_raw(i);
    if (raw < 0 || raw >= np.rows.n) return 0;
    if (np_is_cache_kind(kind)) return kind != NP_CACHED_TRACKS || np_is_song_row(&np.rows.v[raw]);
    return np_is_song_row(&np.rows.v[raw]);
}

static int np_sel_marked(void) {
    int marked = 0, kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (np.select && np.sel.bits)
        for (int i = 0; i < np.rows.n; ++i) {
            if (!m1_sel_is(&np.sel, i) || !np_sel_can((void *)0, i)) continue;
            int raw = np_display_raw(i);
            if (raw >= 0 && raw < np.rows.n) ++marked;
        }
    (void)kind;
    return marked;
}

static void np_sel_sync_actions(void) { np.dirty = 1; }

static void np_select_count_changed(void) {
    if (!np.select) return;
    np.dirty = 1;
}

static void np_select_toggle(int row) {
    if (!np.select || !np.sel.bits) return;
    if (m1_sel_toggle(&np.sel, row)) np_select_count_changed();
}

static int np_on_sel_dl(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (!np.select) return RET_OK;
    int marked = np_sel_marked();
    if (marked <= 0) return RET_OK;
    ne_row_t *q = (ne_row_t *)calloc((unsigned)marked, sizeof *q);
    if (!q) return RET_OK;
    int k = 0, skipped = 0;
    for (int i = 0; i < np.rows.n; ++i)
        if (m1_sel_is(&np.sel, i) && np_sel_can((void *)0, i)) {
            int raw = np_display_raw(i);
            if (raw < 0 || raw >= np.rows.n) continue;
            ne_row_t *row = &np.rows.v[raw];
            if (row->flags & NE_BADGE_TRIAL) {
                ++skipped;
                continue;
            }
            q[k++] = *row;
        }
    if (k > 0) {
        int added = ne_dl_add(q, k);
        np_dl_toast_add(added, k == 1 ? &q[0] : (const ne_row_t *)0);
    }
    if (skipped > 0) {
        if (skipped == 1)
            pod_toast(TR("Skipped 1 song"));
        else {
            char buf[64];
            m1_fmt(buf, sizeof buf, TR("Skipped %d songs"), skipped);
            pod_toast(buf);
        }
    }
    free(q);
    np_dl_refresh();
    if (np.select) np_select_enter(0);
    return RET_OK;
}

static void np_sel_queue(int after) {
    if (!np.select) return;
    int marked = np_sel_marked();
    if (marked <= 0) return;
    ne_row_t *q = (ne_row_t *)calloc((unsigned)marked, sizeof *q);
    if (!q) return;
    int k = 0;
    for (int i = 0; i < np.rows.n; ++i)
        if (m1_sel_is(&np.sel, i) && np_sel_can((void *)0, i)) {
            int raw = np_display_raw(i);
            if (raw >= 0 && raw < np.rows.n) q[k++] = np.rows.v[raw];
        }
    if (k > 0) {
        int qr = ne_queue_add(q, k, after);
        if (qr == NE_QUEUE_PENDING)
            np.qpending = 1;
        else {
            np.qpending = 0;
            np_queue_toast(qr, after);
        }
    }
    free(q);
    if (np.select) np_select_enter(0);
}

static int np_sel_song_ids(char (**out)[NE_ID]) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (np_is_cache_kind(kind)) return np_cache_sel_ids(out);
    char (*ids)[NE_ID] = (char (*)[NE_ID])calloc((unsigned)(np.rows.n > 0 ? np.rows.n : 1), NE_ID);
    if (!ids) return 0;
    int n = 0;
    for (int i = 0; i < np.rows.n; ++i)
        if (m1_sel_is(&np.sel, i) && np_sel_can((void *)0, i)) {
            int raw = np_display_raw(i);
            if (raw < 0 || raw >= np.rows.n || np.rows.v[raw].kind != NE_ROW_SONG) continue;
            np_copy(ids[n], NE_ID, np.rows.v[raw].id);
            if (ids[n][0]) ++n;
        }
    if (!n) {
        free(ids);
        return 0;
    }
    *out = ids;
    return n;
}

static int np_on_sel_move(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (!np.select) return RET_OK;
    char (*ids)[NE_ID] = (char (*)[NE_ID])0;
    int n = np_sel_song_ids(&ids);
    if (n <= 0) return RET_OK;
    const char **ptrs = (const char **)calloc((unsigned)n, sizeof *ptrs);
    if (!ptrs) {
        free(ids);
        return RET_OK;
    }
    for (int i = 0; i < n; ++i) ptrs[i] = ids[i];
    int armed = ne_export_arm(ptrs, n);
    free(ptrs);
    free(ids);
    if (armed <= 0) {
        pod_toast(TR("Try Again"));
        return RET_OK;
    }
    if (lupick_open_move() != 0) {
        ne_export_disarm();
        pod_toast(TR("Try Again"));
    }
    return RET_OK;
}

static void np_sel_bar(int k) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (!np.select) return;
    if (np_is_cache_kind(kind)) {
        np_on_sel_move((void *)0, (void *)0);
        return;
    }
    if (k == 0) {
        np_on_sel_dl((void *)0, (void *)0);
        return;
    }
    if (np_sel_marked() <= 0) return;
    memset(np.choices, 0, sizeof np.choices);
    np.choices[0] = (lvl_choice)LVS_CHOICE("Play Next", "rm_ic_next", NP_RM_NEXT, 0, 0);
    np.choices[1] = (lvl_choice)LVS_CHOICE("Play After", "rm_ic_after", NP_RM_AFTER, 0, 0);
    lvm_sheet(np.choices, 2, np_pick_new(NP_PICK_QUEUE));
}

static void np_select_enter(int on) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (on == np.select) return;
    if (on) {
        np_card_close();
        if (!np_select_available(kind)) return;
        np.sel.can = np_sel_can;
        np.sel.ctx = (void *)0;
        if (!m1_sel_reset(&np.sel, (unsigned)np.rows.n)) return;
        np.select = 1;
        np.again = 1;
        np.again_off = np_off();
        np.dirty = 1;
    } else {
        np.select = 0;
        m1_sel_reset(&np.sel, 0);
        np.again = 1;
        np.again_off = np_off();
        np.dirty = 1;
    }
}

static void np_build_root_rows(void) {
    np_clear_rows();
    int has_dl = ne_dl_count() > 0 ? 1 : 0;
    int has_export = ne_export_active() ? 1 : 0;
    int n = (np.logged ? 7 : 1) + has_dl + has_export;
    np.rows.v = (ne_row_t *)calloc((unsigned)n, sizeof *np.rows.v);
    if (!np.rows.v) return;
    np.rows.n = n;
    ne_row_t *r = np.rows.v;
    if (np.logged) {
        r[0].kind = NE_ROW_PLAYLIST;
        np_copy(r[0].id, sizeof r[0].id, "rec");
        np_copy(r[0].title, sizeof r[0].title, TR("Recommendations"));
        np_copy(r[0].art, sizeof r[0].art, "pod_ic_netease");
        r[1].kind = NE_ROW_PLAYLIST;
        np_copy(r[1].id, sizeof r[1].id, "charts");
        np_copy(r[1].title, sizeof r[1].title, TR("Charts"));
        np_copy(r[1].art, sizeof r[1].art, "pod_ic_lsstats");
        r[2].kind = NE_ROW_PLAYLIST;
        np_copy(r[2].id, sizeof r[2].id, "artist");
        np_copy(r[2].title, sizeof r[2].title, TR("Artists"));
        np_copy(r[2].art, sizeof r[2].art, "pod_ic_artists");
        r[3].kind = NE_ROW_PLAYLIST;
        np_copy(r[3].id, sizeof r[3].id, "search");
        np_copy(r[3].title, sizeof r[3].title, TR("Search"));
        np_copy(r[3].art, sizeof r[3].art, "pod_ic_search");
        r[4].kind = NE_ROW_PLAYLIST;
        np_copy(r[4].id, sizeof r[4].id, "pod");
        np_copy(r[4].title, sizeof r[4].title, TR("Podcasts"));
        np_copy(r[4].art, sizeof r[4].art, "pod_ic_podcasts");
        r[5].kind = NE_ROW_PLAYLIST;
        np_copy(r[5].id, sizeof r[5].id, "my");
        np_copy(r[5].title, sizeof r[5].title, TR("My Music"));
        np_copy(r[5].art, sizeof r[5].art, "pod_ic_fav");
        int at = 6;
        if (has_dl) {
            r[at].kind = NE_ROW_PLAYLIST;
            np_copy(r[at].id, sizeof r[at].id, "downloads");
            np_copy(r[at].title, sizeof r[at].title, TR("Downloads"));
            np_copy(r[at].art, sizeof r[at].art, "pod_ic_songs");
            ++at;
        }
        r[at].kind = NE_ROW_PLAYLIST;
        np_copy(r[at].id, sizeof r[at].id, "cached");
        np_copy(r[at].title, sizeof r[at].title, TR("Cached Songs"));
        np_copy(r[at].art, sizeof r[at].art, "pod_ic_songs");
        ++at;
        if (has_export) {
            r[at].kind = NE_ROW_PLAYLIST;
            np_copy(r[at].id, sizeof r[at].id, "exporting");
            np_copy(r[at].title, sizeof r[at].title, TR("Exporting..."));
            np_copy(r[at].art, sizeof r[at].art, "pod_ic_folders");
        }
    } else {
        int at = 0;
        if (has_dl) {
            r[at].kind = NE_ROW_PLAYLIST;
            np_copy(r[at].id, sizeof r[at].id, "downloads");
            np_copy(r[at].title, sizeof r[at].title, TR("Downloads"));
            np_copy(r[at].art, sizeof r[at].art, "pod_ic_songs");
            ++at;
        }
        r[at].kind = NE_ROW_PLAYLIST;
        np_copy(r[at].id, sizeof r[at].id, "cached");
        np_copy(r[at].title, sizeof r[at].title, TR("Cached Songs"));
        np_copy(r[at].art, sizeof r[at].art, "pod_ic_songs");
        ++at;
        if (has_export) {
            r[at].kind = NE_ROW_PLAYLIST;
            np_copy(r[at].id, sizeof r[at].id, "exporting");
            np_copy(r[at].title, sizeof r[at].title, TR("Exporting..."));
            np_copy(r[at].art, sizeof r[at].art, "pod_ic_folders");
        }
    }
    np.dl_ver = ne_dl_version();
    np.dl_struct_ver = ne_dl_struct_version();
    np.dl_shown = has_dl;
    np.move_root = has_export;
}

typedef struct {
    const char *key, *art, *artist;
    unsigned plays;
    int songs, albums, recent, rank;
} np_cache_group_t;
typedef struct {
    const ne_row_t *r;
    const int *map;
} np_cache_row_ctx_t;
typedef int (*np_cache_cmp_fn)(unsigned, unsigned, const void *);

static unsigned np_str_hash(const char *s) {
    unsigned h = 2166136261u;
    while (*s) h = (h ^ (unsigned char)*s++) * 16777619u;
    return h;
}

static int np_cache_name_cmp(const char *a, const char *b) {
    for (;;) {
        unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
        if (ca != cb) return ca < cb ? -1 : 1;
        if (!ca) return 0;
    }
}

static void np_cache_sift(unsigned *v, int n, int i, np_cache_cmp_fn cmp, const void *ctx) {
    for (;;) {
        int c = 2 * i + 1;
        if (c >= n) break;
        if (c + 1 < n && cmp(v[c], v[c + 1], ctx) < 0) ++c;
        if (cmp(v[i], v[c], ctx) >= 0) break;
        unsigned t = v[i];
        v[i] = v[c];
        v[c] = t;
        i = c;
    }
}

static void np_cache_sort_idx(unsigned *v, int n, np_cache_cmp_fn cmp, const void *ctx) {
    if (n < 2) return;
    for (int i = n / 2 - 1; i >= 0; --i) np_cache_sift(v, n, i, cmp, ctx);
    for (int end = n - 1; end > 0; --end) {
        unsigned t = v[0];
        v[0] = v[end];
        v[end] = t;
        np_cache_sift(v, end, 0, cmp, ctx);
    }
}

static int np_cache_grp_cmp(unsigned a, unsigned b, const void *ctx) {
    const np_cache_group_t *g = (const np_cache_group_t *)ctx;
    if (np.cache_sort == NP_CACHE_SORT_AZ) {
        int ea = !g[a].key[0], eb = !g[b].key[0];
        if (ea != eb) return ea ? 1 : -1;
        if (!ea) {
            int c = np_cache_name_cmp(g[a].key, g[b].key);
            if (c) return c;
        }
    } else if (np.cache_sort == NP_CACHE_SORT_PLAYED) {
        if (g[a].plays != g[b].plays) return g[a].plays > g[b].plays ? -1 : 1;
    }
    if (g[a].recent != g[b].recent) return g[a].recent < g[b].recent ? -1 : 1;
    return a < b ? -1 : a > b ? 1 : 0;
}

static int np_cache_row_cmp(unsigned a, unsigned b, const void *ctx) {
    const np_cache_row_ctx_t *c = (const np_cache_row_ctx_t *)ctx;
    const ne_row_t *ra = &c->r[c->map[a]], *rb = &c->r[c->map[b]];
    if (np.cache_sort == NP_CACHE_SORT_PLAYED && ra->play_count != rb->play_count)
        return ra->play_count > rb->play_count ? -1 : 1;
    if (np.cache_sort == NP_CACHE_SORT_AZ) {
        int z = np_cache_name_cmp(ra->title, rb->title);
        if (z) return z;
    }
    return c->map[a] < c->map[b] ? -1 : c->map[a] > c->map[b] ? 1 : 0;
}

static int np_cache_make_groups(const ne_rows_t *all, int kind, const char *artist, np_cache_group_t *g, int maxg) {
    int ng = 0, seen_n = 0;
    int *seen_g = (int *)0;
    const char **seen_a = (const char **)0;
    int *gmap = (int *)calloc(4096, sizeof *gmap);
    int *smap = (int *)0;
    if (!gmap) return 0;
    if (kind == NP_CACHED) {
        seen_g = (int *)calloc((unsigned)all->n, sizeof *seen_g);
        seen_a = (const char **)calloc((unsigned)all->n, sizeof *seen_a);
        smap = (int *)calloc(4096, sizeof *smap);
        if (!seen_g || !seen_a || !smap) {
            if (seen_g) free(seen_g);
            if (seen_a) free(seen_a);
            if (smap) free(smap);
            free(gmap);
            return 0;
        }
    }
    for (int i = 0; i < all->n; ++i) {
        const ne_row_t *r = &all->v[i];
        const char *ar = r->sub[0] ? r->sub : "";
        if (kind == NP_CACHED_ALBUMS && (!artist || strcmp(ar, artist))) continue;
        const char *key = kind == NP_CACHED ? ar : (r->album[0] ? r->album : "");
        unsigned h = np_str_hash(key) & 4095u;
        int gi = -1;
        while (gmap[h]) {
            int k = gmap[h] - 1;
            if (strcmp(g[k].key, key) == 0) {
                gi = k;
                break;
            }
            h = (h + 1) & 4095u;
        }
        if (gi < 0) {
            if (ng >= maxg) continue;
            gi = ng++;
            memset(&g[gi], 0, sizeof g[gi]);
            g[gi].key = key;
            g[gi].recent = i;
            g[gi].art = r->art;
            gmap[h] = gi + 1;
        }
        if (!g[gi].art[0] && r->art[0]) g[gi].art = r->art;
        g[gi].songs++;
        if (g[gi].plays > 0xffffffffu - r->play_count)
            g[gi].plays = 0xffffffffu;
        else
            g[gi].plays += r->play_count;
        if (kind == NP_CACHED) {
            const char *al = r->album[0] ? r->album : "";
            unsigned sh = (np_str_hash(al) ^ ((unsigned)gi * 2654435761u)) & 4095u;
            int dup = 0;
            while (smap[sh]) {
                int k = smap[sh] - 1;
                if (seen_g[k] == gi && strcmp(seen_a[k], al) == 0) {
                    dup = 1;
                    break;
                }
                sh = (sh + 1) & 4095u;
            }
            if (!dup && seen_n < all->n) {
                seen_g[seen_n] = gi;
                seen_a[seen_n] = al;
                smap[sh] = seen_n + 1;
                ++seen_n;
                g[gi].albums++;
            }
        }
    }
    free(gmap);
    if (smap) free(smap);
    if (seen_g) free(seen_g);
    if (seen_a) free(seen_a);
    return ng;
}

static void np_cache_sort_groups(const np_cache_group_t *g, int ng, unsigned *order) {
    for (int i = 0; i < ng; ++i) order[i] = (unsigned)i;
    np_cache_sort_idx(order, ng, np_cache_grp_cmp, g);
}

static void np_cache_stats_refresh(void) {
    np.cache_used = ne_cache_total();
    unsigned kb = 0;
    np.cache_stats_ok = m1_free_kb("/mnt/mmc", &kb);
    np.cache_free_kb = np.cache_stats_ok ? (int)(kb > 0x7fffffffu ? 0x7fffffffu : kb) : 0;
    char used[32], freeb[32];
    unsigned long long mb = (np.cache_used + 1048575ull) >> 20;
    snprintf(used, sizeof used, "%u MB", (unsigned)(mb > 0xffffffffull ? 0xffffffffu : mb));
    if (np.cache_stats_ok)
        np_bytes_text((unsigned long long)kb << 10, freeb, sizeof freeb);
    else
        snprintf(freeb, sizeof freeb, "%s", TR("Storage unavailable"));
    snprintf(np.cache_line, sizeof np.cache_line, TR("%s of 8 GB · %s free"), used, freeb);
}

static void np_cache_count_sub(char *out, unsigned cap, int albums, int songs, int with_albums) {
    if (!out || !cap) return;
    char a[64], s[64];
    a[0] = 0;
    if (with_albums) m1_fmt(a, sizeof a, TR(albums == 1 ? "%d Album" : "%d Albums"), albums);
    m1_fmt(s, sizeof s, TR(songs == 1 ? "%d song" : "%d songs"), songs);
    if (with_albums)
        snprintf(out, cap, "%s · %s", a, s);
    else
        np_copy(out, cap, s);
}

static int np_cache_match(const ne_row_t *r, const char *artist, const char *album) {
    const char *ar = r->sub[0] ? r->sub : "";
    const char *al = r->album[0] ? r->album : "";
    return (!artist || strcmp(ar, artist) == 0) && (!album || strcmp(al, album) == 0);
}

static void np_cache_collect_songs(const ne_rows_t *all, const char *artist, const char *album, ne_row_t *dst,
                                   int *pos) {
    int n = 0;
    for (int i = 0; i < all->n; ++i)
        if (np_cache_match(&all->v[i], artist, album)) ++n;
    if (n <= 0) return;
    int *map = (int *)calloc((unsigned)n, sizeof *map);
    unsigned *ord = (unsigned *)calloc((unsigned)n, sizeof *ord);
    if (!map || !ord) {
        if (map) free(map);
        if (ord) free(ord);
        return;
    }
    int k = 0;
    for (int i = 0; i < all->n; ++i)
        if (np_cache_match(&all->v[i], artist, album)) {
            map[k] = i;
            ord[k] = (unsigned)k;
            ++k;
        }
    np_cache_row_ctx_t ctx = {all->v, map};
    np_cache_sort_idx(ord, n, np_cache_row_cmp, &ctx);
    for (k = 0; k < n; ++k) dst[(*pos)++] = all->v[map[ord[k]]];
    free(map);
    free(ord);
}

static void np_cache_ids_add(char (*ids)[NE_ID], int *n, int max, const char *id) {
    if (!ids || !id || !id[0] || *n >= max) return;
    for (int i = 0; i < *n; ++i)
        if (!strcmp(ids[i], id)) return;
    np_copy(ids[*n], NE_ID, id);
    ++*n;
}

/* Expand the marked Cached Songs rows into song ids: group rows cover every cached song of the artist/album in the
 * current sort, tracks keep their display order; duplicates are dropped preserving order and the result is capped at 2048. */
static int np_cache_sel_ids(char (**out)[NE_ID]) {
    if (!out || np.depth < 0 || np.depth >= NP_FRAMES || !np.sel.bits) return 0;
    int kind = np.stack[np.depth].kind;
    if (!np_is_cache_kind(kind)) return 0;
    if (kind == NP_CACHED_TRACKS) {
        int cap = np.rows.n < NP_MOVE_MAX ? np.rows.n : NP_MOVE_MAX;
        if (cap <= 0) return 0;
        char (*ids)[NE_ID] = (char (*)[NE_ID])calloc((unsigned)cap, NE_ID);
        if (!ids) return 0;
        int n = 0;
        for (int i = 0; i < np.rows.n && n < cap; ++i) {
            if (!m1_sel_is(&np.sel, i) || !np_sel_can((void *)0, i)) continue;
            int raw = np_display_raw(i);
            if (raw < 0 || raw >= np.rows.n || !np_is_song_row(&np.rows.v[raw])) continue;
            np_cache_ids_add(ids, &n, cap, np.rows.v[raw].id);
        }
        if (!n) {
            free(ids);
            return 0;
        }
        *out = ids;
        return n;
    }
    if (kind != NP_CACHED && kind != NP_CACHED_ALBUMS) return 0;
    ne_rows_t all;
    memset(&all, 0, sizeof all);
    if (ne_cache_rows(&all) <= 0 || all.n <= 0) {
        if (all.v) ne_rows_free(&all);
        return 0;
    }
    int cap = all.n < NP_MOVE_MAX ? all.n : NP_MOVE_MAX;
    char (*ids)[NE_ID] = (char (*)[NE_ID])calloc((unsigned)cap, NE_ID);
    ne_row_t *songs = (ne_row_t *)calloc((unsigned)all.n, sizeof *songs);
    if (!ids || !songs) {
        free(ids);
        free(songs);
        ne_rows_free(&all);
        return 0;
    }
    int n = 0;
    np_cache_group_t *albums = (np_cache_group_t *)0;
    unsigned *aord = (unsigned *)0;
    if (kind == NP_CACHED) {
        albums = (np_cache_group_t *)calloc((unsigned)all.n, sizeof *albums);
        aord = (unsigned *)calloc((unsigned)all.n, sizeof *aord);
        if (!albums || !aord) {
            free(albums);
            free(aord);
            free(songs);
            free(ids);
            ne_rows_free(&all);
            return 0;
        }
    }
    for (int i = 0; i < np.rows.n && n < cap; ++i) {
        if (!m1_sel_is(&np.sel, i) || !np_sel_can((void *)0, i)) continue;
        int raw = np_display_raw(i);
        if (raw < 0 || raw >= np.rows.n) continue;
        if (kind == NP_CACHED) {
            const char *artist = np.rows.v[raw].album;
            int ang = np_cache_make_groups(&all, NP_CACHED_ALBUMS, artist, albums, all.n);
            np_cache_sort_groups(albums, ang, aord);
            for (int a = 0; a < ang && n < cap; ++a) {
                int pos = 0;
                np_cache_collect_songs(&all, artist, albums[aord[a]].key, songs, &pos);
                for (int k = 0; k < pos && n < cap; ++k) np_cache_ids_add(ids, &n, cap, songs[k].id);
            }
        } else {
            int pos = 0;
            np_cache_collect_songs(&all, np.stack[np.depth].cache_artist, np.rows.v[raw].album, songs, &pos);
            for (int k = 0; k < pos && n < cap; ++k) np_cache_ids_add(ids, &n, cap, songs[k].id);
        }
    }
    free(albums);
    free(aord);
    free(songs);
    ne_rows_free(&all);
    if (!n) {
        free(ids);
        return 0;
    }
    *out = ids;
    return n;
}

typedef struct {
    const ne_row_t *r;
    const int *rank;
} np_qrow_ctx_t;

static int np_qrow_cmp(unsigned a, unsigned b, const void *ctx) {
    const np_qrow_ctx_t *c = (const np_qrow_ctx_t *)ctx;
    if (c->rank[a] != c->rank[b]) return c->rank[a] < c->rank[b] ? -1 : 1;
    const ne_row_t *ra = &c->r[a], *rb = &c->r[b];
    if (np.cache_sort == NP_CACHE_SORT_PLAYED && ra->play_count != rb->play_count)
        return ra->play_count > rb->play_count ? -1 : 1;
    if (np.cache_sort == NP_CACHE_SORT_AZ) {
        int z = np_cache_name_cmp(ra->title, rb->title);
        if (z) return z;
    }
    return a < b ? -1 : a > b ? 1 : 0;
}

static int np_album_cmp(unsigned a, unsigned b, const void *ctx) {
    const np_cache_group_t *g = (const np_cache_group_t *)ctx;
    if (g[a].rank != g[b].rank) return g[a].rank < g[b].rank ? -1 : 1;
    return np_cache_grp_cmp(a, b, ctx);
}

static unsigned np_pair_hash(const char *a, const char *b) { return (np_str_hash(a) * 16777619u) ^ np_str_hash(b); }

static int np_cache_build_queue(ne_rows_t *out) {
    if (!out) return 0;
    memset(out, 0, sizeof *out);
    if (np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    int kind = np.stack[np.depth].kind;
    if (!np_is_cache_kind(kind) || np.rows.n <= 0) return 0;
    if (kind == NP_CACHED_TRACKS) {
        out->v = (ne_row_t *)calloc((unsigned)np.rows.n, sizeof *out->v);
        if (!out->v) return 0;
        for (int i = 0; i < np.rows.n; ++i) out->v[i] = np.rows.v[i];
        out->n = np.rows.n;
        return out->n;
    }
    ne_rows_t all;
    memset(&all, 0, sizeof all);
    ne_cache_rows(&all);
    if (all.n <= 0) {
        if (all.v) ne_rows_free(&all);
        return 0;
    }
    out->v = (ne_row_t *)calloc((unsigned)all.n, sizeof *out->v);
    if (!out->v) {
        ne_rows_free(&all);
        return 0;
    }
    int pos = 0;
    np_frame_t *f = &np.stack[np.depth];
    np_cache_group_t *albums = (np_cache_group_t *)calloc((unsigned)all.n, sizeof *albums);
    unsigned *aord = (unsigned *)calloc((unsigned)all.n, sizeof *aord);
    int *row_album = (int *)calloc((unsigned)all.n, sizeof *row_album);
    int *row_rank = (int *)calloc((unsigned)all.n, sizeof *row_rank);
    unsigned *ridx = (unsigned *)calloc((unsigned)all.n, sizeof *ridx);
    int *amap = (int *)calloc(4096, sizeof *amap);
    if (!albums || !aord || !row_album || !row_rank || !ridx || !amap) goto done;
    int nrows = 0;
    if (kind == NP_CACHED) {
        np_cache_group_t *ag = (np_cache_group_t *)calloc((unsigned)all.n, sizeof *ag);
        unsigned *ord = (unsigned *)calloc((unsigned)all.n, sizeof *ord);
        int *arank = (int *)calloc(4096, sizeof *arank);
        if (!ag || !ord || !arank) {
            if (ag) free(ag);
            if (ord) free(ord);
            if (arank) free(arank);
            goto done;
        }
        int ng = np_cache_make_groups(&all, NP_CACHED, (const char *)0, ag, all.n);
        np_cache_sort_groups(ag, ng, ord);
        for (int k = 0; k < ng; ++k) {
            const char *key = ag[ord[k]].key;
            unsigned h = np_str_hash(key) & 4095u;
            while (arank[h]) h = (h + 1) & 4095u;
            arank[h] = k + 1;
        }
        int na = 0;
        for (int i = 0; i < all.n; ++i) {
            const ne_row_t *r = &all.v[i];
            const char *ar = r->sub[0] ? r->sub : "";
            const char *al = r->album[0] ? r->album : "";
            unsigned ah = np_str_hash(ar) & 4095u;
            int rank = ng;
            while (arank[ah]) {
                int k = arank[ah] - 1;
                if (strcmp(ag[ord[k]].key, ar) == 0) {
                    rank = k;
                    break;
                }
                ah = (ah + 1) & 4095u;
            }
            unsigned ph = np_pair_hash(ar, al) & 4095u;
            int gi = -1;
            while (amap[ph]) {
                int k = amap[ph] - 1;
                if (strcmp(albums[k].artist, ar) == 0 && strcmp(albums[k].key, al) == 0) {
                    gi = k;
                    break;
                }
                ph = (ph + 1) & 4095u;
            }
            if (gi < 0) {
                if (na >= all.n) continue;
                gi = na++;
                memset(&albums[gi], 0, sizeof albums[gi]);
                albums[gi].key = al;
                albums[gi].artist = ar;
                albums[gi].recent = i;
                albums[gi].art = r->art;
                albums[gi].rank = rank;
                amap[ph] = gi + 1;
            }
            if (!albums[gi].art[0] && r->art[0]) albums[gi].art = r->art;
            albums[gi].songs++;
            if (albums[gi].plays > 0xffffffffu - r->play_count)
                albums[gi].plays = 0xffffffffu;
            else
                albums[gi].plays += r->play_count;
            row_album[i] = gi;
        }
        for (int k = 0; k < na; ++k) aord[k] = (unsigned)k;
        np_cache_sort_idx(aord, na, np_album_cmp, albums);
        int *album_rank = (int *)calloc((unsigned)na, sizeof *album_rank);
        if (!album_rank) {
            free(ag);
            free(ord);
            free(arank);
            goto done;
        }
        for (int k = 0; k < na; ++k) album_rank[aord[k]] = k;
        for (int i = 0; i < all.n; ++i) {
            row_rank[i] = row_album[i] >= 0 ? album_rank[row_album[i]] : na;
            ridx[i] = (unsigned)i;
        }
        nrows = all.n;
        free(album_rank);
        free(ag);
        free(ord);
        free(arank);
    } else {
        int ang = np_cache_make_groups(&all, NP_CACHED_ALBUMS, f->cache_artist, albums, all.n);
        np_cache_sort_groups(albums, ang, aord);
        for (int k = 0; k < ang; ++k) {
            const char *key = albums[aord[k]].key;
            unsigned h = np_str_hash(key) & 4095u;
            while (amap[h]) h = (h + 1) & 4095u;
            amap[h] = k + 1;
        }
        for (int i = 0; i < all.n; ++i) {
            const ne_row_t *r = &all.v[i];
            const char *ar = r->sub[0] ? r->sub : "";
            if (strcmp(ar, f->cache_artist)) continue;
            const char *al = r->album[0] ? r->album : "";
            unsigned h = np_str_hash(al) & 4095u;
            int rank = -1;
            while (amap[h]) {
                int k = amap[h] - 1;
                if (strcmp(albums[aord[k]].key, al) == 0) {
                    rank = k;
                    break;
                }
                h = (h + 1) & 4095u;
            }
            if (rank < 0) continue;
            row_rank[i] = rank;
            ridx[nrows++] = (unsigned)i;
        }
    }
    if (nrows > 1) {
        np_qrow_ctx_t ctx = {all.v, row_rank};
        np_cache_sort_idx(ridx, nrows, np_qrow_cmp, &ctx);
    }
    for (int k = 0; k < nrows; ++k) out->v[pos++] = all.v[ridx[k]];
done:
    if (albums) free(albums);
    if (aord) free(aord);
    if (row_album) free(row_album);
    if (row_rank) free(row_rank);
    if (ridx) free(ridx);
    if (amap) free(amap);
    ne_rows_free(&all);
    out->n = pos;
    return pos;
}

static void np_build_cached_rows(void) {
    np_clear_rows();
    np.cache_count = 0;
    np_cache_stats_refresh();
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    int kind = np.stack[np.depth].kind;
    ne_rows_t all;
    memset(&all, 0, sizeof all);
    ne_cache_rows(&all);
    np.cache_count = all.n;
    if (all.n <= 0) {
        if (all.v) ne_rows_free(&all);
        return;
    }
    np_frame_t *f = &np.stack[np.depth];
    if (kind == NP_CACHED_TRACKS) {
        int n = 0;
        for (int i = 0; i < all.n; ++i)
            if (np_cache_match(&all.v[i], f->cache_artist, f->cache_album)) ++n;
        if (n > 0) {
            np.rows.v = (ne_row_t *)calloc((unsigned)n, sizeof *np.rows.v);
            if (np.rows.v) {
                int pos = 0;
                np_cache_collect_songs(&all, f->cache_artist, f->cache_album, np.rows.v, &pos);
                np.rows.n = pos;
            }
        }
    } else {
        np_cache_group_t *g = (np_cache_group_t *)calloc((unsigned)all.n, sizeof *g);
        unsigned *ord = (unsigned *)calloc((unsigned)all.n, sizeof *ord);
        if (g && ord) {
            int ng = np_cache_make_groups(&all, kind, f->cache_artist, g, all.n);
            np_cache_sort_groups(g, ng, ord);
            if (ng > 0) {
                np.rows.v = (ne_row_t *)calloc((unsigned)ng, sizeof *np.rows.v);
                if (np.rows.v) {
                    np.rows.n = ng;
                    for (int k = 0; k < ng; ++k) {
                        const np_cache_group_t *gr = &g[ord[k]];
                        ne_row_t *r = &np.rows.v[k];
                        memset(r, 0, sizeof *r);
                        r->kind = NE_ROW_PLAYLIST;
                        np_copy(r->title, sizeof r->title, gr->key[0] ? gr->key : TR("Unknown"));
                        np_copy(r->album, sizeof r->album, gr->key);
                        if (kind == NP_CACHED) {
                            np_cache_count_sub(r->sub, sizeof r->sub, gr->albums, gr->songs, 1);
                            np_copy(r->art, sizeof r->art, "pod_ic_artists");
                        } else {
                            np_cache_count_sub(r->sub, sizeof r->sub, 0, gr->songs, 0);
                            if (gr->art[0]) np_copy(r->art, sizeof r->art, gr->art);
                        }
                        r->play_count = gr->plays;
                    }
                }
            }
        }
        if (g) free(g);
        if (ord) free(ord);
    }
    if (all.v) ne_rows_free(&all);
}

static void np_build_downloads_rows(void) {
    np_clear_rows();
    ne_dl_rows(&np.rows);
    np.dl_ver = ne_dl_version();
    np.dl_struct_ver = ne_dl_struct_version();
    np_build_downloads_summary();
}

static void np_build_l1_rows(int kind) {
    np_clear_rows();
    int n = kind == NP_REC_L1 || kind == NP_POD_L1 || kind == NP_CHART_L1 || kind == NP_ART_L1 ? 2 : 5;
    np.rows.v = (ne_row_t *)calloc((unsigned)n, sizeof *np.rows.v);
    if (!np.rows.v) return;
    np.rows.n = n;
    ne_row_t *r = np.rows.v;
    if (kind == NP_ART_L1) {
        np_copy(r[0].id, sizeof r[0].id, "art_songs");
        np_copy(r[0].title, sizeof r[0].title, TR("Hot Songs"));
        np_copy(r[0].art, sizeof r[0].art, "pod_ic_songs");
        np_copy(r[1].id, sizeof r[1].id, "art_albums");
        np_copy(r[1].title, sizeof r[1].title, TR("Albums"));
        np_copy(r[1].art, sizeof r[1].art, "pod_ic_albums");
    } else if (kind == NP_REC_L1) {
        np_copy(r[0].id, sizeof r[0].id, "rec_pl");
        np_copy(r[0].title, sizeof r[0].title, TR("Recommended Playlists"));
        np_copy(r[0].art, sizeof r[0].art, "pod_ic_playlists");
        np_copy(r[1].id, sizeof r[1].id, "rec_daily");
        np_copy(r[1].title, sizeof r[1].title, TR("Daily Recommendations"));
        np_copy(r[1].art, sizeof r[1].art, "pod_ic_recentadd");
    } else if (kind == NP_POD_L1) {
        np_copy(r[0].id, sizeof r[0].id, "pod_sub");
        np_copy(r[0].title, sizeof r[0].title, TR("My Subscriptions"));
        np_copy(r[0].art, sizeof r[0].art, "pod_ic_podcasts");
        np_copy(r[1].id, sizeof r[1].id, "pod_hot");
        np_copy(r[1].title, sizeof r[1].title, TR("Discover Podcasts"));
        np_copy(r[1].art, sizeof r[1].art, "pod_ic_rd_browser");
    } else if (kind == NP_CHART_L1) {
        np_copy(r[0].id, sizeof r[0].id, "chart_main");
        np_copy(r[0].title, sizeof r[0].title, TR("Official Charts"));
        np_copy(r[0].art, sizeof r[0].art, "pod_ic_lsstats");
        np_copy(r[1].id, sizeof r[1].id, "chart_other");
        np_copy(r[1].title, sizeof r[1].title, TR("Other Charts"));
        np_copy(r[1].art, sizeof r[1].art, "pod_ic_playlists");
    } else {
        np_copy(r[0].id, sizeof r[0].id, "my_fav");
        np_copy(r[0].title, sizeof r[0].title, TR("Favorites"));
        np_copy(r[0].art, sizeof r[0].art, "pod_ic_fav");
        np_copy(r[1].id, sizeof r[1].id, "my_recent");
        np_copy(r[1].title, sizeof r[1].title, TR("Recently Played"));
        np_copy(r[1].art, sizeof r[1].art, "pod_ic_recent");
        np_copy(r[2].id, sizeof r[2].id, "my_created");
        np_copy(r[2].title, sizeof r[2].title, TR("Created Playlists"));
        np_copy(r[2].art, sizeof r[2].art, "pod_ic_playlists");
        np_copy(r[3].id, sizeof r[3].id, "my_sub");
        np_copy(r[3].title, sizeof r[3].title, TR("Subscribed Playlists"));
        np_copy(r[3].art, sizeof r[3].art, "pod_ic_fav");
        np_copy(r[4].id, sizeof r[4].id, "my_albums");
        np_copy(r[4].title, sizeof r[4].title, TR("Albums"));
        np_copy(r[4].art, sizeof r[4].art, "pod_ic_albums");
    }
    for (int i = 0; i < n; ++i) r[i].kind = NE_ROW_PLAYLIST;
}

static int np_search_scope(int cat) {
    switch (cat) {
    case NP_SCAT_ARTISTS:
        return NE_SCOPE_SEARCH_ARTISTS;
    case NP_SCAT_ALBUMS:
        return NE_SCOPE_SEARCH_ALBUMS;
    case NP_SCAT_PLAYLISTS:
        return NE_SCOPE_SEARCH_PLAYLISTS;
    default:
        return NE_SCOPE_SEARCH;
    }
}

static int np_scope_for(int kind) {
    switch (kind) {
    case NP_REC_PLAYLISTS:
        return NE_SCOPE_PERSONALIZED;
    case NP_REC_DAILY:
        return NE_SCOPE_RECOMMEND;
    case NP_POD_SUB:
        return NE_SCOPE_DJ_SUB;
    case NP_POD_HOT:
        return NE_SCOPE_DJ_HOT;
    case NP_POD_PROGRAMS:
        return NE_SCOPE_DJ_PROGRAMS;
    case NP_MY_RECENT:
        return NE_SCOPE_RECENT;
    case NP_MY_CREATED:
    case NP_MY_SUBSCRIBED:
        return NE_SCOPE_PLAYLISTS;
    case NP_MY_ALBUMS:
        return NE_SCOPE_ALBUMS;
    case NP_PLAYLIST_TRACKS:
        return NE_SCOPE_PLAYLIST_TRACKS;
    case NP_ALBUM_TRACKS:
        return NE_SCOPE_ALBUM_TRACKS;
    case NP_CHART_MAIN:
    case NP_CHART_OTHER:
        return NE_SCOPE_TOPLIST;
    case NP_ARTISTS:
        return NE_SCOPE_ARTISTS;
    case NP_ARTIST_SONGS:
        return NE_SCOPE_ARTIST_SONGS;
    case NP_ARTIST_ALBUMS:
        return NE_SCOPE_ARTIST_ALBUMS;
    case NP_SEARCH_RESULTS:
        return NE_SCOPE_SEARCH;
    }
    return 0;
}

static int np_scope_for_frame(const np_frame_t *f) {
    if (!f) return 0;
    if (f->kind == NP_SEARCH_RESULTS) return np_search_scope(f->search_cat);
    return np_scope_for(f->kind);
}

static const char *np_frame_id(const np_frame_t *f) {
    if (!f) return (const char *)0;
    if (f->kind == NP_PLAYLIST_TRACKS || f->kind == NP_ALBUM_TRACKS || f->kind == NP_POD_PROGRAMS ||
        f->kind == NP_ARTIST_SONGS || f->kind == NP_ARTIST_ALBUMS)
        return f->id;
    if (f->kind == NP_SEARCH_RESULTS) return f->query;
    if (f->kind == NP_MY_CREATED || f->kind == NP_MY_SUBSCRIBED) return np.uid[0] ? np.uid : (const char *)0;
    return (const char *)0;
}

static void np_request_account(void) {
    np.waiting_kind = NE_KIND_ACCOUNT;
    np.req_gen = np.gen;
    np.account_gen = np.gen;
    np.account_pending = 1;
    np.account_error = 0;
    np.account_deadline = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
    int r = ne_api_account(np.gen);
    if (r != NE_OK) {
        np.account_pending = 0;
        np.waiting_kind = 0;
        np.account_error = r;
    }
}

static int np_cache_account_kind(int kind) {
    return kind == NP_REC_PLAYLISTS || kind == NP_REC_DAILY || kind == NP_POD_SUB || kind == NP_MY_RECENT ||
           kind == NP_MY_CREATED || kind == NP_MY_SUBSCRIBED || kind == NP_MY_ALBUMS;
}

/* Stable printable key for a list frame: kind/scope/id/artist filters and the account uid only for account lists. */
static int np_cache_key_frame(const np_frame_t *f, char *out, unsigned cap) {
    int scope = np_scope_for_frame(f);
    if (!scope) return 0;
    int acct = np_cache_account_kind(f->kind);
    if (acct && !np.uid[0]) return 0;
    const char *id = np_frame_id(f);
    char sid[NE_ID];
    if (f->kind == NP_SEARCH_RESULTS) {
        int cat = f->search_cat >= 0 && f->search_cat < NP_SEARCH_CAT_N ? f->search_cat : NP_SCAT_SONGS;
        snprintf(sid, sizeof sid, "search-%s-%08x", np_search_cat_slugs[cat], m1_fnv(FNV_SEED, f->query));
        id = sid;
    } else if (!id)
        id = "";
    int n = snprintf(out, cap, "kind=%d;scope=%d;id=%s;area=%d;type=%d;init=%d", f->kind, scope, id, f->area, f->type,
                     f->initial);
    if (n < 0 || (unsigned)n >= cap) return 0;
    if (acct) {
        int m = snprintf(out + n, cap - (unsigned)n, ";uid=%s", np.uid);
        if (m < 0 || (unsigned)m >= cap - (unsigned)n) return 0;
        n += m;
    }
    if (n <= 0 || n >= NE_LIST_KEY_MAX) return 0;
    for (int i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)out[i];
        if (c < 0x20 || c > 0x7e) return 0;
    }
    return 1;
}

static int np_cache_key(char *out, unsigned cap) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    return np_cache_key_frame(&np.stack[np.depth], out, cap);
}

static void np_note_liked_playlist(const ne_rows_t *rows) {
    if (!rows || !rows->v) return;
    for (int i = 0; i < rows->n; ++i)
        if (rows->v[i].kind == NE_ROW_PLAYLIST && (rows->v[i].flags & NE_ROW_LIKED) && rows->v[i].id[0]) {
            np_copy(np.fav_id, sizeof np.fav_id, rows->v[i].id);
            return;
        }
}

/* The liked playlist row from the cached Created Playlists page 0 (same /api/user/playlist answer and key). */
static int np_fav_from_cache(void) {
    if (!np.uid[0]) return 0;
    np_frame_t f;
    memset(&f, 0, sizeof f);
    f.kind = NP_MY_CREATED;
    f.area = f.type = f.initial = -1;
    char key[NE_LIST_KEY_MAX];
    if (!np_cache_key_frame(&f, key, sizeof key)) return 0;
    ne_list_cache_t lc;
    memset(&lc, 0, sizeof lc);
    if (!ne_list_load(key, &lc)) return 0;
    np_note_liked_playlist(&lc.rows);
    ne_list_free(&lc);
    return np.fav_id[0] != 0;
}

static int np_cache_save(void) {
    if (!np.cache_ok) return -1;
    unsigned char liked[(NE_ROWS_MAX + 7) / 8];
    memset(liked, 0, sizeof liked);
    for (int i = 0; i < np.rows.n && i < NE_ROWS_MAX; ++i)
        if (np.rows.v[i].flags & NP_ROW_LIKED) {
            liked[i >> 3] |= (unsigned char)(1u << (i & 7));
            np.rows.v[i].flags &= (unsigned char)~NP_ROW_LIKED;
        }
    ne_list_cache_t c;
    memset(&c, 0, sizeof c);
    c.rows.v = np.rows.v;
    c.rows.n = np.rows.n;
    c.rows.truncated = np.rows.truncated ? 1 : 0;
    c.rows.more = np.page_more;
    c.rows.raw_n = np.rows.n;
    c.more = np.page_more;
    c.offset = np.page_offset;
    c.truncated = np.rows.truncated ? 1 : 0;
    c.first_n = np.cache_first_n;
    c.first_more = np.cache_first_more;
    if (np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_PLAYLIST_TRACKS)
        c.detail_flags = np.cache_detail_flags;
    int rc = ne_list_save(np.cache_key, &c);
    for (int i = 0; i < np.rows.n && i < NE_ROWS_MAX; ++i)
        if (liked[i >> 3] & (1u << (i & 7))) np.rows.v[i].flags |= NP_ROW_LIKED;
    if (rc == 0) {
        np.cache_dirty = 0;
        np.cache_dirty_ms = 0;
    } else {
        np.cache_dirty = 1;
        np.cache_dirty_ms = (unsigned)time_now_ms();
    }
    return rc;
}

static void np_cache_defer(void) {
    if (!np.cache_ok) return;
    if (!np.cache_dirty) np.cache_dirty_ms = (unsigned)time_now_ms();
    np.cache_dirty = 1;
}

static void np_cache_flush(void) {
    if (np.cache_dirty) np_cache_save();
}

static int np_cache_str_same(const char *a, const char *b) {
    for (;;) {
        unsigned char ca = (unsigned char)*a++, cb = (unsigned char)*b++;
        if (!ca || !cb) return ca == cb;
        if (ca < 0x20 || ca == 0x7f) ca = ' ';
        if (cb < 0x20 || cb == 0x7f) cb = ' ';
        if (ca != cb) return 0;
    }
}

static int np_row_same(const ne_row_t *a, const ne_row_t *b) {
    unsigned char fa = (unsigned char)(a->flags & ~NP_ROW_LIKED);
    unsigned char fb = (unsigned char)(b->flags & ~NP_ROW_LIKED);
    return a->kind == b->kind && fa == fb && a->duration_ms == b->duration_ms && np_cache_str_same(a->id, b->id) &&
           np_cache_str_same(a->title, b->title) && np_cache_str_same(a->sub, b->sub) &&
           np_cache_str_same(a->album, b->album) && np_cache_str_same(a->art, b->art);
}

/* Fresh first page (already filtered/truncated) matches the cached first page's rows and more flag. */
static int np_cache_same(const ne_rows_t *fresh, int more) {
    if (fresh->n != np.cache_first_n || more != np.cache_first_more) return 0;
    if (fresh->n > np.rows.n || (fresh->n > 0 && (!fresh->v || !np.rows.v))) return 0;
    for (int i = 0; i < fresh->n; ++i)
        if (!np_row_same(&fresh->v[i], &np.rows.v[i])) return 0;
    return 1;
}

static void np_move_status(const ne_export_row_t *row, char *out, unsigned cap) {
    if (!out || !cap) return;
    if (row->state == 0)
        np_copy(out, cap, TR("Waiting"));
    else if (row->state == 1) {
        char n[48];
        m1_fmt(n, sizeof n, TR("Moving %d"), (int)row->pct);
        snprintf(out, cap, "%s%%", n);
    } else if (row->state == 2) {
        if (row->err == NE_XE_KEPT)
            np_copy(out, cap, TR("Cache kept"));
        else
            np_copy(out, cap, TR("Done"));
    } else {
        const char *k = ne_export_err_key(row->err);
        if (k && k[0])
            snprintf(out, cap, "%s: %s", TR("Failed"), TR(k));
        else
            np_copy(out, cap, TR("Failed"));
    }
}

static void np_move_rows_fill(void) {
    int n = ne_export_count();
    if (n <= 0) return;
    np.rows.v = (ne_row_t *)calloc((unsigned)n, sizeof *np.rows.v);
    if (!np.rows.v) return;
    int k = 0;
    for (int i = 0; i < n; ++i) {
        ne_export_row_t row;
        if (!ne_export_row(i, &row)) continue;
        ne_row_t *r = &np.rows.v[k++];
        memset(r, 0, sizeof *r);
        r->kind = NE_ROW_SONG;
        np_copy(r->id, sizeof r->id, row.id);
        np_copy(r->title, sizeof r->title, row.title);
        np_move_status(&row, r->sub, sizeof r->sub);
    }
    np.rows.n = k;
    if (!k) {
        free(np.rows.v);
        np.rows.v = (ne_row_t *)0;
    }
}

static int np_move_rows_sync(void) {
    int n = ne_export_count();
    if (n <= 0) {
        if (np.rows.n || np.rows.v) {
            np_clear_rows();
            return 1;
        }
        return 0;
    }
    if (np.rows.v && np.rows.n == n) {
        int changed = 0;
        for (int i = 0; i < n; ++i) {
            ne_export_row_t row;
            if (!ne_export_row(i, &row)) continue;
            char st[NE_SUB];
            np_move_status(&row, st, sizeof st);
            ne_row_t *r = &np.rows.v[i];
            if (strcmp(r->title, row.title) || strcmp(r->sub, st)) {
                np_copy(r->title, sizeof r->title, row.title);
                np_copy(r->sub, sizeof r->sub, st);
                changed = 1;
            }
        }
        if (changed) np_tiles_drop();
        return changed;
    }
    np_clear_rows();
    np_move_rows_fill();
    np_tiles_drop();
    return 1;
}

/* The index of the Moving Songs frame anywhere in the stack, or -1: a page pushed above it (a lookup, a row) keeps it below the top. */
static int np_move_index(void) {
    for (int i = 0; i <= np.depth && i < NP_FRAMES; ++i)
        if (np.stack[i].kind == NP_MOVE) return i;
    return -1;
}

/* Drops a Moving Songs frame that another page sits above once its export session is gone, so Back does not walk through an empty frame. */
static void np_move_drop_below(void) {
    int i = np_move_index();
    if (i < 0 || i >= np.depth) return;
    for (int k = i; k < np.depth; ++k) np.stack[k] = np.stack[k + 1];
    --np.depth;
}

static void np_move_push(void) {
    if (!np.win || np_move_kind() || np_move_index() >= 0) return;
    if (np.select) np_select_enter(0);
    if (np.depth >= NP_FRAMES - 1) {
        np.move_seen = 0;
        return;
    }
    np.move_bg = 0;
    np.stack[np.depth].scroll = np_off();
    ++np.depth;
    np_frame_t *f = &np.stack[np.depth];
    memset(f, 0, sizeof *f);
    f->kind = NP_MOVE;
    f->title_key = 1;
    f->area = f->type = f->initial = -1;
    np_copy(f->title, sizeof f->title, "Moving Songs");
    np_load(0);
}

static void np_move_leave(int cancel) {
    if (!np_move_kind()) return;
    if (cancel) ne_export_cancel();
    int active = ne_export_active();
    if (np.depth > 0) --np.depth;
    int off = np.depth >= 0 ? np.stack[np.depth].scroll : 0;
    if (active) {
        if (cancel) {
            np.move_close = 1;
            npx.move_close = 1;
        } else if (!np.move_close) {
            np.move_bg = 1;
        }
    } else {
        np.move_close = 0;
        np.move_seen = 0;
        np.move_bg = 0;
        npx.move_close = 0;
        if (ne_export_count() > 0) ne_export_close();
    }
    np.scroll_req = off;
    np.scroll_req_on = 1;
    np_load(0);
}

/* Keep the root page's bottom Exporting... folder in step with the export session. */
static void np_move_root_sync(int active) {
    if (!np.win || np.depth != 0 || np.stack[0].kind != NP_ROOT) return;
    if (np.move_root == active) return;
    np_build_root_rows();
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_move_sync(void) {
    int active = ne_export_active();
    if (npx.clear && !active) {
        npx.clear = 0;
        np_clear_cached_apply();
    }
    if (npx.reset && !active) {
        npx.reset = 0;
        int clear = npx.reset_clear;
        npx.reset_clear = 0;
        if (np.win) {
            np_session_reset(clear);
        } else {
            if (clear) {
                ne_list_clear();
                ne_dl_clear();
            }
            if (ne_export_count() > 0) ne_export_close();
        }
        return;
    }
    if (!np.win) return;
    if (npx.reset) return;
    np_move_root_sync(active);
    /* An ended export session whose Moving Songs frame sits under another page: Back must not walk through its empty frame. */
    if (!active && ne_export_count() == 0) np_move_drop_below();
    if (np.move_close) {
        if (!active) {
            np.move_close = 0;
            npx.move_close = 0;
            np.move_seen = 0;
            if (ne_export_count() > 0) ne_export_close();
            if (np_move_kind()) {
                if (np.depth > 0) --np.depth;
                np_load(0);
            } else
                np_cached_refresh();
        }
        return;
    }
    if (active) {
        np.move_seen = 1;
        if (!np_move_kind()) {
            if (!np.move_bg) np_move_push();
            return;
        }
        if (np_move_rows_sync()) {
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            np_redraw();
        }
        return;
    }
    np.move_bg = 0;
    if (np.move_seen) {
        np.move_seen = 0;
        if (ne_export_count() > 0) {
            if (!np_move_kind()) {
                np_move_push();
                return;
            }
            np_move_rows_sync();
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            np_redraw();
        } else if (np_move_kind()) {
            if (np.depth > 0) --np.depth;
            np_load(0);
        } else if (np_is_cached_page()) {
            np_cached_refresh();
        }
        return;
    }
}

void nemusic_export_changed(void) {
    np_move_sync();
    nelogin_export_changed();
}

static void np_load(int keep) {
    (void)keep;
    np_lookup_cancel();
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    if (np.select) np_select_enter(0);
    np_cache_flush();
    np_frame_t *f = &np.stack[np.depth];
    int force_mode = np.force_refresh;
    np.force_refresh = 0;
    int force = force_mode != 0;
    np.explicit_refresh = force_mode == 2;
    if (np.scroll_req_on) {
        np.scroll_restore = np.scroll_req;
        np.scroll_restore_on = 1;
        np.scroll_req_on = 0;
    } else
        np.scroll_restore_on = 0;
    if (f->kind != NP_PLAYLIST_TRACKS || (np.detail_pid[0] && strcmp(np.detail_pid, f->id)) ||
        (f->kind == NP_PLAYLIST_TRACKS && force))
        np_detail_clear();
    np_card_close();
    int keep_account = np.account_pending;
    if (np.waiting_kind && np.req_gen && np.waiting_kind != NE_KIND_ACCOUNT) ne_api_drop(np.waiting_kind, np.req_gen);
    ne_api_drop(NE_KIND_ROWS, 0);
    np.detail_need_pending = 0;
    np.gen = ++np_seq;
    if (np.gen == 0) np.gen = ++np_seq;
    np.waiting_kind = 0;
    np.req_gen = 0;
    np.wait_deadline = 0;
    np.loading = 0;
    np_clear_error();
    np.cover_wait = 0;
    if (!keep_account) {
        np.account_pending = 0;
        np.account_deadline = 0;
    }
    np.page_offset = 0;
    np.page_more = 0;
    np.page_loading_more = 0;
    np.page_error = 0;
    np.page_retry_at = 0;
    np.refresh_retry_at = 0;
    np.refreshing = 0;
    np.fav_resolve = 0;
    np.cache_stale = 0;
    np.cache_first_n = 0;
    np.cache_first_more = 0;
    np.cache_ok = 0;
    np.cache_hit = 0;
    np.cache_dirty = 0;
    np.cache_dirty_ms = 0;
    np.cache_detail_flags = 0;
    np.cache_key[0] = 0;
    np_clear_rows();
    if (f->kind == NP_ROOT) {
        np_build_root_rows();
        np_update_layout();
        if (np.logged && !np.account_loaded && !np.account_pending) np_request_account();
    } else if (f->kind == NP_REC_L1 || f->kind == NP_POD_L1 || f->kind == NP_MY_L1 || f->kind == NP_CHART_L1 ||
               f->kind == NP_ART_L1) {
        np_build_l1_rows(f->kind);
        np_update_layout();
    } else if (np_is_cache_kind(f->kind)) {
        np_build_cached_rows();
        np_update_layout();
    } else if (f->kind == NP_DOWNLOADS) {
        np_build_downloads_rows();
        np_update_layout();
    } else if (f->kind == NP_MOVE) {
        np_move_rows_fill();
        np_update_layout();
    } else if (f->kind == NP_SEARCH_RESULTS && !f->query[0]) {
        np_update_layout();
    } else if (f->kind == NP_PLAYLIST_TRACKS && f->favorites && !f->id[0]) {
        if (!np.fav_id[0] && np_fav_from_cache()) {
            np_copy(f->id, sizeof f->id, np.fav_id);
            np_load(0);
            return;
        }
        if (!np.uid[0]) {
            np.loading = 1;
            np.waiting_kind = 0;
            np.req_gen = 0;
            np.wait_deadline = 0;
            np.fav_resolve = 0;
            if (!np.account_pending) np_request_account();
            if (!np.account_pending) np.loading = 0;
        } else {
            np.loading = 1;
            np.waiting_kind = NE_KIND_ROWS;
            np.req_gen = np.gen;
            np.fav_resolve = 1;
            np.wait_deadline = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
            int r = ne_api_rows(NE_SCOPE_PLAYLISTS, np.uid, 0, np.gen);
            if (r != NE_OK) {
                np.waiting_kind = 0;
                np.req_gen = 0;
                np.wait_deadline = 0;
                np.fav_resolve = 0;
                np.loading = 0;
                np_set_error(r);
            }
        }
        np_update_layout();
    } else {
        int hit = 0, fresh = 0;
        if (np_cache_key(np.cache_key, sizeof np.cache_key)) {
            np.cache_ok = 1;
            ne_list_cache_t lc;
            if (ne_list_load(np.cache_key, &lc)) {
                hit = 1;
                np.cache_hit = 1;
                unsigned now = (unsigned)time((long *)0);
                fresh = lc.saved && now >= lc.saved && now - lc.saved < NE_LIST_TTL_S;
                np.rows = lc.rows;
                np_filter_rows(&np.rows, f->kind);
                np_note_liked_playlist(&np.rows);
                np.page_offset = lc.offset;
                np.page_more = lc.more;
                np.cache_first_n = lc.first_n;
                np.cache_first_more = lc.first_more;
                np.cache_stale = 1;
                np.loading = 0;
                np_clear_error();
                if (f->kind == NP_PLAYLIST_TRACKS) {
                    int fl = np_detail_fresh_for(f->id) ? np_detail_flags(f) : lc.detail_flags;
                    np.cache_detail_flags = fl;
                    if (!np_detail_fresh_for(f->id)) {
                        if (f->favorites) {
                            f->owned = 1;
                            f->subscribed = 0;
                            f->privacy = 0;
                            f->liked = 1;
                        } else {
                            f->owned = (fl & NE_ROW_OWNED) ? 1 : 0;
                            f->subscribed = (fl & NE_ROW_SUBSCRIBED) ? 1 : 0;
                            f->privacy = (fl & NE_DETAIL_PRIVATE) ? 1 : 0;
                            f->liked = (fl & NE_ROW_LIKED) ? 1 : 0;
                        }
                    }
                }
            }
        }
        if ((f->kind == NP_MY_CREATED || f->kind == NP_MY_SUBSCRIBED) && np.logged && !np.uid[0]) {
            if (!np.account_pending) np_request_account();
            np.loading = 1;
            np.waiting_kind = 0;
            np.req_gen = 0;
            np.wait_deadline = 0;
        } else if (hit && fresh && !force) {
            np.waiting_kind = 0;
            np.req_gen = 0;
            np.cache_stale = 0;
        } else {
            if (!hit) np.loading = 1;
            np.waiting_kind = NE_KIND_ROWS;
            np.req_gen = np.gen;
            np.wait_deadline = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
            int r;
            if (f->kind == NP_ARTISTS)
                r = ne_api_artists(f->area, f->type, f->initial, 0, np.gen);
            else if (f->kind == NP_PLAYLIST_TRACKS)
                r = ne_api_playlist_detail(f->id, np.uid[0] ? np.uid : (const char *)0, np.gen);
            else {
                int scope = np_scope_for_frame(f);
                r = ne_api_rows(scope, np_frame_id(f), 0, np.gen);
            }
            if (r != NE_OK) {
                np.waiting_kind = 0;
                np.req_gen = 0;
                np.wait_deadline = 0;
                np.loading = 0;
                if (hit) {
                    np.refreshing = 0;
                    if (np.explicit_refresh) {
                        np_set_error(r);
                        np.explicit_refresh = 0;
                    } else {
                        np_clear_error();
                        np.cache_stale = 1;
                        np.refresh_retry_at = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
                    }
                } else
                    np_set_error(r);
            } else if (hit) {
                np.refreshing = 1;
                np.loading = 0;
                np.refresh_retry_at = 0;
            }
        }
        np_update_layout();
    }
    np_order_sync(0);
    if (np_favorites_prune()) np_update_layout();
    np_update_layout();
    np.again = 1;
    np.again_off = np.scroll_restore_on ? np.scroll_restore : 0;
    np.scroll_restore_on = 0;
    np.dirty = 1;
}

static void np_push(int kind, int title_key, const char *title, const char *id) {
    if (np.depth >= NP_FRAMES - 1) {
        np_stack_full();
        return;
    }
    if (np.depth < 0) return;
    np.stack[np.depth].scroll = np_off();
    ++np.depth;
    np_frame_t *f = &np.stack[np.depth];
    memset(f, 0, sizeof *f);
    f->kind = kind;
    f->title_key = title_key;
    f->area = -1;
    f->type = -1;
    f->initial = -1;
    np_copy(f->title, sizeof f->title, title);
    np_copy(f->id, sizeof f->id, id ? id : "");
    np_load(0);
}

static void np_push_playlist(const char *title, const char *id, unsigned char flags, int owned_known) {
    if (np.depth >= NP_FRAMES - 1) {
        np_stack_full();
        return;
    }
    if (np.depth < 0) return;
    np.stack[np.depth].scroll = np_off();
    ++np.depth;
    np_frame_t *f = &np.stack[np.depth];
    memset(f, 0, sizeof *f);
    f->kind = NP_PLAYLIST_TRACKS;
    f->area = -1;
    f->type = -1;
    f->initial = -1;
    np_copy(f->title, sizeof f->title, title ? title : "");
    np_copy(f->id, sizeof f->id, id ? id : "");
    f->owned = ((owned_known || (flags & NE_ROW_OWNED)) && !(flags & NE_ROW_SUBSCRIBED)) ? 1 : 0;
    f->subscribed = (flags & NE_ROW_SUBSCRIBED) ? 1 : 0;
    f->liked = (flags & NE_ROW_LIKED) ? 1 : 0;
    np_load(0);
}

static void np_lookup_step(unsigned now) {
    if (np.lookup_target == NP_LOOKUP_NONE) return;
    ne_result_t r;
    if (ne_api_take_match(NE_KIND_LOOKUP, np.lookup_gen, &r)) {
        int target = np.lookup_target;
        char fallback[NE_TITLE];
        np_copy(fallback, sizeof fallback, np.lookup_title);
        np.lookup_target = NP_LOOKUP_NONE;
        np.lookup_gen = 0;
        np.lookup_deadline = 0;
        np.lookup_title[0] = 0;
        if (r.code != NE_OK) {
            pod_toast(TR(np_err_key(r.code)));
        } else {
            const char *id = target == NP_LOOKUP_ALBUM ? r.meta.album_id : r.meta.artist_id;
            const char *name = target == NP_LOOKUP_ALBUM ? r.meta.album : r.meta.artist_name;
            if (!id || !id[0] || !strcmp(id, "0")) {
                pod_toast(TR("Not found"));
            } else if (np.depth >= NP_FRAMES - 1 && np_move_kind() && ne_export_active()) {
                pod_toast(TR("Not found"));
            } else {
                /* A full stack replaces its top frame: np_push would then store the replaced frame's live offset in the frame underneath. */
                int replace = np.depth >= NP_FRAMES - 1;
                int below = replace ? np.stack[np.depth - 1].scroll : 0;
                if (replace) --np.depth;
                if (ne_export_active()) np.move_bg = 1;
                const char *title = name && name[0] ? name : fallback;
                if (target == NP_LOOKUP_ALBUM)
                    np_push(NP_ALBUM_TRACKS, 0, title, id);
                else
                    np_push(NP_ART_L1, 0, title, id);
                if (replace && np.depth > 0) np.stack[np.depth - 1].scroll = below;
            }
        }
        ne_result_free(&r);
        np.dirty = 1;
        return;
    }
    if ((int)(now - np.lookup_deadline) >= 0) {
        np_lookup_cancel();
        pod_toast(TR("Can't connect"));
        np.dirty = 1;
    }
}

static void np_search_done(const char *text) {
    if (!np.win || !text || !text[0] || np.depth < 0) return;
    np_copy(np.search, sizeof np.search, text);
    int cat = np.search_kb_changed && np.search_kb_cat >= 0 && np.search_kb_cat < NP_SEARCH_CAT_N ? np.search_kb_cat
                                                                                                  : np.search_cat;
    if (cat < 0 || cat >= NP_SEARCH_CAT_N) cat = NP_SCAT_ARTISTS;
    np.search_cat = cat;
    np.search_kb_cat = cat;
    np.search_kb_changed = 0;
    np_frame_t *f;
    if (np.stack[np.depth].kind == NP_SEARCH_RESULTS) {
        f = &np.stack[np.depth];
    } else {
        if (np.depth >= NP_FRAMES - 1) {
            np_stack_full();
            return;
        }
        np.stack[np.depth].scroll = np_off();
        ++np.depth;
        f = &np.stack[np.depth];
        memset(f, 0, sizeof *f);
    }
    f->kind = NP_SEARCH_RESULTS;
    f->title_key = 0;
    f->area = f->type = f->initial = -1;
    f->search_cat = cat;
    np.search_cat = f->search_cat;
    np_copy(f->title, sizeof f->title, text);
    np_copy(f->query, sizeof f->query, text);
    np_load(0);
}

static void np_open_search(void) {
    if (!np.win || np.depth < 0) return;
    if (np.depth >= NP_FRAMES - 1) {
        np_stack_full();
        return;
    }
    if (np.stack[np.depth].kind == NP_SEARCH_RESULTS) {
        np.kb_shown = 1;
        np.again = 1;
        np.again_off = np_off();
        np.dirty = 1;
        return;
    }
    np.stack[np.depth].scroll = np_off();
    ++np.depth;
    np_frame_t *f = &np.stack[np.depth];
    memset(f, 0, sizeof *f);
    f->kind = NP_SEARCH_RESULTS;
    f->title_key = 1;
    f->area = f->type = f->initial = -1;
    f->search_cat = np.search_cat;
    np_copy(f->title, sizeof f->title, "Search");
    np_copy(f->query, sizeof f->query, np.search);
    np.kb_shown = 1;
    np_load(0);
}
static void np_open_favorites(void) {
    if (np.depth >= NP_FRAMES - 1) {
        np_stack_full();
        return;
    }
    if (np.depth < 0) return;
    np.stack[np.depth].scroll = np_off();
    ++np.depth;
    np_frame_t *f = &np.stack[np.depth];
    memset(f, 0, sizeof *f);
    f->kind = NP_PLAYLIST_TRACKS;
    f->title_key = 1;
    f->area = f->type = f->initial = -1;
    f->favorites = 1;
    f->owned = 1;
    f->liked = 1;
    np_copy(f->title, sizeof f->title, "Favorites");
    np_copy(f->id, sizeof f->id, np.fav_id);
    np_load(0);
}

static int np_play_display(int start, int shuffle, int cached) {
    int n = np.rows.n;
    if (n <= 0) return -1;
    ne_row_t *q = (ne_row_t *)calloc((unsigned)n, sizeof *q);
    if (!q) return -1;
    for (int i = 0; i < n; ++i) q[i] = np.rows.v[np_display_raw(i)];
    int r = cached ? ne_play_start_cached(q, n, start, shuffle) : ne_play_start(q, n, start, shuffle);
    free(q);
    return r;
}

static int np_activate_row(int r) {
    if (np_move_kind() || np.select || r < 0 || r >= np_display_n() || np.depth < 0) return 0;
    int kind = np.stack[np.depth].kind;
    int raw = np_display_raw(r);
    if (raw < 0 || raw >= np.rows.n) return 0;
    ne_row_t *row = &np.rows.v[raw];
    if (kind == NP_SEARCH_RESULTS) {
        if (row->kind == NE_ROW_PLAYLIST) {
            unsigned char fl = row->flags;
            char rid[NE_ID], rtitle[NE_TITLE];
            np_copy(rid, sizeof rid, row->id);
            np_copy(rtitle, sizeof rtitle, row->title);
            np_push_playlist(rtitle, rid, fl, 0);
            return 1;
        }
        if (row->kind == NE_ROW_ALBUM) {
            np_push(NP_ALBUM_TRACKS, 0, row->title, row->id);
            return 1;
        }
        if (row->kind == NE_ROW_ARTIST) {
            np_push(NP_ART_L1, 0, row->title, row->id);
            return 1;
        }
        if (row->kind == NE_ROW_SONG && np_search_songs(kind)) {
            np_play_display(r, 0, 0);
            return 1;
        }
        return 1;
    }
    if (kind == NP_ROOT) {
        if (!strcmp(row->id, "downloads")) {
            np_push(NP_DOWNLOADS, 1, "Downloads", "");
            return 1;
        }
        if (!strcmp(row->id, "cached")) {
            np_push(NP_CACHED, 1, "Cached Songs", "");
            return 1;
        }
        if (!strcmp(row->id, "exporting")) {
            if (ne_export_active()) np_move_push();
            return 1;
        }
        if (!strcmp(row->id, "search")) {
            np_open_search();
            return 1;
        }
        if (np.logged) {
            if (!strcmp(row->id, "rec"))
                np_push(NP_REC_L1, 1, "Recommendations", "");
            else if (!strcmp(row->id, "charts"))
                np_push(NP_CHART_L1, 1, "Charts", "");
            else if (!strcmp(row->id, "artist"))
                np_push(NP_ARTISTS, 1, "Artists", "");
            else if (!strcmp(row->id, "pod"))
                np_push(NP_POD_L1, 1, "Podcasts", "");
            else if (!strcmp(row->id, "my"))
                np_push(NP_MY_L1, 1, "My Music", "");
        }
        return 1;
    }
    if (kind == NP_ARTISTS) {
        if (row->kind == NE_ROW_ARTIST) np_push(NP_ART_L1, 0, row->title, row->id);
        return 1;
    }
    if (kind == NP_ART_L1) {
        char aid[NE_ID];
        np_copy(aid, sizeof aid, np.stack[np.depth].id);
        if (!strcmp(row->id, "art_songs"))
            np_push(NP_ARTIST_SONGS, 1, "Hot Songs", aid);
        else if (!strcmp(row->id, "art_albums"))
            np_push(NP_ARTIST_ALBUMS, 1, "Albums", aid);
        return 1;
    }
    if (kind == NP_REC_L1) {
        if (!strcmp(row->id, "rec_pl"))
            np_push(NP_REC_PLAYLISTS, 1, "Recommended Playlists", "");
        else
            np_push(NP_REC_DAILY, 1, "Daily Recommendations", "");
        return 1;
    }
    if (kind == NP_POD_L1) {
        if (!strcmp(row->id, "pod_sub"))
            np_push(NP_POD_SUB, 1, "My Subscriptions", "");
        else
            np_push(NP_POD_HOT, 1, "Discover Podcasts", "");
        return 1;
    }
    if (kind == NP_MY_L1) {
        if (!strcmp(row->id, "my_fav"))
            np_open_favorites();
        else if (!strcmp(row->id, "my_recent"))
            np_push(NP_MY_RECENT, 1, "Recently Played", "");
        else if (!strcmp(row->id, "my_created"))
            np_push(NP_MY_CREATED, 1, "Created Playlists", "");
        else if (!strcmp(row->id, "my_sub"))
            np_push(NP_MY_SUBSCRIBED, 1, "Subscribed Playlists", "");
        else
            np_push(NP_MY_ALBUMS, 1, "Albums", "");
        return 1;
    }
    if (kind == NP_CHART_L1) {
        if (!strcmp(row->id, "chart_main"))
            np_push(NP_CHART_MAIN, 1, "Official Charts", "");
        else if (!strcmp(row->id, "chart_other"))
            np_push(NP_CHART_OTHER, 1, "Other Charts", "");
        return 1;
    }
    if (np_is_chart_list_kind(kind)) {
        unsigned char fl = row->flags;
        char rid[NE_ID], rtitle[NE_TITLE];
        np_copy(rid, sizeof rid, row->id);
        np_copy(rtitle, sizeof rtitle, row->title);
        np_push_playlist(rtitle, rid, fl, 0);
        return 1;
    }
    if (np_is_api_menu_kind(kind)) {
        if (kind == NP_REC_PLAYLISTS || kind == NP_MY_CREATED || kind == NP_MY_SUBSCRIBED) {
            unsigned char fl = row->flags;
            char rid[NE_ID], rtitle[NE_TITLE];
            np_copy(rid, sizeof rid, row->id);
            np_copy(rtitle, sizeof rtitle, row->title);
            np_push_playlist(rtitle, rid, fl, kind == NP_MY_CREATED);
        } else if (kind == NP_MY_ALBUMS || kind == NP_ARTIST_ALBUMS) {
            np_push(NP_ALBUM_TRACKS, 0, row->title, row->id);
        } else
            np_push(NP_POD_PROGRAMS, 0, row->title, row->id);
        return 1;
    }
    if (kind == NP_CACHED) {
        if (np.depth >= NP_FRAMES - 1) {
            np_stack_full();
            return 1;
        }
        char key[NE_SUB];
        np_copy(key, sizeof key, row->album);
        np.stack[np.depth].scroll = np_off();
        ++np.depth;
        np_frame_t *f = &np.stack[np.depth];
        memset(f, 0, sizeof *f);
        f->kind = NP_CACHED_ALBUMS;
        f->area = f->type = f->initial = -1;
        np_copy(f->title, sizeof f->title, key[0] ? key : TR("Unknown"));
        np_copy(f->cache_artist, sizeof f->cache_artist, key);
        np_load(0);
        return 1;
    }
    if (kind == NP_CACHED_ALBUMS) {
        if (np.depth >= NP_FRAMES - 1) {
            np_stack_full();
            return 1;
        }
        char artist[NE_SUB], key[NE_SUB];
        np_copy(artist, sizeof artist, np.stack[np.depth].cache_artist);
        np_copy(key, sizeof key, row->album);
        np.stack[np.depth].scroll = np_off();
        ++np.depth;
        np_frame_t *f = &np.stack[np.depth];
        memset(f, 0, sizeof *f);
        f->kind = NP_CACHED_TRACKS;
        f->area = f->type = f->initial = -1;
        np_copy(f->title, sizeof f->title, key[0] ? key : TR("Unknown"));
        np_copy(f->cache_artist, sizeof f->cache_artist, artist);
        np_copy(f->cache_album, sizeof f->cache_album, key);
        np_load(0);
        return 1;
    }
    if (np_is_track_kind(kind)) {
        if (kind == NP_DOWNLOADS && np_is_track_row(row)) {
            np_dl_toggle(row);
            return 1;
        }
        if (np_is_track_row(row)) {
            np_play_display(r, 0, kind == NP_CACHED_TRACKS);
            return 1;
        }
    }
    return 0;
}

static void np_play_pill(int shuffle) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    int kind = np.stack[np.depth].kind;
    if (kind == NP_MOVE || !np_search_songs(kind)) return;
    if (np_is_cache_kind(kind)) {
        ne_rows_t q;
        memset(&q, 0, sizeof q);
        if (!np_cache_build_queue(&q) || q.n <= 0) {
            if (q.v) ne_rows_free(&q);
            return;
        }
        ne_play_start_cached(q.v, q.n, 0, shuffle);
        if (q.v) ne_rows_free(&q);
        return;
    }
    if (!np_is_track_kind(kind) || np.rows.n <= 0) return;
    np_play_display(0, shuffle, 0);
}

static void np_like_record(const ne_row_t *row, unsigned char *rec) {
    memset(rec, 0, REC_SIZE);
    int id = (int)NE_LIKE_REC_ID;
    memcpy(rec + REC_ID, &id, sizeof id);
    *(char **)(rec + REC_NAME) = (char *)row->id;
    *(char **)(rec + REC_TITLE) = (char *)row->title;
}

static int np_row_liked(const ne_row_t *row) {
    unsigned char rec[REC_SIZE];
    if (!row || !row->id[0]) return 0;
    np_like_record(row, rec);
    return ne_rec_liked(rec);
}

/* Drop rows a settled Favorites list no longer has in the account's liked set (remote liked-state display). */
static int np_favorites_prune(void) {
    if (!np_is_favorites_page() || !ne_likes_ready() || np.rows.n <= 0) return 0;
    int keep = 0;
    for (int i = 0; i < np.rows.n; ++i) {
        ne_row_t *row = &np.rows.v[i];
        if (np_is_song_row(row) && !np_row_liked(row)) continue;
        ++keep;
    }
    if (keep == np.rows.n) return 0;
    unsigned long long *keys = (unsigned long long *)0;
    int keys_n = np_sel_snapshot(&keys);
    int off = np_off();
    keep = 0;
    for (int i = 0; i < np.rows.n; ++i) {
        ne_row_t *row = &np.rows.v[i];
        if (np_is_song_row(row) && !np_row_liked(row)) continue;
        if (keep != i) np.rows.v[keep] = *row;
        ++keep;
    }
    np.rows.n = keep;
    np_tiles_drop();
    np_order_sync_ex(0, keys, keys_n);
    np.scroll_restore = off;
    np.scroll_restore_on = 1;
    return 1;
}

static int np_row_star_w(int kind, const ne_row_t *row) {
    if (!row || row->kind != NE_ROW_SONG || !np_is_song_row(row)) return 0;
    if (kind == NP_MOVE || !(np_is_track_kind(kind) || np_is_api_menu_kind(kind))) return 0;
    if (np_is_favorites_page()) return 0;
    return np_row_liked(row) ? FS_STAR_ROOM : 0;
}

static int np_is_cached_page(void) {
    return np.depth >= 0 && np.depth < NP_FRAMES && np_is_cache_kind(np.stack[np.depth].kind);
}

static int np_is_cache_root_page(void) {
    return np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_CACHED;
}

static int np_is_downloads_page(void) {
    return np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_DOWNLOADS;
}

static const char *np_dl_err_key(int code) {
    if (code == NE_NOWIFI) return "No Wi-Fi";
    if (code == NE_NOCLOCK) return "Set the date first";
    if (code == NE_NOCERT) return "Certificates missing";
    if (code == NE_CERT) return "Certificate problem";
    if (code == NE_AUTH) return "Could not sign in";
    if (code == NE_BLOCKED) return "NetEase requested verification. Import a cookie file.";
    if (code == NE_DL_ERR_SPACE) return "Card is full";
    if (code == NE_DL_ERR_STORAGE || code == NE_DL_ERR_MEM || code == NE_DL_ERR_IO) return "Storage unavailable";
    if (code == NE_DL_ERR_NOTMEDIA) return "Not audio";
    if (code == NE_DL_ERR_PLAY) return "Not available";
    if (code == NE_DL_ERR_NET) return "Download interrupted";
    return "Can't connect";
}

static void np_bytes_text(unsigned long long bytes, char *out, unsigned cap) {
    if (!out || !cap) return;
    if (bytes >= (1ull << 30))
        snprintf(out, cap, "%u.%u GB", (unsigned)(bytes >> 30), (unsigned)(((bytes & ((1ull << 30) - 1)) * 10) >> 30));
    else if (bytes >= (1ull << 20))
        snprintf(out, cap, "%u.%u MB", (unsigned)(bytes >> 20), (unsigned)(((bytes & ((1ull << 20) - 1)) * 10) >> 20));
    else if (bytes >= 1024)
        snprintf(out, cap, "%u KB", (unsigned)(bytes >> 10));
    else
        snprintf(out, cap, "%u B", (unsigned)bytes);
}

static int np_pct(unsigned got, unsigned total) {
    if (!total) return 0;
    if (got >= total) return 100;
    unsigned g = got >> 4, t = total >> 4;
    int pct = t ? (int)((g * 100u) / t) : 0;
    return pct > 99 ? 99 : pct;
}

static void np_dl_status(const ne_row_t *row, char *out, unsigned cap) {
    if (!out || !cap) return;
    out[0] = 0;
    if (!row) return;
    int st = ne_dl_state(row->id);
    unsigned got = 0, total = 0;
    if (st == NE_DL_ACTIVE || st == NE_DL_PAUSED) ne_dl_progress(row->id, &got, &total);
    if (st == NE_DL_ACTIVE) {
        if (total > 0)
            snprintf(out, cap, "%s %d%%", TR("Downloading"), np_pct(got, total));
        else if (got > 0) {
            char sz[32];
            np_bytes_text(got, sz, sizeof sz);
            snprintf(out, cap, "%s %s", TR("Downloading"), sz);
        } else
            snprintf(out, cap, "%s", TR("Downloading"));
    } else if (st == NE_DL_QUEUED)
        snprintf(out, cap, "%s", TR("Waiting"));
    else if (st == NE_DL_PAUSED) {
        if (total > 0)
            snprintf(out, cap, "%s %d%%", TR("Paused"), np_pct(got, total));
        else if (got > 0) {
            char sz[32];
            np_bytes_text(got, sz, sizeof sz);
            snprintf(out, cap, "%s %s", TR("Paused"), sz);
        } else
            snprintf(out, cap, "%s", TR("Paused"));
    } else if (st == NE_DL_FAILED)
        snprintf(out, cap, "%s: %s", TR("Failed"), TR(np_dl_err_key(ne_dl_error(row->id))));
    else
        snprintf(out, cap, "%s", row->sub);
}

static void np_dl_toast_add(int added, const ne_row_t *row) {
    if (added > 0) {
        if (added == 1)
            pod_toast(TR("Downloading 1 song"));
        else {
            char buf[64];
            m1_fmt(buf, sizeof buf, TR("Downloading %d songs"), added);
            pod_toast(buf);
        }
    } else if (added == 0) {
        if (ne_dl_count() >= NE_DL_MAX)
            pod_toast(TR("Queue is full"));
        else if (row && (ne_cache_lookup(row->id, (ne_cache_ent_t *)0) || ne_dl_state(row->id)))
            pod_toast(TR("Already downloaded"));
        else if (!row)
            pod_toast(TR("Already downloaded"));
        else
            pod_toast(TR("Queue is full"));
    } else
        pod_toast(TR("Storage unavailable"));
}

static void np_dl_skip_toast(int skipped) {
    if (skipped <= 0) return;
    if (skipped == 1)
        pod_toast(TR("Skipped 1 song"));
    else {
        char buf[64];
        m1_fmt(buf, sizeof buf, TR("Skipped %d songs"), skipped);
        pod_toast(buf);
    }
}

static void np_build_downloads_summary(void) {
    np.dl_summary[0] = 0;
    int n = np.rows.n;
    if (n <= 0) return;
    unsigned long long got = 0;
    for (int i = 0; i < n; ++i) {
        unsigned g = 0, t = 0;
        ne_dl_progress(np.rows.v[i].id, &g, &t);
        got += g;
    }
    char count[48], down[32], freeb[32];
    m1_fmt(count, sizeof count, TR(n == 1 ? "%d song" : "%d songs"), n);
    np_bytes_text(got, down, sizeof down);
    unsigned kb = 0;
    if (m1_free_kb("/mnt/mmc", &kb))
        np_bytes_text((unsigned long long)kb << 10, freeb, sizeof freeb);
    else
        snprintf(freeb, sizeof freeb, "%s", TR("Storage unavailable"));
    snprintf(np.dl_summary, sizeof np.dl_summary, TR("%s · %s downloaded · %s free"), count, down, freeb);
}

static void np_dl_refresh(void) {
    np.dl_ver = ne_dl_version();
    if (np_is_downloads_page()) {
        np_build_downloads_rows();
        np_update_layout();
        np_update_status();
        np_title_update();
    } else if (np.depth == 0) {
        np_build_root_rows();
        np_update_layout();
        np_update_status();
    }
    np.dirty = 1;
    np_redraw();
}

static void np_dl_toggle(const ne_row_t *row) {
    if (!row) return;
    int st = ne_dl_state(row->id);
    if (st == NE_DL_QUEUED || st == NE_DL_ACTIVE) {
        ne_dl_pause(row->id);
        np_dl_refresh();
    } else if (st == NE_DL_PAUSED || st == NE_DL_FAILED) {
        ne_dl_resume(row->id);
        np_dl_refresh();
    } else if (row->flags & NE_BADGE_TRIAL) {
        np_dl_skip_toast(1);
    } else if (ne_cache_lookup(row->id, (ne_cache_ent_t *)0)) {
        pod_toast(TR("Already downloaded"));
    } else {
        ne_row_t copy = *row;
        int added = ne_dl_add(&copy, 1);
        np_dl_toast_add(added, &copy);
        np_dl_refresh();
    }
}

static void np_dl_cancel(const char *id) {
    if (!id || !id[0]) return;
    ne_dl_cancel(id);
    np_dl_refresh();
}

static void np_download_all_rows(void) {
    if (!np.rows.v || np.rows.n <= 0) return;
    if (np.depth >= 0 && np.depth < NP_FRAMES && !np_search_songs(np.stack[np.depth].kind)) return;
    int n = np.rows.n, ordered = 0;
    ne_row_t *q = (ne_row_t *)calloc((unsigned)n, sizeof *q);
    if (q) {
        ordered = 1;
        for (int i = 0; i < n; ++i) q[i] = np.rows.v[np_display_raw(i)];
    } else
        q = np.rows.v;
    int k = 0, skipped = 0;
    for (int i = 0; i < n; ++i) {
        if (q[i].flags & NE_BADGE_TRIAL) {
            ++skipped;
            continue;
        }
        q[k++] = q[i];
    }
    if (k > 0) {
        int added = ne_dl_add(q, k);
        np_dl_toast_add(added, k == 1 ? &q[0] : (const ne_row_t *)0);
    }
    np_dl_skip_toast(skipped);
    if (ordered) free(q);
    np_dl_refresh();
}

static int np_song_playing_or_queued(const char *id) {
    if (!id || !id[0]) return 0;
    int where = 0;
    pod_queue_lock();
    void *q = *(void **)PLAY_QUEUE;
    int pos = mclGetPlayPos();
    if (q) {
        unsigned n = deque_size(q);
        for (unsigned i = 0; i < n; ++i) {
            void *rec = deque_at(q, i);
            char sid[NE_ID];
            if (rec && ne_rec_song_id(rec, sid, sizeof sid) && !strcmp(sid, id)) {
                where = (int)i == pos ? 2 : 1;
                break;
            }
        }
    }
    pod_queue_unlock();
    return where;
}

static void np_remove_cached_row(int r) {
    if (r < 0 || r >= np.rows.n) return;
    r = np_display_raw(r);
    if (r < 0 || r >= np.rows.n) return;
    char id[NE_ID];
    np_copy(id, sizeof id, np.rows.v[r].id);
    if (np_song_playing_or_queued(id) && !pod_confirm(TR("Remove this cached song while it is playing or queued?")))
        return;
    unsigned long long *keys = (unsigned long long *)0;
    int keys_n = np_sel_snapshot(&keys);
    int off = np_off();
    if (!ne_cache_remove(id)) {
        if (keys) free(keys);
        pod_toast(TR("Storage unavailable"));
        return;
    }
    pod_toast(TR("Removed from cache"));
    np_build_cached_rows();
    np_sel_restore(keys, keys_n);
    np.scroll_restore = off;
    np.scroll_restore_on = 1;
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_cached_refresh(void) {
    if (!np.win || !np_is_cached_page()) return;
    unsigned long long *keys = (unsigned long long *)0;
    int keys_n = np_sel_snapshot(&keys);
    int off = np_off();
    np_build_cached_rows();
    np_sel_restore(keys, keys_n);
    np.scroll_restore = off;
    np.scroll_restore_on = 1;
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_clear_cached_apply(void) {
    if (!ne_export_active() && ne_export_count() > 0) ne_export_close();
    if (ne_cache_clear() < 0) {
        pod_toast(TR("Storage unavailable"));
        return;
    }
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : -1;
    if (np_is_cache_kind(kind)) {
        np.again_off = 0;
        np_cached_refresh();
    } else if (np.win) {
        np.dirty = 1;
    }
}

static void np_clear_cached(void) {
    char count[48], size[32], msg[224];
    unsigned long long total = ne_cache_total();
    int n = np.cache_count;
    m1_fmt(count, sizeof count, TR(n == 1 ? "%d song" : "%d songs"), n);
    m1_fmt(size, sizeof size, TR("%d MB"), (int)((total + 1048575ull) >> 20));
    snprintf(msg, sizeof msg, "%s\n%s · %s\n%s", TR("Clear all cached songs?"), count, size,
             TR("Active playback and downloads will be affected."));
    if (!pod_confirm(msg)) return;
    ne_export_cancel();
    if (ne_export_active()) {
        npx.clear = 1;
        return;
    }
    npx.clear = 0;
    np_clear_cached_apply();
}

static void np_queue_toast(int r, int after) {
    if (r == UPNEXT_ADDED) {
        pod_toast(TR(after ? "Added to Queue" : "Playing Next"));
        return;
    }
    if (!r || r == UPNEXT_STARTED || r == NE_QUEUE_PENDING) return;
    if (r == NE_QUEUE_NOWIFI) {
        pod_toast(TR("Connect to Wi-Fi first"));
        return;
    }
    if (r == NE_QUEUE_NOCLOCK) {
        pod_toast(TR("Set the date first"));
        return;
    }
    if (r == NE_QUEUE_NOCERT) {
        pod_toast(TR("Certificates missing"));
        return;
    }
    if (r == NE_QUEUE_CERT) {
        pod_toast(TR("Certificate problem"));
        return;
    }
    if (r == NE_QUEUE_AUTH) {
        pod_toast(TR("Could not sign in"));
        return;
    }
    if (r == NE_QUEUE_BLOCKED) {
        pod_toast(TR("NetEase requested verification. Import a cookie file."));
        return;
    }
    if (r == NE_QUEUE_FAILED || r == NE_QUEUE_BUSY || r == NE_QUEUE_OFF) {
        pod_toast(TR("Try Again"));
        return;
    }
    rowmenu_upnext_toast(r, after);
}

static void np_on_rowmenu(int row, int act) {
    if (row < 0 || row >= np.rows.n) return;
    int raw = np_display_raw(row);
    if (raw < 0 || raw >= np.rows.n) return;
    ne_row_t copy = np.rows.v[raw];
    if (act == NP_RM_PLAY)
        np_activate_row(row);
    else if (act == NP_RM_REMOVE)
        np_remove_cached_row(row);
    else if (act == NP_RM_DL)
        np_dl_toggle(&copy);
    else if (act == NP_RM_DLCANCEL)
        np_dl_cancel(copy.id);
    else if (act == NP_RM_NEXT || act == NP_RM_AFTER) {
        if (!np_is_song_row(&copy) || np_is_downloads_page()) return;
        int after = act == NP_RM_AFTER ? 1 : 0;
        int qr = ne_queue_add(&copy, 1, after);
        if (qr == NE_QUEUE_PENDING)
            np.qpending = 1;
        else {
            np.qpending = 0;
            np_queue_toast(qr, after);
        }
    }
}

static void np_open_rowmenu(int r) {
    if (np.select || np_move_kind()) return;
    np_card_close();
    if (r < 0 || r >= np.rows.n) return;
    int raw = np_display_raw(r);
    if (raw < 0 || raw >= np.rows.n || !np_is_track_row(&np.rows.v[raw])) return;
    ne_row_t *cur = &np.rows.v[raw];
    int can_queue = ne_queue_refusal() == 0 && np_is_song_row(cur);
    int n = 0, hair = 0;
    memset(np.choices, 0, sizeof np.choices);
    np.menu_row = r;
    if (np_is_cached_page()) {
        np.choices[n++] = (lvl_choice)LVS_CHOICE("Play Now", "rm_ic_pplay", NP_RM_PLAY, 0, 0);
        if (can_queue) {
            np.choices[n++] = (lvl_choice)LVS_CHOICE("Play Next", "rm_ic_next", NP_RM_NEXT, 0, 0);
            np.choices[n++] = (lvl_choice)LVS_CHOICE("Play After", "rm_ic_after", NP_RM_AFTER, 0, 0);
        }
        np.choices[n] = (lvl_choice)LVS_CHOICE("Remove", "pod_ic_remove_red", NP_RM_REMOVE, 0, 0);
        np.choices[n++].red = 1;
    } else if (np_is_downloads_page()) {
        int st = ne_dl_state(cur->id);
        const char *text = "Download", *icon = "rm_ic_dl";
        if (st == NE_DL_QUEUED || st == NE_DL_ACTIVE) {
            text = "Pause Download";
            icon = "pod_ic_pause";
        } else if (st == NE_DL_PAUSED) {
            text = "Resume Download";
            icon = "pod_ic_play";
        } else if (st == NE_DL_FAILED) {
            text = "Retry";
            icon = "rm_ic_dl";
        }
        np.choices[n++] = (lvl_choice)LVS_CHOICE(text, icon, NP_RM_DL, 0, 0);
        np.choices[n++] = (lvl_choice)LVS_CHOICE("Cancel Download", "rm_ic_cxdl", NP_RM_DLCANCEL, 0, 0);
    } else {
        int st = ne_dl_state(cur->id), downloading = 0, cached = ne_cache_lookup(cur->id, (ne_cache_ent_t *)0);
        const char *text = "Download", *icon = "rm_ic_dl";
        np.choices[n++] = (lvl_choice)LVS_CHOICE("Play Now", "rm_ic_pplay", NP_RM_PLAY, 0, 0);
        if (can_queue) {
            np.choices[n++] = (lvl_choice)LVS_CHOICE("Play Next", "rm_ic_next", NP_RM_NEXT, 0, 0);
            np.choices[n++] = (lvl_choice)LVS_CHOICE("Play After", "rm_ic_after", NP_RM_AFTER, 0, 0);
        }
        hair = n > 1;
        if (cached && st == 0) {
            text = "Already downloaded";
            icon = "pod_ic_vsselect";
        } else if (st == NE_DL_QUEUED || st == NE_DL_ACTIVE) {
            text = "Pause Download";
            icon = "pod_ic_pause";
            downloading = 1;
        } else if (st == NE_DL_PAUSED) {
            text = "Resume Download";
            icon = "pod_ic_play";
            downloading = 1;
        } else if (st == NE_DL_FAILED) {
            text = "Retry";
            icon = "rm_ic_dl";
            downloading = 1;
        }
        np.choices[n] = (lvl_choice)LVS_CHOICE(text, icon, NP_RM_DL, 0, 0);
        np.choices[n++].hair = (unsigned char)hair;
        if (downloading)
            np.choices[n++] = (lvl_choice)LVS_CHOICE("Cancel Download", "rm_ic_cxdl", NP_RM_DLCANCEL, 0, 0);
    }
    lvm_sheet(np.choices, n, np_pick_new(NP_PICK_SHEET));
    np.dirty = 1;
}
static void np_explicit_refresh(void) {
    if (!np.win || np.select || np_move_kind()) return;
    np_card_close();
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (kind == NP_ROOT) {
        np.account_loaded = 0;
        np.account_error = 0;
        np.force_refresh = 2;
        int off = np_off();
        np.scroll_req = off;
        np.scroll_req_on = 1;
        np.lookup_keep = 1;
        pod_toast(TR("Refreshing…"));
        np_load(0);
        np.lookup_keep = 0;
        return;
    }
    if (np_is_cache_kind(kind)) {
        np_cached_refresh();
        pod_toast(TR("Refreshed"));
        return;
    }
    if (kind == NP_DOWNLOADS) {
        np_build_downloads_rows();
        np.dirty = 1;
        pod_toast(TR("Refreshed"));
        return;
    }
    int off = np_off();
    np.scroll_req = off;
    np.scroll_req_on = 1;
    np.force_refresh = 2;
    pod_toast(TR("Refreshing…"));
    np_load(0);
}
static void np_on_popup(int row, int act) {
    (void)row;
    if (act == 0)
        nelogin_open();
    else if (act == 1)
        np_explicit_refresh();
    else if (act == 2)
        pod_open_neset();
    else if (act == 3)
        np_clear_cached();
    else if (act == 4)
        np_download_all_rows();
    else if (act >= 7 && act <= 9)
        np_cache_sort_pick(act - 7);
    else if (act == 10)
        np_select_enter(1);
}
static void np_open_popup(void) {
    int n = 0, hair = 0;
    if (np.select || np_move_kind()) return;
    np_card_close();
    memset(np.choices, 0, sizeof np.choices);
    if (np_is_cached_page()) {
        static const char *const skey[3] = {"Recent", "Most Played", "A–Z"};
        int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_CACHED;
        int clear_all = np_is_cache_root_page() && np.cache_count > 0, i;
        if (np_select_available(kind)) np.choices[n++] = (lvl_choice)LVS_CHOICE("Select", "pod_ic_vsselect", 10, 0, 0);
        np.choices[n++] = (lvl_choice)LVS_CHOICE("Refresh Data", "pod_ic_vsrefresh", 1, 0, 0);
        if (!clear_all) np.choices[n++] = (lvl_choice)LVS_CHOICE("Settings", "pod_ic_vssettings", 2, 0, 0);
        if (clear_all) {
            np.choices[n] = (lvl_choice)LVS_CHOICE("Clear All", "pod_ic_remove_red", 3, 0, 0);
            np.choices[n++].red = 1, np.choices[n - 1].hair = (unsigned char)(n > 1);
        }
        hair = n > 0;
        for (i = 0; i < 3; ++i) {
            np.choices[n] = (lvl_choice)LVS_CHOICE(skey[i], (const char *)0, 7 + i, 1 + (np.cache_sort == i), 0);
            np.choices[n++].hair = (unsigned char)(hair && i == 0);
        }
        lvm_card(np.choices, n, np_pick_new(NP_PICK_POPUP));
        return;
    }
    if (np.logged) {
        int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
        int can_dl = np_is_track_kind(kind) && np_search_songs(kind) && kind != NP_CACHED && kind != NP_DOWNLOADS &&
                     np.rows.n > 0;
        int can_sel = np_list_group(kind) < 0 && np_select_available(kind);
        np.choices[n++] = (lvl_choice)LVS_CHOICE("Account", "pod_ic_vsserver", 0, 0, 0);
        np.choices[n++] = (lvl_choice)LVS_CHOICE("Refresh Data", "pod_ic_vsrefresh", 1, 0, 0);
        np.choices[n++] = (lvl_choice)LVS_CHOICE("Settings", "pod_ic_vssettings", 2, 0, 0);
        if (can_sel) np.choices[n++] = (lvl_choice)LVS_CHOICE("Select", "pod_ic_vsselect", 10, 0, 0);
        if (can_dl) np.choices[n++] = (lvl_choice)LVS_CHOICE("Download", "rm_ic_dl", 4, 0, 0);
    } else {
        np.choices[n++] = (lvl_choice)LVS_CHOICE("Scan with NetEase Cloud Music", "pod_ic_netease", 0, 0, 0);
        np.choices[n++] = (lvl_choice)LVS_CHOICE("Settings", "pod_ic_vssettings", 2, 0, 0);
    }
    lvm_card(np.choices, n, np_pick_new(NP_PICK_POPUP));
}
/* ---------------------------------------------------------------------------
 * Cover / icon tiles
 */
static int np_is_icon(const char *s) { return s && (s[0] == 'p' && s[1] == 'o' && s[2] == 'd' && s[3] == '_'); }

static int np_cover_path(const ne_row_t *row, char *path, unsigned cap) {
    if (!row || !row->art[0]) return -1;
    if (np.depth >= 0 && np.depth < NP_FRAMES && np_is_cache_kind(np.stack[np.depth].kind))
        return ne_cached_cover_get(row->art, path, cap);
    return ne_cover_get(row->art, 0, path, cap);
}

static int np_make(int item, unsigned *px) {
    int raw = np_display_raw(item);
    char path[96], url[112];
    int c;
    if (raw < 0 || raw >= np.rows.n || !np.art.tex) return 0;
    const ne_row_t *row = &np.rows.v[raw];
    if (!row->art[0] || np_is_icon(row->art)) return 0;
    c = np_cover_path(row, path, sizeof path);
    if (c == 1) {
        snprintf(url, sizeof url, "file://%s", path);
        return cc_decode(np.win, url, 1, (unsigned)np.art.side, 1, px);
    }
    if (c == 0 || c == -2) {
        np.cover_wait = 2;
        return LVS_PENDING;
    }
    return 0;
}

static void np_art_config(int shape, int side, int radius, int fade) {
    int n = shape == LVL_GRID ? 16 : 24;
    if (side <= 0) {
        np.art.count = 0;
        return;
    }
    if (!np.art.tex || np.art_n != n || np.art_side != side || np.art_radius != radius || np.art_fade != fade) {
        np.art.win = np.win;
        if (!lvs_alloc(&np.art, n, side, radius, fade)) return;
        np.art_n = n, np.art_side = side, np.art_radius = radius, np.art_fade = fade;
    }
    np.art.win = np.win;
    np.art.make = np_make;
    np.art.file = (const char *(*)(int, char *))0;
    np.art.list = (void *)0;
    np.art.order = np.art.keys = (const unsigned *)0;
    np.art.reach = 0;
    np.art.nobuild = 1;
    np.art.still = 0;
    np.art.count = np.m.count;
}

static const unsigned *np_cover(int item, int *state) { return lvs_cover(&np.art, item, state); }

static int np_filter_count(int row) { return row == 0 ? NP_ART_AREA_N : row == 1 ? NP_ART_TYPE_N : NP_ART_INIT_N; }

static int np_filter_value_at(int row, int i) {
    return row == 0 ? np_art_areas[i] : row == 1 ? np_art_types[i] : np_art_initials[i];
}

static int np_filter_value(int code, int *field, int *value) {
    if (code <= 0) return 0;
    int z = code - 1, row = z / NP_ART_FILTER_STRIDE, i = z % NP_ART_FILTER_STRIDE;
    if (row < 0 || row > 2 || i >= np_filter_count(row)) return 0;
    *field = row;
    *value = np_filter_value_at(row, i);
    return 1;
}

static void np_search_cat_pick(int cat) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_SEARCH_RESULTS || cat < 0 || cat >= NP_SEARCH_CAT_N || f->search_cat == cat) return;
    f->search_cat = cat;
    np.search_cat = cat;
    np.search_kb_cat = cat;
    np.search_kb_changed = 0;
    np_load(0);
}

static void np_filter_pick(int field, int value) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_ARTISTS) return;
    if (field == 0) {
        if (f->area == value) return;
        f->area = value;
    } else if (field == 1) {
        if (f->type == value) return;
        f->type = value;
    } else if (field == 2) {
        if (f->initial == value) return;
        f->initial = value;
    } else
        return;
    np_load(0);
}

static void np_cache_sort_pick(int value) {
    if (value < 0 || value >= NP_CACHE_SORT_N || np.cache_sort == value) return;
    unsigned long long *keys = (unsigned long long *)0;
    int keys_n = np_sel_snapshot(&keys);
    np.cache_sort = value;
    np_build_cached_rows();
    np_tiles_drop();
    np_sel_restore(keys, keys_n);
    np.again_off = 0;
    np.again = 1;
    np.dirty = 1;
}

static int np_tap_retry(void) {
    int kind = np.depth >= 0 ? np.stack[np.depth].kind : NP_ROOT;
    if (np_paged_kind(kind) && np.page_error) {
        np_retry_more();
        return 1;
    }
    int ecode = np_visible_error_code();
    if (ecode) {
        if (ecode == NE_AUTH) {
            nelogin_open();
            return 1;
        }
        if (ecode == NE_BLOCKED) {
            nelogin_open_import();
            return 1;
        }
        if (np_account_error_scope() && !np.error_code) {
            int need_loading =
                np.depth > 0 &&
                (np_is_favorites_page() || (np.depth < NP_FRAMES && (np.stack[np.depth].kind == NP_MY_CREATED ||
                                                                     np.stack[np.depth].kind == NP_MY_SUBSCRIBED)));
            np.error_key = 0;
            np.error_code = 0;
            np.account_error = 0;
            np.gen = ++np_seq;
            if (np.gen == 0) np.gen = ++np_seq;
            np.loading = need_loading ? 1 : 0;
            np_request_account();
            np.dirty = 1;
            return 1;
        }
        np.force_refresh = 1;
        np_load(0);
        return 1;
    }
    return 0;
}

static void np_now_play(void) { lvs_player(np.win, -1); }

static int np_on_back(void) {
    if (lvm_up()) {
        lvm_close();
        return RET_OK;
    }
    if (np_move_kind()) {
        np_move_leave(0);
        return RET_OK;
    }
    if (np.select) {
        np_select_enter(0);
        return RET_OK;
    }
    if (np.depth <= 0) {
        lvh_back();
        return RET_OK;
    }
    --np.depth;
    int off = np.stack[np.depth].scroll;
    np.scroll_req = off;
    np.scroll_req_on = 1;
    np_load(0);
    return RET_OK;
}

static int np_on_cancel(void) {
    if (!np_move_kind()) return RET_OK;
    if (ne_export_active()) {
        np_move_leave(1);
        return RET_OK;
    }
    if (ne_export_retry()) np.dirty = 1;
    return RET_OK;
}

static void np_session_reset(int clear) {
    np_lookup_cancel();
    ne_export_cancel();
    if (ne_export_active()) {
        npx.reset = 1;
        if (clear) npx.reset_clear = 1;
        npx.move_close = 0;
        np.move_close = 0;
        np.move_seen = 0;
        np.move_bg = 0;
        return;
    }
    npx.reset = 0;
    npx.reset_clear = 0;
    npx.move_close = 0;
    np.move_close = 0;
    np.move_seen = 0;
    np.move_bg = 0;
    if (ne_export_count() > 0) ne_export_close();
    np_view_reset();
    np_detail_clear();
    np.qpending = 0;
    ne_queue_cancel();
    np_card_close();
    if (clear) {
        np.cache_dirty = 0;
        np.cache_ok = 0;
        np.cache_key[0] = 0;
        ne_list_clear();
        ne_dl_clear();
    }
    if (np.account_pending) ne_api_drop(NE_KIND_ACCOUNT, np.account_gen);
    np.account_pending = 0;
    np.cache_sort = NP_CACHE_SORT_RECENT;
    np.search_cat = NP_SCAT_ARTISTS;
    np.cache_count = 0;
    np.account_loaded = 0;
    np.account_error = 0;
    np.nick[0] = np.uid[0] = 0;
    np.fav_id[0] = 0;
    np.fav_resolve = 0;
    np.fav_prune = 0;
    np.vip = 0;
    np.depth = 0;
    memset(&np.stack[0], 0, sizeof np.stack[0]);
    np.stack[0].kind = NP_ROOT;
    np.stack[0].title_key = 1;
    np.stack[0].area = np.stack[0].type = np.stack[0].initial = -1;
    np_copy(np.stack[0].title, sizeof np.stack[0].title, "NetEase Cloud Music");
    np_load(0);
}

static void np_front_sync(int initial) {
    if (!np.win) return;
    ne_play_retime();
    int logged = ne_api_logged_in() ? 1 : 0;
    unsigned ag = ne_auth_gen();
    if (logged != np.logged || ag != np.auth_gen) {
        int was = np.logged;
        np.logged = logged;
        np.auth_gen = ag;
        np_session_reset(was && !logged);
    } else if (!initial && np.depth == 0) {
        np.lookup_keep = 1;
        int off = np_off();
        np.scroll_req = off;
        np.scroll_req_on = 1;
        np_load(0);
        np.lookup_keep = 0;
    } else if (!initial) {
        np.dirty = 1;
    }
    np_move_sync();
    ne_export_sync();
    ne_dl_focus();
    if (np_likes_step((unsigned)time_now_ms()) && np.win) np.dirty = 1;
}

static void np_dark(void) {
    lvp_dark();
    np_lookup_cancel();
    if (!np.win) return;
    np_cache_flush();
    ne_cache_flush((unsigned)time_now_ms(), 1);
    ne_cover_cancel_queued();
    ne_export_retime();
    ne_dl_retime();
}
static void np_handle_account(ne_result_t *r) {
    if (np.waiting_kind == NE_KIND_ACCOUNT) {
        np.waiting_kind = 0;
        np.req_gen = 0;
    }
    np.account_pending = 0;
    np.account_deadline = 0;
    if (r->code != NE_OK) {
        np.account_error = r->code;
        np.explicit_refresh = 0;
        if (np.loading) np.loading = 0;
        np_update_layout();
        np_update_status();
        np.dirty = 1;
        return;
    }
    np.account_error = 0;
    if (np.explicit_refresh) {
        np.explicit_refresh = 0;
        pod_toast(TR("Refreshed"));
    }
    if (np.uid[0] && strcmp(np.uid, r->uid) != 0) {
        np.fav_id[0] = 0;
        np.fav_resolve = 0;
    }
    np_copy(np.uid, sizeof np.uid, r->uid);
    np_copy(np.nick, sizeof np.nick, r->nick);
    np.vip = r->vip ? 1 : 0;
    np.account_loaded = 1;
    if (np.loading) np_clear_error();
    np_likes_step((unsigned)time_now_ms());
    int acct_kind =
        np.depth > 0 && np.depth < NP_FRAMES &&
        (np_cache_account_kind(np.stack[np.depth].kind) ||
         (np.stack[np.depth].kind == NP_PLAYLIST_TRACKS && np.stack[np.depth].favorites && !np.stack[np.depth].id[0]));
    if (np.loading && acct_kind) {
        np_load(0);
        return;
    }
    np_update_layout();
    np_update_status();
    np.dirty = 1;
}

static int np_main_chart_rank(const char *id) {
    if (!id) return -1;
    if (!strcmp(id, "19723756")) return 0;
    if (!strcmp(id, "3779629")) return 1;
    if (!strcmp(id, "2884035")) return 2;
    if (!strcmp(id, "3778678")) return 3;
    return -1;
}

static void np_filter_rows(ne_rows_t *rows, int kind) {
    if (!rows || !rows->v || !rows->n) return;
    if (kind == NP_CHART_MAIN) {
        int out = 0;
        for (int rank = 0; rank < 4; ++rank) {
            int found = -1;
            for (int i = out; i < rows->n; ++i)
                if (np_main_chart_rank(rows->v[i].id) == rank) {
                    found = i;
                    break;
                }
            if (found < 0) continue;
            if (found != out) {
                ne_row_t tmp = rows->v[out];
                rows->v[out] = rows->v[found];
                rows->v[found] = tmp;
            }
            ++out;
        }
        rows->n = out;
        rows->truncated = 0;
        return;
    }
    if (kind == NP_CHART_OTHER) {
        int out = 0;
        for (int i = 0; i < rows->n; ++i)
            if (np_main_chart_rank(rows->v[i].id) < 0) {
                if (out != i) rows->v[out] = rows->v[i];
                ++out;
            }
        rows->n = out;
        return;
    }
    unsigned char want = kind == NP_MY_CREATED ? NE_ROW_OWNED : kind == NP_MY_SUBSCRIBED ? NE_ROW_SUBSCRIBED : 0;
    if (!want) return;
    int out = 0;
    for (int i = 0; i < rows->n; ++i)
        if (rows->v[i].flags & want) {
            if (out != i) rows->v[out] = rows->v[i];
            ++out;
        }
    rows->n = out;
}

static int np_append_rows(ne_rows_t *add, int kind) {
    if (!add || !add->v || add->n <= 0) return 0;
    np_filter_rows(add, kind);
    int oldn = np.rows.n, room = NE_ROWS_MAX - oldn;
    if (room <= 0 || add->n <= 0) return 0;
    int maxnew = add->n < room ? add->n : room;
    ne_row_t *nv = (ne_row_t *)calloc((unsigned)(oldn + maxnew), sizeof *nv);
    if (!nv) return -1;
    if (oldn && np.rows.v) memcpy(nv, np.rows.v, (unsigned)oldn * sizeof *nv);
    int kept = 0, leftover = 0;
    for (int i = 0; i < add->n; ++i) {
        int dup = 0;
        for (int j = 0; j < oldn + kept; ++j)
            if (!strcmp(nv[j].id, add->v[i].id)) {
                dup = 1;
                break;
            }
        if (dup) continue;
        if (kept >= room) {
            leftover = 1;
            break;
        }
        nv[oldn + kept++] = add->v[i];
    }
    if (!kept) {
        free(nv);
        return 0;
    }
    if (np.rows.v) free(np.rows.v);
    np.rows.v = nv;
    np.rows.n = oldn + kept;
    if (np.rows.n >= NE_ROWS_MAX && (np.page_more || add->truncated || leftover)) {
        np.rows.truncated = 1;
        np.page_more = 0;
    }
    return 0;
}

static int np_request_more(void) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    int kind = np.stack[np.depth].kind;
    if (np.select) return 0;
    if (!np_paged_kind(kind) || !np.page_more || np.loading || np.waiting_kind || np.page_loading_more ||
        np.page_error || np.cache_stale || np.refreshing || np.rows.n >= NE_ROWS_MAX)
        return 0;
    np_frame_t *f = &np.stack[np.depth];
    int scope = np_scope_for_frame(f);
    if (!scope) return 0;
    np.waiting_kind = NE_KIND_ROWS;
    np.req_gen = np.gen;
    np.wait_deadline = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
    np.page_loading_more = 1;
    int r;
    if (kind == NP_ARTISTS)
        r = ne_api_artists(f->area, f->type, f->initial, np.page_offset, np.gen);
    else
        r = ne_api_rows(scope, np_frame_id(f), np.page_offset, np.gen);
    if (r != NE_OK) {
        np.page_loading_more = 0;
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.wait_deadline = 0;
        if (np.cache_hit && (r == NE_NOWIFI || r == NE_NOCLOCK || r == NE_NOCERT))
            np.page_retry_at = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
        else
            np.page_error = r;
    }
    return 1;
}

static void np_retry_more(void) {
    np.page_error = 0;
    np.page_retry_at = 0;
    np_request_more();
    np_update_layout();
    np_update_status();
    np.dirty = 1;
}

static void np_handle_rows(ne_result_t *r) {
    np.wait_deadline = 0;
    int kind = np.stack[np.depth].kind;
    int was_detail_need = np.detail_need_pending;
    np.detail_need_pending = 0;
    if (kind == NP_PLAYLIST_TRACKS && was_detail_need && r->code != NE_OK) {
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.loading = 0;
        np.refreshing = 0;
        np.cache_stale = 0;
        np_set_error(r->code);
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        return;
    }
    np_note_liked_playlist(&r->rows);
    if (np.fav_resolve) {
        np.fav_resolve = 0;
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.loading = 0;
        if (r->code != NE_OK) {
            np_clear_rows();
            np_set_error(r->code);
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            return;
        }
        np_clear_error();
        np_frame_t *f = &np.stack[np.depth];
        if (f->kind == NP_PLAYLIST_TRACKS && f->favorites && np.fav_id[0]) {
            np_copy(f->id, sizeof f->id, np.fav_id);
            np_load(0);
            return;
        }
        np_clear_rows();
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        return;
    }
    if (kind == NP_PLAYLIST_TRACKS && r->code == NE_OK) {
        char pid[NE_ID];
        np_copy(pid, sizeof pid, np.stack[np.depth].id);
        np_detail_take(pid, &r->pl);
    }
    int more = r->rows.more && r->rows.raw_n > 0;
    int next = r->next_offset;
    if (np.page_loading_more) {
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.page_loading_more = 0;
        if (r->code != NE_OK) {
            np.page_error = r->code;
        } else {
            np.page_error = 0;
            int old_off = np.page_offset, old_more = np.page_more;
            unsigned long long *sel_keys = (unsigned long long *)0;
            int sel_keys_n = np_sel_snapshot(&sel_keys);
            int off_before = np_off();
            np.page_offset = next;
            np.page_more = more;
            if (np_append_rows(&r->rows, kind) < 0) {
                np.page_offset = old_off;
                np.page_more = old_more;
                np.page_error = NE_ERR;
                np_sel_restore(sel_keys, sel_keys_n);
            } else {
                np.cache_hit = 0;
                np_cache_defer();
                np_order_sync_ex(0, sel_keys, sel_keys_n);
                np.scroll_restore = off_before;
                np.scroll_restore_on = 1;
            }
        }
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        return;
    }
    if (np.refreshing) {
        np.refreshing = 0;
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.loading = 0;
        int explicit = np.explicit_refresh;
        np.explicit_refresh = 0;
        if (r->code != NE_OK) {
            np.page_loading_more = 0;
            np.cache_stale = 1;
            np.refresh_retry_at = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
            if (explicit)
                np_set_error(r->code);
            else
                np_clear_error();
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            return;
        }
        np.refresh_retry_at = 0;
        int rtrunc = r->rows.truncated;
        np_filter_rows(&r->rows, kind);
        if (r->rows.n >= NE_ROWS_MAX && (more || rtrunc)) {
            r->rows.truncated = 1;
            more = 0;
        }
        if (np_cache_same(&r->rows, more)) {
            ne_rows_free(&r->rows);
            np.cache_hit = 0;
            np.cache_stale = 0;
            np_clear_error();
            np.page_error = 0;
            if (explicit) pod_toast(TR("Refreshed"));
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            return;
        }
        unsigned long long *sel_keys = (unsigned long long *)0;
        int sel_keys_n = np_sel_snapshot(&sel_keys);
        int off_before = np_off();
        np_clear_rows();
        np.rows = r->rows;
        r->rows.v = (ne_row_t *)0;
        r->rows.n = 0;
        r->rows.truncated = 0;
        np.page_offset = next;
        np.page_more = more;
        np.page_error = 0;
        np_clear_error();
        np.cache_first_n = np.rows.n;
        np.cache_first_more = more;
        np.cache_hit = 0;
        np.cache_stale = 0;
        np_order_sync_ex(0, sel_keys, sel_keys_n);
        np.scroll_restore = off_before;
        np.scroll_restore_on = 1;
        np_cache_save();
        if (explicit) pod_toast(TR("Refreshed"));
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        return;
    }
    np.waiting_kind = 0;
    np.loading = 0;
    np.req_gen = 0;
    np.refreshing = 0;
    if (r->code != NE_OK) {
        np.explicit_refresh = 0;
        np_clear_rows();
        np.page_offset = 0;
        np.page_more = 0;
        np.page_error = 0;
        np.cache_first_n = 0;
        np.cache_first_more = 0;
        np.cache_stale = 0;
        np_set_error(r->code);
        np_update_layout();
        np_update_status();
        np.dirty = 1;
        return;
    }
    int explicit = np.explicit_refresh;
    np.explicit_refresh = 0;
    int rtrunc = r->rows.truncated;
    np_clear_rows();
    np.rows = r->rows;
    r->rows.v = (ne_row_t *)0;
    r->rows.n = 0;
    r->rows.truncated = 0;
    np.page_offset = next;
    np.page_more = more;
    np.page_error = 0;
    np_filter_rows(&np.rows, kind);
    if (np.rows.n >= NE_ROWS_MAX && (np.page_more || rtrunc)) {
        np.rows.truncated = 1;
        np.page_more = 0;
    }
    np_clear_error();
    np.cache_first_n = np.rows.n;
    np.cache_first_more = np.page_more;
    np.cache_hit = 0;
    np.cache_stale = 0;
    np_order_sync(0);
    np_cache_save();
    if (explicit) pod_toast(TR("Refreshed"));
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
}

static void np_heading(int s, char out[32]) {
    out[0] = 0;
    if (s >= 0 && s < np.az.nsec) {
        out[0] = (char)np.az.sec_letter[s];
        out[1] = 0;
    }
}

static void np_rail_text(int i, char out[8]) {
    int s = np.m.rail ? np.m.rail[i] : i;
    out[0] = 0;
    if (s >= 0 && s < np.az.nsec) {
        out[0] = (char)np.az.sec_letter[s];
        out[1] = 0;
    }
}

static int np_mark(int item) { return m1_sel_is(&np.sel, item); }

static int np_is_grid_context(void) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    return np_is_grid_kind(kind);
}

static const char *np_trunc_key(int kind) {
    const char *tk = "Showing first 1000 tracks";
    if (np_is_chart_list_kind(kind))
        tk = "Showing first 1000 charts";
    else if (kind == NP_ARTISTS)
        tk = "Showing first 1000 artists";
    else if (kind == NP_REC_PLAYLISTS || kind == NP_MY_CREATED || kind == NP_MY_SUBSCRIBED)
        tk = "Showing first 1000 playlists";
    else if (kind == NP_MY_ALBUMS || kind == NP_ARTIST_ALBUMS)
        tk = "Showing first 1000 albums";
    else if (kind == NP_POD_SUB || kind == NP_POD_HOT)
        tk = "Showing first 1000 podcasts";
    else if (kind == NP_SEARCH_RESULTS && np.depth >= 0 && np.depth < NP_FRAMES) {
        int sc = np.stack[np.depth].search_cat;
        if (sc == NP_SCAT_ARTISTS)
            tk = "Showing first 1000 artists";
        else if (sc == NP_SCAT_ALBUMS)
            tk = "Showing first 1000 albums";
        else if (sc == NP_SCAT_SONGS)
            tk = "Showing first 1000 songs";
        else if (sc == NP_SCAT_PLAYLISTS)
            tk = "Showing first 1000 playlists";
    }
    return tk;
}

static void np_item(int item, lvl_item *out) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int raw = np_display_raw(item);
    if (raw < 0 || raw >= np.rows.n) {
        out->title = "";
        out->sub = "";
        return;
    }
    const ne_row_t *row = &np.rows.v[raw];
    out->title = np.item_title;
    out->sub = np.item_sub;
    out->star = 0;
    out->glyph = (const char *)0;
    out->flags = 0;
    out->marks = (const unsigned *)0;
    out->marks_w = 0;
    out->desc = (const char *)0;
    out->pill = (const char *)0;
    out->pill_icon = (const char *)0;
    out->ring = 0;
    out->badge[0] = out->badge[1] = (const char *)0;
    np_copy(np.item_title, sizeof np.item_title, row->title);
    np_copy(np.item_sub, sizeof np.item_sub, row->sub);
    if (kind == NP_MOVE) {
        out->flags = LVL_ROW_NOHOLD;
        return;
    }
    if (np_menu_kind(kind) || kind == NP_CACHED) {
        out->glyph = np_is_icon(row->art) ? row->art : (kind == NP_CACHED ? "pod_ic_artists" : (const char *)0);
        out->flags = LVL_ROW_NOHOLD;
        return;
    }
    if (kind == NP_DOWNLOADS) {
        int st = ne_dl_state(row->id);
        unsigned got = 0, total = 0;
        np_dl_status(row, np.item_sub, sizeof np.item_sub);
        out->glyph = "pod_ic_netease";
        if (st == NE_DL_ACTIVE || st == NE_DL_PAUSED) {
            ne_dl_progress(row->id, &got, &total);
            if (total > 0)
                out->ring = np_pct(got, total) + 1;
            else if (st == NE_DL_ACTIVE)
                out->ring = -1;
        } else if (st == NE_DL_QUEUED)
            out->ring = -1;
        return;
    }
    if (kind == NP_ARTISTS) {
        out->flags = LVL_ROW_NOHOLD;
        return;
    }
    int is_song = np_is_song_row(row);
    int track_frame = (np_is_track_kind(kind) && kind != NP_DOWNLOADS && kind != NP_MOVE) ||
                      (kind == NP_SEARCH_RESULTS && np_search_songs(kind));
    if (kind == NP_SEARCH_RESULTS && !np_search_songs(kind)) {
        out->flags = LVL_ROW_NOHOLD;
        return;
    }
    if (track_frame && is_song) {
        if (row->kind == NE_ROW_SONG && np_row_star_w(kind, row) > 0) out->star = 1;
        if (np_is_track_kind(kind) && np_is_song_row(row)) {
            if (row->flags & NE_BADGE_VIP) out->badge[0] = "VIP";
            if (row->flags & NE_BADGE_TRIAL) out->badge[1] = "TRIAL";
        }
        return;
    }
    if (np_is_grid_context() && np_list_group(kind) == NP_LIST_PLAYLIST && row->track_count > 0 &&
        row->kind == NE_ROW_PLAYLIST) {
        m1_fmt(np.item_sub, sizeof np.item_sub, TR(row->track_count == 1 ? "%d track" : "%d tracks"),
               (int)row->track_count);
    }
    if (!np_is_track_row(row)) out->flags = LVL_ROW_NOHOLD;
}

static void np_build_model(void) {
    lvl_model *m = &np.m;
    np_frame_t *f = (void *)0;
    int kind = NP_ROOT, group = -1, ecode = 0;
    if (np.depth >= 0 && np.depth < NP_FRAMES) f = &np.stack[np.depth], kind = f->kind;
    group = np_list_group(kind);
    ecode = np_visible_error_code();
    int refreshing = np.explicit_refresh && np.refreshing;
    int loading =
        np.loading || refreshing || (kind == NP_ROOT && np.logged && np.account_pending && !np.account_loaded);
    int isearch = kind == NP_SEARCH_RESULTS;
    int shape = LVL_ROWS, side = 0, tail = LVL_CHEVRON, cols = 0, text_x = 0;
    static const lvl_tool move_tool = {"sg_bar_add", "sg_bar_add_down", "sg_bar_add_off"};
    static const lvl_tool dl_tool = {"sg_bar_dl", "sg_bar_dl_down", "sg_bar_dl_off"};
    static const lvl_tool next_tool = {"sg_bar_next", "sg_bar_next_down", "sg_bar_next_off"};
    static const lvu_nav back = {7, 44, LVNE_BACK, "ah_nav_back", "ah_nav_back_down"},
                         more = {NAV_VIEW_X, NAV_VIEW_W, LVL_MORE, "pod_nav_more", "pod_nav_more_down"},
                         play = {260, 60, LVL_PLAYER, "ah_nav_play", "ah_nav_play_down"},
                         disc = {260, 60, LVL_PLAYER, "ah_nav_np", "ah_nav_np_down"};
    memset(m, 0, sizeof *m);
    memset(&np.eb, 0, sizeof np.eb);
    np.pills_on = 0;
    m->item = np_item;
    m->heading = np_heading;
    m->rail_text = np_rail_text;
    m->empty = "";
    m->foot = "";
    m->air = 24;
    if (isearch)
        snprintf(np.title_buf, sizeof np.title_buf, "%s", TR("Search"));
    else if (f && f->title_key)
        snprintf(np.title_buf, sizeof np.title_buf, "%s", TR(f->title));
    else if (f)
        snprintf(np.title_buf, sizeof np.title_buf, "%s", f->title);
    else
        snprintf(np.title_buf, sizeof np.title_buf, "%s", TR("NetEase Cloud Music"));
    m->title = np.title_buf;

    /* Shape and covers. */
    if (kind == NP_ROOT || kind == NP_REC_L1 || kind == NP_POD_L1 || kind == NP_MY_L1 || kind == NP_CHART_L1 ||
        kind == NP_ART_L1) {
        shape = LVL_NAMES;
        text_x = 58;
        tail = LVL_CHEVRON;
    } else if (kind == NP_CACHED) {
        shape = LVL_ROWS, side = 0, tail = LVL_CHEVRON;
    } else if (kind == NP_DOWNLOADS) {
        shape = LVL_ROWS, side = 0, tail = LVL_MENU;
    } else if (kind == NP_MOVE) {
        shape = LVL_ROWS, side = 0, text_x = 16, tail = LVL_BARE;
    } else if (group >= 0 && np_is_grid_kind(kind)) {
        shape = LVL_GRID, cols = 2, side = GRID_COVER, tail = LVL_BARE;
    } else {
        shape = LVL_ROWS;
        side = LIST_ART;
        if (kind == NP_ARTISTS || kind == NP_CACHED_ALBUMS || np_is_api_menu_kind(kind) ||
            np_is_chart_list_kind(kind) || (kind == NP_SEARCH_RESULTS && !np_search_songs(kind)))
            tail = LVL_CHEVRON;
        else if (np_is_track_kind(kind) || (kind == NP_SEARCH_RESULTS && np_search_songs(kind)))
            tail = LVL_MENU;
        else
            tail = LVL_BARE;
    }
    if (kind == NP_ARTISTS) tail = LVL_CHEVRON;
    m->shape = shape;
    m->cols = cols;
    m->side = side;
    m->tail = tail;
    m->text_x = text_x;
    m->count = np_display_n();
    if (side > 0) {
        np_art_config(shape, side, shape == LVL_GRID ? GRID_R : LIST_R, shape == LVL_ROWS);
        m->cover = np_cover;
        np.art.count = m->count;
    }

    /* Navbar. */
    int nnav = 0;
    np.nav[nnav++] = back;
    if (kind != NP_MOVE) {
        np.nav[nnav++] = more;
        np.nav[nnav++] = isearch ? disc : play;
        m->title_end = NAV_VIEW_X;
    } else {
        m->title_end = 260;
    }
    m->nav = np.nav;
    m->nnav = nnav;
    m->can_edge_pop = np.depth > 0 && !np.select;

    /* Head, filter/segment controls, note and status lines. */
    m->head = isearch ? LVL_COMPACT : LVL_TITLE;
    if (isearch) {
        np.seg_labels[0] = TR(np_search_cat_keys[0]);
        np.seg_labels[1] = TR(np_search_cat_keys[1]);
        np.seg_labels[2] = TR(np_search_cat_keys[2]);
        np.seg_labels[3] = TR(np_search_cat_keys[3]);
        m->seg_labels = np.seg_labels;
        m->seg_count = NP_SEARCH_CAT_N;
        m->seg_at = f && f->search_cat >= 0 && f->search_cat < NP_SEARCH_CAT_N ? f->search_cat : 0;
        np.kb.start_hidden = !np.kb_shown;
        np.kb.hint = TR("Search");
        np.kb.go_word = TR("Search");
        m->kb = &np.kb;
    }
    if (kind == NP_ARTISTS && f) {
        int row, i, ci = 0, vals[3];
        vals[0] = f->area, vals[1] = f->type, vals[2] = f->initial;
        for (row = 0; row < 3; ++row) {
            int n = np_filter_count(row);
            np.frows[row].chips = &np.chips[ci];
            np.frows[row].count = n;
            for (i = 0; i < n; ++i, ++ci) {
                const char *text;
                if (row == 0)
                    text = TR(np_art_area_keys[i]);
                else if (row == 1)
                    text = TR(np_art_type_keys[i]);
                else
                    text = i == 0 ? TR("Popular") : np_art_init_keys[i];
                np.chips[ci].text = text;
                np.chips[ci].id = (short)(1 + row * NP_ART_FILTER_STRIDE + i);
                np.chips[ci].selected = (unsigned char)(np_filter_value_at(row, i) == vals[row]);
            }
        }
        m->filters = np.frows;
        m->filter_count = 3;
    }
    if (!np.select && (np_is_track_kind(kind) || np_is_cache_kind(kind)) && np_search_songs(kind) && kind != NP_MOVE &&
        kind != NP_DOWNLOADS && np.rows.n > 0 && !loading && !np.error_key && !ecode &&
        (kind != NP_CACHED || np.cache_count > 0)) {
        np.pills_on = 1;
        m->pill[0] = TR("Play");
        m->pill[1] = TR("Shuffle");
    }
    if (kind == NP_ROOT) {
        if (loading) {
            snprintf(np.line_buf, sizeof np.line_buf, "%s", TR(refreshing ? "Refreshing…" : "Loading…"));
            m->line = np.line_buf;
            m->line_icon = "@spin";
        } else if (ecode) {
            snprintf(np.line_buf, sizeof np.line_buf, "%s", TR(np_err_key(ecode)));
            m->line = np.line_buf;
        } else if (!np.logged) {
            snprintf(np.line_buf, sizeof np.line_buf, "%s", TR("Sign in to NetEase Cloud Music"));
            m->line = np.line_buf;
        } else if (np.account_loaded) {
            snprintf(np.line_buf, sizeof np.line_buf, "%s · %s", np.nick[0] ? np.nick : TR("Account"),
                     TR(np.vip ? "VIP member" : "Standard"));
            m->line = np.line_buf;
        } else {
            snprintf(np.line_buf, sizeof np.line_buf, "%s", TR("Loading…"));
            m->line = np.line_buf;
            m->line_icon = "@spin";
        }
        if (!np.select) {
            if (ecode) {
                m->pill[0] = TR("Tap to Retry");
                m->pill_icon = "";
                m->pill_light = 1;
            } else if (!np.logged) {
                m->pill[0] = TR("Scan");
                m->pill[1] = TR("Import");
                m->pill_plain = 1;
            }
        }
    } else if (kind == NP_MOVE) {
        const char *target = ne_export_target();
        if (target && target[0]) {
            snprintf(np.line_buf, sizeof np.line_buf, "%s", target);
            m->line = np.line_buf;
        }
        int active = ne_export_active();
        int retry = !active && ne_export_count() > 0 && ne_export_fail_count() > 0;
        if (!np.select && (active || retry)) {
            m->pill[0] = TR(active ? "Cancel" : "Retry");
            m->pill_icon = "";
            m->pill_light = 1;
        }
        if (active && ne_export_count() > 0) {
            int n = ne_export_count(), total = 0, done = 0, i;
            for (i = 0; i < n; ++i) {
                ne_export_row_t row;
                if (!ne_export_row(i, &row)) continue;
                if (row.state == 2)
                    total += 100, ++done;
                else if (row.state == 1)
                    total += row.pct;
                else if (row.state == 3)
                    ++done;
            }
            memset(&np.md, 0, sizeof np.md);
            np.md.title = TR("Moving Songs");
            np.md.sub = target ? target : "";
            snprintf(np.modal_count, sizeof np.modal_count, "%d/%d", done, n);
            np.md.count = np.modal_count;
            np.md.pct = n > 0 ? total * 10 / n : 0;
            np.md.banner = 1;
            m->modal = &np.md;
        }
        if (m->count == 0) m->empty = TR("No Results");
    } else {
        if (loading) {
            snprintf(np.line_buf, sizeof np.line_buf, "%s", TR(refreshing ? "Refreshing…" : "Loading…"));
            if (m->count == 0) {
                m->empty = TR(refreshing ? "Refreshing…" : "Loading…");
                m->spin = 1;
            } else {
                m->line = np.line_buf;
                m->line_icon = "@spin";
            }
        } else if (ecode) {
            if (m->count == 0) {
                snprintf(np.empty_buf, sizeof np.empty_buf, "%s\n%s", TR(np_err_key(ecode)), TR("Tap to Retry"));
                m->empty = np.empty_buf;
                m->empty_ask = LVNE_RETRY;
            }
        } else if (kind == NP_DOWNLOADS && np.dl_summary[0]) {
            m->line = np.dl_summary;
        }
        if (!loading && !ecode && m->count == 0) {
            const char *key = (void *)0;
            if (kind == NP_DOWNLOADS)
                key = "No downloads";
            else if (kind == NP_SEARCH_RESULTS && !(f && f->query[0]))
                key = "Type to search";
            else if (np_is_cache_kind(kind))
                key = "No cached songs";
            else if ((np_is_track_kind(kind) || np_is_api_menu_kind(kind) || np_is_chart_list_kind(kind) ||
                      np_is_cache_kind(kind) || kind == NP_ARTISTS) &&
                     !(np_paged_kind(kind) && (np.page_more || np.page_loading_more || np.page_error)))
                key = "No Results";
            if (key) m->empty = TR(key);
        }
    }

    /* A-Z sections and rail. */
    if (group >= 0 && shape != LVL_GRID && np.az.nsec > 0) {
        m->nsec = np.az.nsec;
        m->start = np.az.sec_start;
        m->hdr = np.az.hdr_h;
        if (np.az.nsec >= 2 && !np.az.norail) {
            m->nrail = np.az.nsec;
            m->rail = np.az_rail;
        }
    }

    /* Notes, paging footer and retry status affordance. */
    np.notes_buf[0] = 0;
    if (kind == NP_CACHED && np.cache_count > 0) {
        char count[48], size[32], line[96];
        m1_fmt(count, sizeof count, TR(np.cache_count == 1 ? "%d song" : "%d songs"), np.cache_count);
        m1_fmt(size, sizeof size, TR("%d MB"), (int)((np.cache_used + 1048575ull) >> 20));
        snprintf(line, sizeof line, "%s · %s", count, size);
        snprintf(np.notes_buf, sizeof np.notes_buf, "%s", line);
        if (np.cache_line[0]) {
            unsigned n = (unsigned)strlen(np.notes_buf);
            snprintf(np.notes_buf + n, sizeof np.notes_buf - n, "\n%s", np.cache_line);
        }
    }
    if (np.rows.truncated && np.rows.n > 0) {
        unsigned n = (unsigned)strlen(np.notes_buf);
        snprintf(np.notes_buf + n, sizeof np.notes_buf - n, "%s%s", n ? "\n" : "", TR(np_trunc_key(kind)));
    }
    if (np.notes_buf[0]) m->notes = np.notes_buf;
    if (np_paged_kind(kind)) {
        if (np.page_error) {
            snprintf(np.foot_buf, sizeof np.foot_buf, "%s · %s", TR(np_err_key(np.page_error)), TR("Tap to Retry"));
            m->foot = np.foot_buf;
            m->foot_ask = LVNE_RETRY;
        } else if (np.page_loading_more) {
            m->foot = TR("Loading…");
        }
    }
    if (!m->foot[0] && kind != NP_ROOT && ecode && m->count > 0) {
        snprintf(np.foot_buf, sizeof np.foot_buf, "%s · %s", TR(np_err_key(ecode)), TR("Tap to Retry"));
        m->foot = np.foot_buf;
        m->foot_ask = LVNE_RETRY;
    }

    if (np.logged && kind != NP_MOVE && kind != NP_SEARCH_RESULTS && !np.select) {
        m->search = TR("Search");
        m->search_id = 2000;
    }

    if (np.select && (np_sel_kind(kind) || kind == NP_MOVE)) {
        m->pill[0] = m->pill[1] = (const char *)0;
        m->pill_icon = (const char *)0;
        m->kb = (const lvk_cfg *)0;
        m->seg_labels = (const char *const *)0;
        m->seg_count = 0;
        m->search = (const char *)0;
        lvs_select(m, &np.head, &np.sel, 0, 0);
        m->mark = np_mark;
        if (np_is_cache_kind(kind)) {
            m->bar[0] = move_tool;
            m->bar_on = np_sel_marked() > 0 ? 1 : 0;
        } else {
            m->bar[0] = dl_tool;
            m->bar[1] = next_tool;
            m->bar_on = np_sel_marked() > 0 ? 3 : 0;
        }
    }
}

static void np_commit(void) {
    if (!np.win || !np.view_ready) return;
    if (!np.dirty && !np.again) return;
    int again = np.again, dir = np.again_dir, off = np.again_off;
    np.dirty = 0;
    np.again = 0;
    np.again_dir = 0;
    np.again_off = 0;
    np_build_model();
    int want_kb = np.m.kb != (void *)0;
    if (again || want_kb != np.kb_view) {
        np.kb_view = want_kb;
        lvl_again_slide(&np.m, off, dir);
        if (want_kb) {
            lvkb_set_text(np.search);
            lvkb_set_go(TR("Search"), np.search[0] != 0);
        }
    } else {
        lvl_changed(1);
    }
}

static int lvne_tick(void) {
    int did = 0;
    unsigned now = (unsigned)time_now_ms();
    if (!ne_play_timer_active()) ne_play_step(now);
    {
        int qafter = 0;
        int qr = ne_queue_take_result(&qafter);
        if (qr) {
            np.qpending = 0;
            np_queue_toast(qr, qafter);
            np.dirty = 1;
            did = 1;
        }
    }
    if (np.account_pending && np.account_deadline && (int)(now - np.account_deadline) >= 0) {
        ne_api_drop(NE_KIND_ACCOUNT, np.account_gen);
        np.account_pending = 0;
        np.account_deadline = 0;
        if (np.waiting_kind == NE_KIND_ACCOUNT) {
            np.waiting_kind = 0;
            np.req_gen = 0;
        }
        np.account_error = NE_ERR;
        if (np.loading) np.loading = 0;
        np.dirty = 1;
        did = 1;
    }
    if (np.account_pending && np.waiting_kind != NE_KIND_ACCOUNT) {
        ne_result_t r;
        while (np.account_pending && ne_api_take_match(NE_KIND_ACCOUNT, np.account_gen, &r)) {
            np_handle_account(&r);
            ne_result_free(&r);
            did = 1;
        }
    }
    np_lookup_step(now);
    if (np.waiting_kind && np.waiting_kind != NE_KIND_ACCOUNT && np.wait_deadline &&
        (int)(now - np.wait_deadline) >= 0) {
        int k = np.waiting_kind;
        ne_api_drop(k, np.req_gen);
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.wait_deadline = 0;
        if (np.fav_resolve) np.fav_resolve = 0;
        if (np.page_loading_more) {
            np.page_loading_more = 0;
            np.page_error = NE_ERR;
        } else if (np.refreshing) {
            np.refreshing = 0;
            np.loading = 0;
            np.cache_stale = 1;
            np.refresh_retry_at = now + NE_PAGE_RETRY_MS;
            if (np.explicit_refresh) {
                np.explicit_refresh = 0;
                np_set_error(NE_ERR);
            }
        } else if (np.loading) {
            np.loading = 0;
            if (np.detail_need_pending) {
                np.detail_need_pending = 0;
                np.cache_stale = 0;
                np_set_error(NE_ERR);
            } else if (np.cache_hit) {
                np.cache_stale = 1;
                np.refresh_retry_at = now + NE_PAGE_RETRY_MS;
                if (np.explicit_refresh) {
                    np.explicit_refresh = 0;
                    np_set_error(NE_ERR);
                }
            } else {
                np.explicit_refresh = 0;
                np_set_error(NE_ERR);
            }
        }
        np.dirty = 1;
        did = 1;
    }
    while (np.waiting_kind) {
        ne_result_t r;
        if (!ne_api_take_match(np.waiting_kind, np.req_gen, &r)) break;
        if (np.waiting_kind == NE_KIND_ACCOUNT)
            np_handle_account(&r);
        else if (np.waiting_kind == NE_KIND_ROWS)
            np_handle_rows(&r);
        ne_result_free(&r);
        did = 1;
    }
    int logged = ne_api_logged_in() ? 1 : 0;
    unsigned ag = ne_auth_gen();
    if (logged != np.logged || ag != np.auth_gen) {
        int was = np.logged;
        np.logged = logged;
        np.auth_gen = ag;
        np_session_reset(was && !logged);
        did = 1;
    }
    np_move_sync();
    if (np_likes_step(now)) did = 1;
    if (np.cover_wait > 0) {
        lvs_retry_pending(&np.art);
        if (--np.cover_wait <= 0) np.cover_wait = 0;
        did = 1;
    }
    unsigned dv = ne_dl_version(), dsv = ne_dl_struct_version();
    if (np.dl_ver != dv || np.dl_struct_ver != dsv) {
        did = 1;
        if (np_is_downloads_page()) {
            if (np.dl_struct_ver != dsv) {
                np_build_downloads_rows();
            } else {
                np.dl_ver = dv;
                np_build_downloads_summary();
            }
            np.dirty = 1;
        } else if (np.depth == 0) {
            int has = ne_dl_count() > 0 ? 1 : 0;
            if (has != np.dl_shown) {
                np_build_root_rows();
                np.dirty = 1;
            } else {
                np.dl_ver = dv;
                np.dl_struct_ver = dsv;
            }
        } else {
            np.dl_ver = dv;
            np.dl_struct_ver = dsv;
        }
        if (np_is_downloads_page() && np.dl_struct_ver != dsv) np.dl_struct_ver = dsv;
    }
    if (np.cache_dirty && (int)(now - np.cache_dirty_ms) >= (int)NE_LIST_SAVE_MS) np_cache_flush();
    if (np.depth >= 0 && np.cache_ok && np.cache_stale && !np.loading && !np.waiting_kind && !np.refreshing &&
        (!np.refresh_retry_at || (int)(now - np.refresh_retry_at) >= 0)) {
        np_frame_t *f = &np.stack[np.depth];
        int kind = f->kind, r;
        np.waiting_kind = NE_KIND_ROWS;
        np.req_gen = np.gen;
        if (kind == NP_ARTISTS)
            r = ne_api_artists(f->area, f->type, f->initial, 0, np.gen);
        else if (kind == NP_PLAYLIST_TRACKS)
            r = ne_api_playlist_detail(f->id, np.uid[0] ? np.uid : (const char *)0, np.gen);
        else
            r = ne_api_rows(np_scope_for_frame(f), np_frame_id(f), 0, np.gen);
        if (r == NE_OK) {
            np.refreshing = 1;
            np.refresh_retry_at = 0;
            np.wait_deadline = now + NE_PAGE_RETRY_MS;
        } else {
            np.waiting_kind = 0;
            np.req_gen = 0;
            np.refresh_retry_at = now + NE_PAGE_RETRY_MS;
        }
        did = 1;
    }
    if (np.depth >= 0 && np_paged_kind(np.stack[np.depth].kind) && np.page_more && !np.loading && !np.waiting_kind &&
        !np.page_loading_more && !np.page_error && (int)(now - np.page_retry_at) >= 0 && !np.cache_stale &&
        !np.refreshing && np.rows.n < NE_ROWS_MAX) {
        int first = 0, last = -1;
        if (np.view_ready) lvl_window(&first, &last);
        if (last < 0 || last + 3 >= np.rows.n) {
            if (np_request_more()) {
                np.dirty = 1;
                did = 1;
            }
        }
    }
    if (np.dirty || np.again) {
        np_commit();
        did = 1;
    }
    return did;
}

static int lvne_work(void) {
    int did = 0;
    if (np.pick_kind && !lvm_up()) np.pick_kind = NP_PICK_NONE;
    if (lvs_layers(&did)) return did;
    if (!np.win) return 0;
    ne_export_retime();
    ne_dl_retime();
    if (lvne_tick()) did = 1;
    if (np.art.tex && np.art.count && lvs_work(&np.art)) did = 1;
    return did;
}

static void lvne_front(void) {
    if (!np.win) return;
    np.visible = 1;
    if (lvs_layers_front()) return;
    if (np.woke) {
        np.woke = 0;
        int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
        if (kind == NP_SEARCH_RESULTS && np.m.kb) {
            lvkb_set_text(np.search);
            lvkb_set_go(TR("Search"), np.search[0] != 0);
            lvl_redraw();
        }
    }
    np_front_sync(0);
    np_commit();
}

static void lvne_act(int what, int arg) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    switch (what) {
    case LVNE_BACK:
        np_on_back();
        break;
    case LVL_PLAYER:
        np_now_play();
        break;
    case LVL_MORE:
        if (np_list_group(kind) >= 0)
            np_card_open();
        else
            np_open_popup();
        break;
    case LVL_OPEN:
        np_activate_row(arg);
        break;
    case LVL_HOLD:
    case LVL_DOTS:
        np_open_rowmenu(arg);
        break;
    case LVL_PICK:
        if (arg == 2000) {
            np.pick_kind = NP_PICK_NONE;
            np_open_search();
        } else if (np.pick_kind == NP_PICK_SORT) {
            np.pick_kind = NP_PICK_NONE;
            if (arg == 100)
                np_view_pick(NP_VIEW_GRID);
            else if (arg == 101)
                np_view_pick(NP_VIEW_LIST);
            else if (arg == 102)
                np_select_enter(1);
            else if (arg == 103)
                np_explicit_refresh();
            else if (arg >= 0 && arg < 4)
                np_vs_sort_pick(arg);
        } else if (np.pick_kind == NP_PICK_POPUP) {
            np.pick_kind = NP_PICK_NONE;
            np_on_popup(0, arg);
        } else if (np.pick_kind == NP_PICK_SHEET) {
            np.pick_kind = NP_PICK_NONE;
            np_on_rowmenu(np.menu_row, arg);
        } else if (np.pick_kind == NP_PICK_QUEUE) {
            np.pick_kind = NP_PICK_NONE;
            if (arg == NP_RM_NEXT || arg == NP_RM_AFTER) np_sel_queue(arg == NP_RM_AFTER ? 1 : 0);
        }
        break;
    case LVL_PILL:
        if (kind == NP_MOVE)
            np_on_cancel();
        else if (kind == NP_ROOT && !np.logged && !np_visible_error_code()) {
            if (arg == 0)
                nelogin_open();
            else if (arg == 1)
                nelogin_open_import();
        } else if (np_visible_error_code())
            np_tap_retry();
        else if (np.pills_on)
            np_play_pill(arg == 1);
        break;
    case LVL_SEG:
        if (kind == NP_SEARCH_RESULTS) np_search_cat_pick(arg);
        break;
    case LVL_FILTER: {
        int field = 0, value = 0;
        if (np_filter_value(arg, &field, &value)) np_filter_pick(field, value);
        break;
    }
    case LVL_MARK:
        if (np.select) np_select_toggle(arg);
        break;
    case LVL_SELALL:
        if (np.select) {
            m1_sel_toggle_all(&np.sel);
            np_select_count_changed();
        }
        break;
    case LVL_SELEND:
        if (np.select) np_select_enter(0);
        break;
    case LVL_BAR:
        np_sel_bar(arg);
        break;
    case LVL_MODAL_CANCEL:
        np_on_cancel();
        break;
    case LVNE_RETRY:
        np_tap_retry();
        break;
    case LVNE_CANCEL:
        np_on_cancel();
        break;
    case LVK_CHANGE:
        if (kind == NP_SEARCH_RESULTS && !np.select) {
            const char *t = lvkb_text();
            if (strcmp(t, np.search)) {
                int was_empty = !np.search[0];
                snprintf(np.search, sizeof np.search, "%s", t);
                lvkb_set_go(TR("Search"), t[0] != 0);
                if (!t[0] && np.stack[np.depth].query[0]) {
                    np.stack[np.depth].query[0] = 0;
                    np.stack[np.depth].title_key = 1;
                    np_load(0);
                } else if (!t[0] || was_empty) {
                    np.dirty = 1;
                }
            }
        }
        break;
    case LVK_GO:
        if (kind == NP_SEARCH_RESULTS && !np.select) {
            const char *t = lvkb_text();
            if (t[0]) {
                np.kb_shown = 0;
                np_search_done(t);
            }
        }
        break;
    case LVK_HIDE:
        np.kb_shown = arg;
        break;
    default:
        lvp_act(what, arg);
        break;
    }
    np_commit();
}

static lvh_park_mode lvne_park(void) {
    if (!np.win) return LVH_PARK_BLOCKED;
    if (lvp_on() || np.depth > 0 || np.select || np_move_kind()) return LVH_PARK_INTERNAL;
    return LVH_PARK_READY;
}

static void lvne_suspend(void) {
    if (!np.win) return;
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    np.saved_off = np.view_ready ? lvl_off() : 0;
    if (kind == NP_SEARCH_RESULTS) {
        snprintf(np.saved_kb, sizeof np.saved_kb, "%s", lvkb_text());
        np.saved_kb_shown = lvkb_shown();
    }
    np.visible = 0;
    np.view_ready = 0;
    np.kb_view = 0;
    np_lookup_cancel();
    np_cache_flush();
    ne_cache_flush((unsigned)time_now_ms(), 1);
    ne_cover_cancel_queued();
    ne_export_retime();
    ne_dl_retime();
    if (lvm_up()) lvm_close();
}

static void lvne_wake(void) {
    if (!np.win) return;
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (kind == NP_SEARCH_RESULTS) {
        snprintf(np.search, sizeof np.search, "%s", np.saved_kb);
        np.kb_shown = np.saved_kb_shown;
        lvkb_sync_layer(&np.kb);
    }
    np.woke = 1;
    np_build_model();
    lvl_give(&np.m, np.saved_off);
    np.kb_view = np.m.kb != (void *)0;
    np.view_ready = 1;
    np.dirty = 0;
    np.again = 0;
}

static void lvne_end(void) {
    if (np.win) {
        np.visible = 0;
        ne_export_retime();
        ne_dl_retime();
        np_lookup_cancel();
        if (!ne_export_active() && ne_export_count() > 0) ne_export_close();
        np_cache_flush();
        if (np.waiting_kind && np.req_gen) ne_api_drop(np.waiting_kind, np.req_gen);
        ne_api_drop(NE_KIND_ROWS, 0);
        ne_cover_cancel_queued();
        if (np.rows.v) ne_rows_free(&np.rows);
        np_detail_clear();
        np_order_free();
        np.qpending = 0;
        ne_queue_cancel();
        m1_sel_free(&np.sel);
        lvs_free(&np.art);
        np_seq++;
    }
    memset(&np, 0, sizeof np);
}

static int lvne_begin(void *win) {
    int export_active = ne_export_active();
    memset(&np, 0, sizeof np);
    np.win = win;
    np.visible = 1;
    np.art.win = win;
    az_prefs(&np.az);
    lvkb_config(&np.kb, TR("Search"), TR("Search"), KB_MAX, 0);
    if (export_active) {
        np.move_seen = 1;
        if (npx.move_close)
            np.move_close = 1;
        else
            np.move_bg = 1;
        ne_export_retime();
    } else {
        npx.move_close = 0;
        if (ne_export_count() > 0) ne_export_close();
    }
    np_view_reset();
    np.logged = ne_api_logged_in() ? 1 : 0;
    np.auth_gen = ne_auth_gen();
    if (np.logged) ne_list_owner_get(np.uid, sizeof np.uid);
    np.sel.can = np_sel_can;
    np.sel.ctx = (void *)0;
    np.depth = 0;
    np.stack[0].kind = NP_ROOT;
    np.stack[0].title_key = 1;
    np.stack[0].area = np.stack[0].type = np.stack[0].initial = -1;
    np_copy(np.stack[0].title, sizeof np.stack[0].title, "NetEase Cloud Music");
    np_load(0);
    np_front_sync(1);
    np_build_model();
    lvl_give(&np.m, 0);
    np.kb_view = np.m.kb != (void *)0;
    np.view_ready = 1;
    np.dirty = 0;
    np.again = 0;
    return 0;
}

int nemusic_active(void) { return np.win != 0; }

int nemusic_visible(void) { return np.win != 0 && np.visible && lvh_is_top() && !lvp_on(); }

int nemusic_open(void) {
    static const lvh_page page = {
        .name = "LVGL NetEase",
        .view = &lvl_view,
        .begin = lvne_begin,
        .act = lvne_act,
        .work = lvne_work,
        .front = lvne_front,
        .leave = lvs_leave,
        .end = lvne_end,
        .dark = np_dark,
        .park = lvne_park,
        .suspend = lvne_suspend,
        .wake = lvne_wake,
        .player = 1,
    };
    if (np.win) {
        if (lvh_open(&page) == 0) return 0;
        return -1;
    }
    return lvh_open(&page) ? -1 : 0;
}

int nemusic_open_lookup(const char *song_id, int artist, const char *fallback_title) {
    if (!song_id || !song_id[0]) return 0;
    np_lookup_cancel();
    if (nemusic_open() < 0) return 0;
    np.lookup_target = artist ? NP_LOOKUP_ARTIST : NP_LOOKUP_ALBUM;
    np.lookup_gen = ++np_seq;
    if (!np.lookup_gen) np.lookup_gen = ++np_seq;
    np.lookup_deadline = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
    np_copy(np.lookup_title, sizeof np.lookup_title, fallback_title ? fallback_title : "");
    int r = ne_api_lookup_song(song_id, np.lookup_gen);
    if (r != NE_OK) {
        np_lookup_cancel();
        pod_toast(TR(np_err_key(r)));
        return 1;
    }
    return 1;
}
