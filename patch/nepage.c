/* NetEase Cloud Music browse pages (patch/nepage.c, docs/modules/netease.md "Browsing"): the main window m1plus_nemusic, its eight-frame levels, the root
 * account / recommendations / podcasts / My Music entries, API lists through patch/neapi.c and the row sheet's Play Now / Like actions. The stock list holds one
 * view the payload paints in EVT_AFTER_PAINT; every API result is taken by the 250 ms page timer on the UI thread and ignored once the page or level is gone. */
#include "offsets.inc"
#include "stock.h"
#include "common.h"
#include "home.h"
#include "i18n.h"
#include "grid.h"
#include "favset.h"
#include "libsrc.h"
#include "keyboard.h"
#include "nerowmenu.h"
#include "upnext.h"
#include "covercache.h"
#include "viewsort.h"
#include "azlist.h"
#include "selmode.h"
#include "lift.h"
#include "fnv.h"
#include "necover.h"
#include "neaudio.h"
#include "nedl.h"
#include "neapi.h"
#include "nelist.h"
#include "neplay.h"
#include "nelogin.h"
#include "neexport.h"
#include "lupick.h"
#include "nepage.h"

#define NE_PAGE_MS 250u
#define NE_LIST_TTL_S 300u
#define NE_LIST_SAVE_MS 2000u
#define NE_PAGE_RETRY_MS 30000u
#define NP_ROW_H POD_ROW_H
#define NP_TRACK_H LIST_ROW_H
#define NP_TOP_MENU 60
#define NP_TOP_ROOT 80
#define NP_TOP_UNLOGGED 220
#define NP_TOP_TRACKS SG_TOP
#define NP_W 320
#define NP_MOVE_MAX 2048
#define NP_ICON 24
#define NP_ICON_X 16
#define NP_COVER 40
#define NP_COVER_X 8
#define NP_TEXT_X 56
#define NP_TEXT_END RM_MORE_RIGHT
#define NP_BOTTOM 24
#define NP_FRAMES 8
#define NP_TILES 40
#define NP_ROW_LIKED 0x40
#define NP_WRITE_TIMEOUT_MS 15000u
#define NP_PAGE_NEAR 240
#define NP_FOOTER_H 24
#define NP_GRID_TILES 12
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
#define NP_CHIP_ON 0xff2e2c2cu /* #2C2C2E: the raised pill behind a selected artist filter chip */
#define NP_SEARCH_CHIP_BG 0xff1e1c1cu /* #1C1C1E: the search field and unselected chip pills */
#define NP_SEARCH_CHIP_ON 0xffeae5e5u /* #E5E5EA: the selected chip pill, as m1plus Search */
#define NP_SEARCH_SEP_BG 0xff2e2c2cu /* #2C2C2E: the line under the search chips */
/* The fixed NetEase search chip strip starts at the top of the content view (window y 50): pills y 0..26, line y 32, rows y 34 (window 84). */
#define NP_SEARCH_CHIPS_Y 0
#define NP_SEARCH_CHIPS_H 30
#define NP_SEARCH_CHIP_Y 0
#define NP_SEARCH_CHIP_H 26
#define NP_SEARCH_CHIP_R 13
#define NP_SEARCH_CHIP_X 12
#define NP_SEARCH_CHIP_PAD 12
#define NP_SEARCH_CHIP_GAP 6
#define NP_SEARCH_SEP_Y 32
#define NP_SEARCH_LIST_Y 34
#define NP_ADD_TOP (SG_TITLE_H + 8) /* Add Songs: the large "Add to <name>" title above the rows (no chips or pills) */
enum { NP_SCAT_ARTISTS, NP_SCAT_ALBUMS, NP_SCAT_SONGS, NP_SCAT_PLAYLISTS };
#define NP_SEARCH_CAT_N 4

enum { NP_LIST_PLAYLIST, NP_LIST_ALBUM, NP_LIST_SONG, NP_LIST_N };
enum { NP_VIEW_GRID, NP_VIEW_LIST };
/* The NetEase card's action slots (tools/pod_ui.py build_nemusic_page): Select and Add/Remove My Albums. */
#define NP_VS_SELECT VS_SEARCH
#define NP_VS_ALBUM VS_SELECT
enum { NP_CARD_CLOSED = 0, NP_CARD_VIEW, NP_CARD_ACTIONS, NP_CARD_PRIVACY, NP_CARD_PRIVACY_INFO };
enum {
    NP_WRITE_CREATE_OP = 1,
    NP_WRITE_DELETE_OP,
    NP_WRITE_UNSUB_OP,
    NP_WRITE_COLLECT_OP,
    NP_WRITE_META_OP,
    NP_WRITE_INFO_DEL_OP
};
enum { NP_PI_NAME = 0, NP_PI_DESC, NP_PI_TAGS, NP_PI_PRIVACY, NP_PI_DELETE, NP_PI_N };
enum { NP_EDIT_SEL = 0, NP_EDIT_MODE_DEL, NP_EDIT_ROW_DEL, NP_EDIT_ADD_SONG };
enum { NP_RO_NONE = 0, NP_RO_REQUEST, NP_RO_READBACK };
enum { NP_RO_CTX_MANAGE = 1, NP_RO_CTX_EDIT, NP_RO_CTX_SORT };
enum {
    NP_SORT_MANUAL = 0,
    NP_SORT_NEWEST,
    NP_SORT_OLDEST,
    NP_SORT_TITLE,
    NP_SORT_ALBUM,
    NP_SORT_ARTIST,
    NP_SORT_UNAVAIL,
    NP_SORT_N
};
enum { NP_LIFT_NONE = 0, NP_LIFT_EDIT, NP_LIFT_MANAGE };
#define NP_FLOAT_BG SG_FLOAT_BG
#define NP_DETAIL_TEXT_MAX (NE_DESC_MAX + 1)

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
    NP_MOVE,
    NP_PLAYLIST_INFO,
    NP_PLAYLIST_SORT
};

typedef struct {
    int kind, title_key;
    char id[NE_ID], title[NE_TITLE], query[KB_MAX + 1];
    int scroll;
    int area, type, initial;
    int search_cat;
    int from_my_albums;
    int favorites;
    int owned; /* a playlist the signed-in user owns: its tracks can be removed */
    int subscribed, privacy, liked; /* playlist detail metadata/source flags (NP_PLAYLIST_TRACKS) */
    int pick; /* NP_MY_CREATED used as the Add to Playlist target picker */
    char add_pid[NE_ID], add_name[NE_TITLE]; /* NP_SEARCH_RESULTS used as the Add Songs search page */
    char cache_artist[NE_SUB], cache_album[NE_SUB];
} np_frame_t;

/* NetEase artist filter rows (patch/nepage.c): value keys; the paint and hit tests share the measured geometry. */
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
/* Pending actions that must survive the NetEase window being destroyed and reopened. */
static struct {
    int clear, reset, reset_clear, move_close;
} npx __attribute__((section(".scratch")));

static struct {
    void *win, *list_w, *sv, *view, *status, *spin, *title, *big, *fade, *st_title, *st_sub, *st_badge, *st_chip_on,
        *st_chip_off, *st_value, *st_search, *st_search_hint, *st_schip, *st_schip_on, *st_gtitle, *st_gsub;
    void *btn_play, *btn_shuffle, *btn_more, *btn_listplus, *btn_scan, *btn_import, *np_btn, *ne_select;
    void *btn_return, *btn_selall, *ne_bar, *ne_dl, *ne_next, *ne_after, *ne_pladd, *ne_pldel, *ne_move, *ne_cancel;
    void *ne_manage_bar, *ne_manage_act, *ne_edit_bar, *ne_edit_del, *ne_edit_add;
    void *sfield, *sfield_text, *sfield_hint, *sfield_clear;
    nerowmenu_t rm, popup;
    void *add_plus, *add_done; /* the Add Songs row marks (sg_padd white, sg_pdone grey) */
    void *handle; /* Edit/Manage reorder handle bitmap (sg_handle, SG_HANDLE_RGB) */
    m1_lift_t lift;
    int lift_ctx, lift_base;
    m1_sel_t sel;
    int select;
    int manage; /* playlist Manage mode: 1 Created Playlists, 2 Subscribed Playlists */
    int edit_mode; /* playlist detail Edit mode (m1_sel chrome + ne_edit_bar) */
    char edit_pid[NE_ID];
    int edit_info; /* 1 when np.detail is fresh for edit_pid */
    char (*edit_snapshot)[NE_ID]; /* complete detail trackIds snapshot copied while editing */
    int edit_snapshot_n;
    char (*edit_marks)[NE_ID]; /* marks saved while the Add Songs page is over Edit */
    int edit_marks_n;
    int edit_restore; /* 1 after write: re-enter Edit with marks cleared; 2: with edit_marks kept by id */
    int add_from_edit; /* Add Songs opened from Edit (Back restores Edit and marks) */
    int add_open_pending; /* Add Songs requested: waiting for a forced detail snapshot */
    char (*add_have)[NE_ID]; /* Add Songs membership snapshot copied from the complete detail ids */
    int add_n;
    int scroll_restore, scroll_restore_on;
    int addrow_down;
    int edit_origin; /* NP_EDIT_* */
    int edit_fail_code;
    int card_mode; /* NP_CARD_*: 0 closed, 1 view-sort, 2 list-plus actions, 3 Public/Private */
    char create_name[64]; /* New Playlist name between the keyboard and the privacy card */
    int write_kind, write_op, write_pick, write_privacy, write_collect, write_row;
    unsigned write_gen, write_deadline;
    char write_pid[NE_ID], write_text[NP_DETAIL_TEXT_MAX];
    char (*write_ids)[NE_ID];
    unsigned char *write_res; /* batch writes: per id 0 pending, 1 accepted, 2 failed */
    int write_n, write_pos, write_failed, write_fail_code;
    int po_phase, po_ctx, po_moved, po_from, po_to; /* playlist/track order write pending */
    unsigned po_gen, po_deadline;
    char po_pid[NE_ID];
    char (*po_ids)[NE_ID];
    int po_n;
    char (*manage_keep)[NE_ID]; /* failed Manage ids: marks restored after a list refresh */
    int manage_keep_n;
    ne_rows_t sort_back; /* detail track rows saved while the Sort page is open */
    int sort_back_valid;
    const char **sort_keys;
    unsigned *sort_at;
    unsigned char *sort_miss;
    int sort_n, sort_row;
    ne_playlist_info_t detail; /* current playlist detail metadata/snapshot */
    char detail_pid[NE_ID];
    int detail_fresh; /* metadata came from a detail response this session */
    int detail_need_pending; /* forced detail refresh for a cache hit keeps cached rows on failure */
    int cache_detail_flags; /* M1NL4 detail flags written with the current detail cache */
    int detail_refreshing; /* background detail refresh after an accepted write */
    int edit_newpick; /* the batch add after creating a playlist from the picker: close the picker on success */
    char (*pick_ids)[NE_ID]; /* Add to Playlist: selected song ids while the target picker is open */
    int pick_n;
    int edit_active, edit_add, edit_failed, edit_favorites, edit_batch;
    char edit_target[NE_ID], edit_src_id[NE_ID];
    char (*edit_ids)[NE_ID];
    int edit_n, edit_pos, edit_src_kind, edit_src_cat, edit_src_qlen;
    unsigned edit_gen, edit_at, edit_src_qhash;
    vs_t vs;
    az_t az;
    int az_ok;
    int lview[NP_LIST_N], lsort[NP_LIST_N], lrev[NP_LIST_N];
    unsigned *order;
    int order_n;
    const char **ord_key, **ord_tkey;
    int ord_field, ord_group, ord_sort, ord_rev;
    grid_t g, gg;
    int gt_lo, gt_hi;
    void *chev;
    ne_rows_t rows;
    np_frame_t stack[NP_FRAMES];
    int depth;
    unsigned gen, req_gen, timer, timer_ms, auth_gen;
    int waiting_kind, loading, account_pending, account_loaded, logged, vip;
    const char *error_key;
    char uid[NE_ID], nick[96];
    char fav_id[NE_ID];
    int fav_resolve, fav_prune;
    int press, down, retry_down;
    m1_tap_t tap;
    int title_on, noscroll, dirty;
    char search[KB_MAX + 1];
    int search_cat;
    int like_wait, like_idx[8], nlike_idx;
    int qpending;
    int album_sub_pending;
    unsigned album_sub_gen, album_sub_at;
    int album_unsub_pending;
    unsigned album_unsub_gen, album_unsub_at;
    unsigned account_gen, account_deadline, wait_deadline;
    int cover_wait;
    int page_offset, page_more, page_loading_more, page_error;
    unsigned page_retry_at, refresh_retry_at, dl_ver, dl_struct_ver;
    int dl_shown;
    int refreshing, cache_stale, cache_first_n, cache_first_more, cache_ok, cache_hit, cache_pick, force_refresh,
        cache_dirty, dark;
    unsigned cache_dirty_ms;
    char cache_key[NE_LIST_KEY_MAX];
    int filter_down, search_down;
    int cache_sort, cache_count;
    int art_area_x[NP_ART_AREA_N], art_area_w[NP_ART_AREA_N];
    int art_type_x[NP_ART_TYPE_N], art_type_w[NP_ART_TYPE_N];
    int art_init_x[NP_ART_INIT_N], art_init_w[NP_ART_INIT_N];
    unsigned char art_area_row[NP_ART_AREA_N];
    unsigned char art_type_row[NP_ART_TYPE_N];
    unsigned char art_init_row[NP_ART_INIT_N];
    int art_area_rows, art_type_rows, art_init_rows, art_layout_ready;
    int search_cat_x[NP_SEARCH_CAT_N], search_cat_w[NP_SEARCH_CAT_N];
    int search_chip_end, search_chip_sx, search_chip_down, search_chip_dx, search_chip_sx0, search_chip_drag;
    int search_layout_ready;
    int pill_y;
    unsigned likes_ver;
    int move_seen, move_close, move_bg, move_root;
} np __attribute__((section(".scratch")));

static void np_filter_rows(ne_rows_t *rows, int kind);
static void np_load(int keep);
static void np_push(int kind, int title_key, const char *title, const char *id);
static void np_push_playlist(const char *title, const char *id, unsigned char flags, int owned_known);
static int np_favorites_prune(void);
static int neg_tick(const void *timer);
static void np_redraw(void);
static int np_request_more(void);
static void np_retry_more(void);
static void np_search_done(const char *text);
static void np_open_search(void);
static void np_search_chip_reveal(int cat);
static int np_on_back(void *ctx, void *e);
static void np_cache_sort_pick(int value);
static void np_order_free(void);
static void np_card_close(void);
static void np_show_sort_controls(void);
static void np_lift_end_ui(void);
static void np_update_layout(void);
static void np_update_status(void);
static void np_title_update(void);
static void np_order_sync(int reset_scroll);
static void np_select_enter(int on);
static void np_select_toggle(int row);
static int np_sel_can(void *ctx, int i);
static int np_sel_kind(int kind);
static int np_select_available(int kind);
static int np_can_remove_playlist(void);
static void np_sel_sync_actions(void);
static void np_sel_queue(int after);
static void np_pick_free(void);
static void np_pick_playlists(void);
static void np_pick_target(const ne_row_t *row);
static void np_edit_free(void);
static void np_edit_start(const char *pid, char (*ids)[NE_ID], int n, int add, int favorites);
static void np_edit_finish(void);
static void np_edit_tick(void);
static void np_invalidate_playlist_cache(const char *id);
static void np_invalidate_playlist_lists(void);
static void np_queue_toast(int r, int after);
static int np_row_liked(const ne_row_t *row);
static int np_is_addable_album_page(void);
static int np_is_my_album_page(void);
static void np_download_all_rows(void);
static void np_add_album(void);
static void np_remove_album(void);
static int np_toggle_like(int r);
static void np_dl_toast_add(int added, const ne_row_t *row);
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
static int np_on_cancel(void *ctx, void *e);
static int np_is_pick(void);
static int np_display_n(void);
static void np_nav_sync(void);
static void np_open_list_actions(void);
static void np_create_start(void);
static void np_create_privacy(int privacy);
static void np_manage_enter(int kind_created);
static void np_manage_leave(void);
static void np_manage_act(void);
static int np_write_busy(void);
static void np_write_fail(int code);
static void np_write_done(void);
static void np_write_cancel(void);
static void np_pick_close(void);
static void np_pick_insert_created(const char *pid, const char *name);
static void np_list_insert_created(const char *pid, const char *name);
static void np_manage_rows_loaded(void);
static void np_manage_auto_more(void);
static void np_manage_changed(void);
static void np_manage_sync(void);
static void np_manage_finish(void);
static void np_manage_send_next(void);
static void np_manage_remove_succeeded(void);
static void np_manage_request_refresh(void);
static void np_write_tick(unsigned now);
static void np_edit_start_newpick(const char *pid, char (*ids)[NE_ID], int n);
static void np_create_name_done(const char *text);
static void np_detail_clear(void);
static int np_detail_fresh_for(const char *pid);
static void np_detail_take(const char *pid, ne_playlist_info_t *pl);
static int np_detail_need(void);
static int np_detail_flags(const np_frame_t *f);
static int np_detail_rejects(const char *pid);
static int np_detail_editable(const char *pid);
static void np_detail_request_bg(void);
static void np_info_open(const char *pid, const char *name);
static int np_info_row(int row);
static void np_info_edit(int row);
static void np_info_fill_rows(void);
static void np_collect_toggle(int collect);
static int np_is_info_kind(int k);
static int np_detail_liked(const np_frame_t *f);
static int np_is_favorites_page(void);
static void np_info_name_done(const char *text);
static void np_info_desc_done(const char *text);
static void np_info_tags_done(const char *text);
static void np_info_meta_send(int row, int op, const char *text, int privacy);
static void np_info_delete_send(void);
static void np_info_privacy_send(int privacy);
static void np_edit_mode_enter(void);
static void np_edit_mode_leave(void);
static void np_edit_delete_marked(void);
static void np_edit_add_open(void);
static void np_add_songs_open(const char *pid, const char *name);
static void np_add_songs_close(void);
static void np_add_have_free(void);
static void np_edit_restore_pending(void);
static void np_edit_chrome_hide(void);
static void np_edit_cancel(void);
static void np_edit_snapshot_clear(void);
static void np_edit_snapshot_sync(void);
static void np_edit_marks_clear(void);
static void np_edit_marks_capture(void);
static void np_edit_setup_selection(int mode);
static void np_add_cleanup(void);
static int np_empty_add_row(void);
static int np_add_active(void);
static int np_can_remove_row_playlist(void);
static void np_edit_start_mode_del(const char *pid, char (*ids)[NE_ID], int n);
static void np_edit_start_row_del(const char *pid, const char *id);
static void np_edit_start_add_song(const char *pid, const char *id);
static int np_add_has(const char *id);
static int np_is_sort_kind(int k);
static int np_manage_reorder_on(void);
static int np_edit_reorder_on(void);
static int np_manage_sortable_row(int r);
static int np_row_has_handle(int r);
static int np_lift_begin(int r, void *e);
static void np_lift_drop_event(void *e);
static void np_manage_reorder_drop(int from, int to);
static void np_edit_reorder_drop(int from, int to);
static void np_sort_open(void);
static void np_sort_pick(int row);
static int np_sort_compute(int row, const char (*old_ids)[NE_ID], int n, char (*new_ids)[NE_ID]);
static void np_sort_fill_rows(void);
static void np_sort_back(void);
static int np_sort_has_snapshot(void);
static void np_manage_rows_appended(void);
static const char *np_po_fail_key(int code, int list);
static void np_po_clear(void);
static void np_po_drop(void);
static void np_po_rollback(void);
static void np_po_cancel(int rollback);
static void np_po_fail(int code, int drop_job);
static void np_po_tick(unsigned now);
static void np_sort_order_apply(ne_result_t *r);
static void np_handle_paint(void *canvas, int y);
static void np_paint_float_row(void *canvas, int r, int y, int off, int kind, int h, int side, int ixr, int tx);

static const char *np_art_init_label(int i) { return i == 0 ? TR(np_art_init_keys[i]) : np_art_init_keys[i]; }
static const char *np_art_group_label(const char *const *keys, int init, int i) {
    return init ? np_art_init_label(i) : TR(keys[i]);
}

/* Wrap one filter group into the 5..315 column; multi-chip fill lines share their leftover width, lone chips stay compact. */
static int np_art_layout_group(const char *const *keys, int init, int n, int pad, int fill, int *xs, int *ws,
                               unsigned char *rows) {
    void *style = np.st_chip_on ? np.st_chip_on : (np.st_chip_off ? np.st_chip_off : np.st_badge);
    int row = 0, x = NP_ART_LEFT;
    for (int i = 0; i < n; ++i) {
        const char *label = np_art_group_label(keys, init, i);
        int tw = style ? m1_text_wn(style, 0, label, (unsigned)strlen(label)) : (int)strlen(label) * 8;
        int w = tw + pad;
        if (w > NP_ART_RIGHT - NP_ART_LEFT) w = NP_ART_RIGHT - NP_ART_LEFT;
        if (w < 0) w = 0;
        if (x > NP_ART_LEFT && x + w > NP_ART_RIGHT) {
            ++row;
            x = NP_ART_LEFT;
        }
        xs[i] = x;
        ws[i] = w;
        rows[i] = (unsigned char)row;
        x += w + NP_ART_CHIP_GAP;
    }
    if (fill) {
        for (int i = 0; i < n;) {
            int start = i, end = i;
            while (end + 1 < n && rows[end + 1] == rows[start]) ++end;
            int count = end - start + 1;
            int extra = NP_ART_RIGHT - (xs[end] + ws[end]);
            if (count > 1 && extra > 0) {
                int base = extra / count, rem = extra % count, cx = NP_ART_LEFT;
                for (int j = start; j <= end; ++j) {
                    ws[j] += base + (j - start < rem ? 1 : 0);
                    xs[j] = cx;
                    cx += ws[j] + NP_ART_CHIP_GAP;
                }
            }
            i = end + 1;
        }
    }
    return row + 1;
}

/* Measure the localized chips with the hidden 16 px filter style and wrap all three groups into the 5..315 column. */
static void np_art_layout_chips(void) {
    np.art_area_rows = np_art_layout_group(np_art_area_keys, 0, NP_ART_AREA_N, NP_ART_PACK_PAD, 1, np.art_area_x,
                                           np.art_area_w, np.art_area_row);
    np.art_type_rows = np_art_layout_group(np_art_type_keys, 0, NP_ART_TYPE_N, NP_ART_PACK_PAD, 1, np.art_type_x,
                                           np.art_type_w, np.art_type_row);
    np.art_init_rows = np_art_layout_group(np_art_init_keys, 1, NP_ART_INIT_N, NP_ART_CHIP_PAD, 0, np.art_init_x,
                                           np.art_init_w, np.art_init_row);
    np.art_layout_ready = 1;
}

static void np_art_layout_ensure(void) {
    if (!np.art_layout_ready) np_art_layout_chips();
}

/* One horizontally scrolling row of content-width search chips, as m1plus Search lays them out. */
static void np_search_layout_chips(void) {
    void *style = np.st_schip ? np.st_schip : (np.st_chip_on ? np.st_chip_on : np.st_badge);
    int x = NP_SEARCH_CHIP_X;
    for (int i = 0; i < NP_SEARCH_CAT_N; ++i) {
        const char *label = TR(np_search_cat_keys[i]);
        int tw = style ? m1_text_wn(style, 0, label, (unsigned)strlen(label)) : (int)strlen(label) * 8;
        int w = tw + 2 * NP_SEARCH_CHIP_PAD;
        np.search_cat_x[i] = x;
        np.search_cat_w[i] = w;
        x += w + NP_SEARCH_CHIP_GAP;
    }
    np.search_chip_end = x - NP_SEARCH_CHIP_GAP + NP_SEARCH_CHIP_X;
    int max = np.search_chip_end > NP_W ? np.search_chip_end - NP_W : 0;
    if (np.search_chip_sx > max) np.search_chip_sx = max;
    if (np.search_chip_sx < 0) np.search_chip_sx = 0;
    np.search_layout_ready = 1;
}

static void np_search_layout_ensure(void) {
    if (!np.search_layout_ready) np_search_layout_chips();
}

enum { NP_CACHE_SORT_RECENT = 0, NP_CACHE_SORT_PLAYED, NP_CACHE_SORT_AZ, NP_CACHE_SORT_N };

static void np_copy(char *d, unsigned cap, const char *s) {
    unsigned n = 0;
    if (!cap) return;
    if (!s) s = "";
    while (s[n] && n + 1 < cap) d[n] = s[n], ++n;
    d[n] = 0;
}

static int np_is_cache_kind(int k) { return k == NP_CACHED || k == NP_CACHED_ALBUMS || k == NP_CACHED_TRACKS; }
static int np_is_cache_group_kind(int k) { return k == NP_CACHED || k == NP_CACHED_ALBUMS; }
static int np_move_kind(void) { return np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_MOVE; }
static int np_is_pick(void) { return np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].pick; }
static int np_add_active(void) {
    return np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_SEARCH_RESULTS &&
           np.stack[np.depth].add_pid[0];
}
static int np_display_n(void) { return np.rows.n + (np_is_pick() ? 1 : 0); }
static int np_is_track_kind(int k) {
    return k == NP_REC_DAILY || k == NP_POD_PROGRAMS || k == NP_MY_RECENT || k == NP_PLAYLIST_TRACKS ||
           k == NP_ALBUM_TRACKS || k == NP_CACHED_TRACKS || k == NP_DOWNLOADS || k == NP_ARTIST_SONGS ||
           k == NP_SEARCH_RESULTS || k == NP_MOVE;
}
static int np_is_info_kind(int k) { return k == NP_PLAYLIST_INFO; }
static int np_is_sort_kind(int k) { return k == NP_PLAYLIST_SORT; }
static int np_detail_liked(const np_frame_t *f) {
    if (!f || f->kind != NP_PLAYLIST_TRACKS) return 0;
    return f->liked || f->favorites || (f->id[0] && np.fav_id[0] && !strcmp(f->id, np.fav_id)) ||
           (f->id[0] && np_detail_fresh_for(f->id) && np.detail.liked);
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

static int np_can_remove_playlist(void) {
    if (!np.logged || np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_TRACKS || !f->owned || !f->id[0]) return 0;
    if (f->liked && !f->favorites) return 0; /* (a liked playlist opened outside Favorites is never editable) */
    if (!f->favorites && np_detail_rejects(f->id)) return 0;
    return 1;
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
static int np_raw_display(int raw) {
    if (!np.order) return raw;
    for (int i = 0; i < np.order_n; ++i)
        if ((int)np.order[i] == raw) return i;
    return -1;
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

static int np_search_header_h(void) { return NP_SEARCH_LIST_Y; }

static int np_scope_for(int kind);

static int np_paged_kind(int k) { return ne_scope_paged(np_scope_for(k)); }
static int np_sort_effective(int kind, int group) {
    int s = np.lsort[group];
    return group == NP_LIST_ALBUM && kind == NP_ARTIST_ALBUMS && s == 2 ? 0 : s;
}
static int np_is_grid_kind(int kind) {
    int group = np_list_group(kind);
    if (np_is_pick()) return 0; /* (the target picker is always the local picker's list) */
    return (group == NP_LIST_PLAYLIST || group == NP_LIST_ALBUM) && np.lview[group] == NP_VIEW_GRID;
}
static int np_is_grid_active(void) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    return np_is_grid_kind(kind);
}

static int np_is_song_row(const ne_row_t *r) { return r && (r->kind == NE_ROW_SONG || r->kind == NE_ROW_PROGRAM); }
static int np_is_favorites_page(void) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_TRACKS) return 0;
    return f->favorites || (f->id[0] && np.fav_id[0] && !strcmp(f->id, np.fav_id));
}
static int np_is_track_row(const ne_row_t *r) { return np_is_song_row(r); }
static int np_can_remove_row_playlist(void) {
    if (!np.logged || np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    np_frame_t *f = &np.stack[np.depth];
    return f->kind == NP_PLAYLIST_TRACKS && f->owned && !f->subscribed && f->id[0] && !f->favorites &&
           !np_detail_liked(f) && !np_is_favorites_page() && np_detail_editable(f->id);
}
static int np_empty_add_row(void) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_TRACKS || f->favorites || !f->owned || f->subscribed || !f->id[0]) return 0;
    if (np_detail_liked(f) || np_is_favorites_page()) return 0;
    return np.rows.n == 0 && !np.loading && !np.error_key && !np_is_pick();
}
static int np_row_two_lines(int kind) {
    return np_is_track_kind(kind) || np_is_api_menu_kind(kind) || np_is_chart_list_kind(kind) ||
           np_is_cache_group_kind(kind) || np_is_info_kind(kind) || np_is_sort_kind(kind);
}
static int np_row_h(int kind) {
    return np_is_track_kind(kind) || np_is_api_menu_kind(kind) || np_is_chart_list_kind(kind) ||
                   np_is_cache_group_kind(kind) || np_is_info_kind(kind) || np_is_sort_kind(kind)
               ? NP_TRACK_H
               : NP_ROW_H;
}

static int np_rows_top(int kind) {
    if (kind == NP_ROOT) return np.logged ? NP_TOP_ROOT : NP_TOP_UNLOGGED;
    if (kind == NP_ARTISTS) {
        np_art_layout_ensure();
        return NP_ART_BAR_Y + (np.art_area_rows + np.art_type_rows + np.art_init_rows) * NP_ART_BAR_PITCH + 2;
    }
    if (kind == NP_SEARCH_RESULTS)
        return np_add_active() ? NP_ADD_TOP : NP_SEARCH_LIST_Y + (np_search_songs(kind) ? 8 + SG_PILL_H + 12 : 0);
    if (np_is_cache_kind(kind)) return NP_TOP_TRACKS;
    if (np_is_track_kind(kind)) return NP_TOP_TRACKS;
    return NP_TOP_MENU;
}

static void np_az_sync_geom(int kind) {
    np.az.win = np.win;
    np.az.sv = np.sv;
    np.az.top = np_rows_top(kind);
    np.az.row = np_row_h(kind);
    np.az.count = (unsigned)np_display_n();
}
static int np_grid_origin(void) { return SG_TITLE_H + GRID_ROW_GAP; }
static int np_rows_end(int kind) {
    if (np_is_grid_kind(kind)) {
        int rows = (np.rows.n + GRID_COLS - 1) / GRID_COLS;
        return np_grid_origin() + rows * GRID_PITCH;
    }
    if (kind == NP_PLAYLIST_TRACKS && np_empty_add_row()) return np_rows_top(kind) + np_row_h(kind);
    np_az_sync_geom(kind);
    return az_rows_end(&np.az);
}
static void np_rail_update(void) {
    if (!np.az_ok) return;
    az_rail_fit(&np.az, GRID_VIEW_H - ((np.select || np.manage) ? SG_BAR_H : 0));
    m1_show(np.az.bubble, 0);
}
static void np_az_rebuild(void) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind);
    np_az_sync_geom(kind);
    np.az.nsec = np.az.years = np.az.nrail = 0;
    az_rail_end(&np.az);
    if (np.az_ok && group >= 0 && !np_is_grid_kind(kind) && !np_is_pick() && np.rows.n > 0 &&
        np_sort_effective(kind, group) == 1) {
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
        }
    }
    np_rail_update();
}
static int np_grid_ensure(void) {
    if (np.gg.tiles) return 1;
    if (!grid_init(&np.gg, np.win, NP_GRID_TILES, GRID_COVER, GRID_R)) {
        grid_free(&np.gg);
        return 0;
    }
    np.gg.st_title = np.st_gtitle ? np.st_gtitle : np.st_title;
    np.gg.st_sub = np.st_gsub ? np.st_gsub : np.st_sub;
    grid_placeholder(&np.gg);
    return 1;
}
static void np_tiles_drop(void) {
    if (np.g.tiles) {
        grid_drop(&np.g);
        grid_placeholder(&np.g);
    }
    if (np.gg.tiles) {
        grid_drop(&np.gg);
        grid_placeholder(&np.gg);
    }
}

/* Static menu levels use the shared 24 px row glyphs at x 16; API cover pages keep 40 px tiles at x 8. */
static int np_menu_kind(int kind) {
    return kind == NP_ROOT || kind == NP_REC_L1 || kind == NP_POD_L1 || kind == NP_MY_L1 || kind == NP_CHART_L1 ||
           kind == NP_ART_L1 || kind == NP_CACHED || kind == NP_PLAYLIST_INFO || kind == NP_PLAYLIST_SORT;
}
static int np_art_side(int kind) { return np_menu_kind(kind) ? NP_ICON : NP_COVER; }
static int np_art_x(int kind) { return np_menu_kind(kind) ? NP_ICON_X : NP_COVER_X; }

static int np_off(void) { return grid_sv_off(np.sv); }

static void np_redraw(void) {
    np.dirty = 0;
    if (np.sv) grid_sv_redraw(np.sv);
}

/* ---------------------------------------------------------------------------
 * Display order (patch/nepage.c, docs chapters "Browsing"): np.rows stays in API order; np.order maps display positions to raw rows.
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

/* Rebinds the display order to the current rows and sort state. Frees old keys; drops list tiles and closes the row menu
 * when the mapping changed. reset_scroll puts the list back at the top (sort change). */
static void np_order_sync(int reset_scroll) {
    int n = np.rows.n, kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind), sort = group >= 0 ? np.lsort[group] : 0;
    int rev = group >= 0 ? np.lrev[group] : 0;
    int pick_new = np_is_pick(), total = n + (pick_new ? 1 : 0);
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
    if (pick_new) { /* the target picker's synthetic New Playlist row is display row 0, before the sorted real rows */
        unsigned *ov = total > 0 ? (unsigned *)calloc((unsigned)total, sizeof *ov) : (unsigned *)0;
        if (ov) {
            ov[0] = (unsigned)n;
            if (n > 0 && nv) memcpy(ov + 1, nv, (unsigned)n * sizeof *nv);
            free(nv);
            nv = ov;
        } else {
            free(nv);
            nv = (unsigned *)0;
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
        np.down = 0;
        grid_press_end(&np.down, &np.press, np.sv);
        if (nerowmenu_on(&np.rm) && np.rm.open) nerowmenu_close(&np.rm);
        np.dirty = 1;
    }
    np_az_rebuild();
    if (reset_scroll && np.sv) widget_set_prop_int(np.sv, "yoffset", 0);
    if (reset_scroll) np.dirty = 1;
}

static int np_likes_step(void) {
    if (np.logged && np.uid[0]) ne_likes_need(np.uid);
    int changed = 0;
    unsigned v = ne_likes_gen();
    if (v != np.likes_ver) {
        np.likes_ver = v;
        np.fav_prune = 1;
        changed = 1;
    }
    if (np_is_favorites_page() && (np.fav_prune || changed)) {
        if (ne_likes_ready() && ne_like_pending() == 0) {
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
    if (code == NE_AUTH) return "Could not sign in";
    if (code == NE_BLOCKED) return "NetEase requested verification. Import a cookie file.";
    return "Can't connect";
}

static const char *np_write_key(int code) {
    if (code == NE_NOWIFI || code == NE_NOCLOCK || code == NE_NOCERT || code == NE_AUTH || code == NE_BLOCKED)
        return np_err_key(code);
    return "Try Again";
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
    np.detail_refreshing = 0;
}

static int np_detail_fresh_for(const char *pid) {
    return pid && pid[0] && np.detail_fresh && !strcmp(np.detail_pid, pid);
}

static int np_detail_rejects(const char *pid) {
    return pid && np_detail_fresh_for(pid) && (!np.detail.owned || np.detail.subscribed || np.detail.liked);
}

static int np_detail_editable(const char *pid) {
    return pid && np_detail_fresh_for(pid) && np.detail.owned && !np.detail.subscribed && !np.detail.liked;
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
    if (np.edit_mode && np.edit_pid[0] && !strcmp(np.edit_pid, pid)) {
        np.edit_info = 1;
        np_edit_snapshot_sync();
    }
    int fl = (np.detail.liked ? NE_ROW_LIKED : 0) | (np.detail.owned ? NE_ROW_OWNED : 0) |
             (np.detail.subscribed ? NE_ROW_SUBSCRIBED : 0) | (np.detail.privacy == 10 ? NE_DETAIL_PRIVATE : 0);
    np.cache_detail_flags = fl;
    for (int i = 0; i <= np.depth && i < NP_FRAMES; ++i) {
        np_frame_t *g = &np.stack[i];
        if ((g->kind != NP_PLAYLIST_TRACKS && g->kind != NP_PLAYLIST_INFO && g->kind != NP_PLAYLIST_SORT) ||
            strcmp(g->id, pid))
            continue;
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

/* Requests a forced playlist detail result for the current page when metadata is absent/stale; shows Loading. */
static int np_detail_need(void) {
    if (!np.win || np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    np_frame_t *f = &np.stack[np.depth];
    if ((f->kind != NP_PLAYLIST_TRACKS && f->kind != NP_PLAYLIST_INFO && f->kind != NP_PLAYLIST_SORT) || !f->id[0])
        return 0;
    if (np_detail_fresh_for(f->id)) return 1;
    if (strcmp(np.detail_pid, f->id)) np_detail_clear();
    np.gen = ++np_seq;
    if (!np.gen) np.gen = ++np_seq;
    np.loading = 1;
    np.error_key = 0;
    np.detail_refreshing = 0;
    np.waiting_kind = NE_KIND_ROWS;
    np.req_gen = np.gen;
    np.wait_deadline = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
    np.detail_need_pending = 1;
    int r = ne_api_playlist_detail(f->id, np.uid[0] ? np.uid : (const char *)0, np.gen);
    if (r != NE_OK) {
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.wait_deadline = 0;
        np.loading = 0;
        np.detail_need_pending = 0;
        np.error_key = np_err_key(r);
        return 0;
    }
    return 1;
}

/* Background detail refresh after an accepted write: no Loading, failures keep the accepted state. */
static void np_detail_request_bg(void) {
    if (!np.win || np.depth < 0 || np.depth >= NP_FRAMES || np.waiting_kind || np.detail_refreshing) return;
    np_frame_t *f = &np.stack[np.depth];
    if ((f->kind != NP_PLAYLIST_TRACKS && f->kind != NP_PLAYLIST_INFO && f->kind != NP_PLAYLIST_SORT) || !f->id[0])
        return;
    np.gen = ++np_seq;
    if (!np.gen) np.gen = ++np_seq;
    np.waiting_kind = NE_KIND_ROWS;
    np.req_gen = np.gen;
    np.wait_deadline = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
    int r = ne_api_playlist_detail(f->id, np.uid[0] ? np.uid : (const char *)0, np.gen);
    if (r != NE_OK) {
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.wait_deadline = 0;
        return;
    }
    np.detail_refreshing = 1;
}

static void np_show(void *w, int on) {
    if (!w) return;
    widget_set_visible(w, on, 0);
    widget_set_sensitive(w, on);
}

static int np_listplus_on(void) {
    if (!np.win || np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    np_frame_t *f = &np.stack[np.depth];
    return np.logged && (f->kind == NP_MY_CREATED || f->kind == NP_MY_SUBSCRIBED) && !f->pick && !np.select &&
           !np.manage && !np_write_busy();
}

/* The navbar capsule: list-plus on Created/Subscribed playlists, "..." its middle piece and the title room ending at it. */
static void np_nav_sync(void) {
    int on = np_listplus_on();
    np_show(np.btn_listplus, on);
    if (np.btn_more)
        grid_icons(np.btn_more, on ? "pod_nav_moremid" : "pod_nav_more",
                   on ? "pod_nav_moremid_down" : "pod_nav_more_down");
    if (np.title) grid_title_end(np.title, (np.select || np.manage) ? SG_SELALL_X : on ? NAV_CF_X : NAV_VIEW_X);
}

static void np_sync_search_ui(void) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int on = kind == NP_SEARCH_RESULTS;
    int pick = np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].pick;
    int move = kind == NP_MOVE;
    int search_on = on && !np.select && !np.manage;
    if (np.btn_return && (np_add_active() || (np.edit_mode && np.select)))
        grid_icons(np.btn_return, "ah_nav_done", "ah_nav_done_down");
    else if (np.btn_return && !np.select && !np.manage && !np.edit_mode)
        grid_icons(np.btn_return, "ah_nav_back", "ah_nav_back_down");
    const char *q = on ? np.stack[np.depth].query : "";
    np_show(np.sfield, search_on);
    np_show(np.sfield_clear, search_on && q[0]);
    if (np.sfield_text) {
        widget_set_text_utf8(np.sfield_text, q);
        widget_set_visible(np.sfield_text, q[0] != 0, 0);
    }
    if (np.sfield_hint) {
        widget_set_text_utf8(np.sfield_hint, TR("Search"));
        widget_set_visible(np.sfield_hint, q[0] == 0, 0);
    }
    np_show(np.btn_more,
            !on && !np.select && !np.manage && !pick && !move && kind != NP_PLAYLIST_INFO && kind != NP_PLAYLIST_SORT);
    if (np.np_btn) {
        const char *icon = (on || pick) ? "ah_nav_np" : "ah_nav_play";
        char down[40];
        snprintf(down, sizeof down, "%s_down", icon);
        widget_set_prop_str(np.np_btn, "style:normal:icon", icon);
        widget_set_prop_str(np.np_btn, "style:over:icon", icon);
        widget_set_prop_str(np.np_btn, "style:pressed:icon", down);
        np_show(np.np_btn, !move && !np.select && !np.manage && !np_add_active());
    }
    if (search_on && np.title) {
        widget_set_visible(np.title, 0, 0);
        np.title_on = 0;
    }
    np_nav_sync();
}

static int np_title_room(void) { return NAV_VIEW_X - NAV_TITLE_X; }

static void np_card_close(void) {
    np.card_mode = NP_CARD_CLOSED;
    if (!np.vs.card || !np.vs.on) return;
    vs_menu(&np.vs, 0, np.vs.sort, np.vs.rev, 0);
}

static void np_vs_action(int slot, const char *label, const char *glyph) {
    if (np.vs.label[slot]) widget_set_tr_text(np.vs.label[slot], label);
    if (slot >= VS_SORTS && np.vs.glyph[slot - VS_SORTS])
        widget_set_prop_str(np.vs.glyph[slot - VS_SORTS], "image", glyph);
}

static void np_card_actions_config(int kind) {
    if (kind == NP_MY_CREATED) {
        np_vs_action(VS_ACT2, "New Playlist", "pod_ic_vsnew");
        np_vs_action(VS_ACT3, "Manage Playlists", "pod_ic_vsmanage");
        vs_offer(&np.vs, VS_WITH_ACT2 | VS_WITH_ACT3);
    } else {
        np_vs_action(VS_ACT2, "Manage Playlists", "pod_ic_vsmanage");
        vs_offer(&np.vs, VS_WITH_ACT2);
    }
    vs_counts(&np.vs, 0);
    vs_dated(&np.vs, 0);
    vs_plain(&np.vs, 0);
}

static void np_card_privacy_config(void) {
    if (np.vs.label[0]) widget_set_tr_text(np.vs.label[0], TR("Public"));
    if (np.vs.label[1]) widget_set_tr_text(np.vs.label[1], TR("Private"));
    vs_counts(&np.vs, 0);
    vs_dated(&np.vs, 0);
    vs_plain(&np.vs, 0);
    vs_offer(&np.vs, (1u << 0) | (1u << 1));
}

/* The card's action rows, labels and the direction modes of its sort rows for the page's group (docs/modules/netease.md "View & Sort": the
 * "..." button opens the same shared card as M1+ Music's own pages; song cards carry Select and an album's Add/Remove row). */
static void np_card_config(int kind, int group) {
    static const char *const LABELS[NP_LIST_N][4] = {
        {"Default", "Title", "Tracks", "Plays"},
        {"Default", "Title", "Artist", "Year"},
        {"Default", "Title", "Artist", "Album"},
    };
    if (np.card_mode == NP_CARD_ACTIONS) {
        np_card_actions_config(kind);
        return;
    }
    if (np.card_mode == NP_CARD_PRIVACY || np.card_mode == NP_CARD_PRIVACY_INFO) {
        np_card_privacy_config();
        return;
    }
    unsigned mask, dated = 0, counts = 0;
    int add_album = group == NP_LIST_SONG && np_is_addable_album_page();
    int remove_album = group == NP_LIST_SONG && np_is_my_album_page();
    int pd = kind == NP_PLAYLIST_TRACKS && np.depth >= 0 && np.depth < NP_FRAMES;
    np_frame_t *pf = pd ? &np.stack[np.depth] : (np_frame_t *)0;
    int liked = pd && np_detail_liked(pf);
    int owned = pd && pf->owned && !pf->subscribed && !liked;
    int fresh = pd && np_detail_fresh_for(pf->id);
    for (int i = 0; i < 4; ++i)
        if (np.vs.label[i]) widget_set_tr_text(np.vs.label[i], LABELS[group][i]);
    np_vs_action(NP_VS_SELECT, "Select", "pod_ic_vsselect");
    np_vs_action(NP_VS_ALBUM, remove_album ? "Remove from My Albums" : "Add to My Albums",
                 remove_album ? "pod_ic_vstrash" : "pod_ic_vsadd");
    np_vs_action(VS_ACT2, "Edit", "pod_ic_vsedit");
    np_vs_action(VS_ACT3, "Sort", "pod_ic_vssort");
    if (pd) {
        np_vs_action(VS_ACT2, "Edit Info", "pod_ic_vseditinfo");
        if (owned)
            np_vs_action(NP_VS_ALBUM, "Edit", "pod_ic_vsedit");
        else if (!liked && fresh)
            np_vs_action(NP_VS_ALBUM, pf->subscribed ? "Uncollect" : "Collect", "pod_ic_vscollect");
    }
    if (group == NP_LIST_PLAYLIST) {
        mask = VS_ALL_SORTS | VS_WITH_VIEWS;
        counts = (1u << 2) | (1u << 3);
    } else if (group == NP_LIST_ALBUM) {
        mask = VS_ALL_SORTS | VS_WITH_VIEWS;
        if (kind == NP_ARTIST_ALBUMS) mask &= ~(1u << 2);
        dated = 1u << 3;
    } else {
        mask = VS_ALL_SORTS;
        if (np_select_available(kind)) mask |= VS_WITH_SEARCH;
        if (pd) {
            if (owned)
                mask |= VS_WITH_SELECT | VS_WITH_ACT2 | VS_WITH_ACT3;
            else if (!liked && fresh)
                mask |= VS_WITH_SELECT;
        } else if (add_album || remove_album)
            mask |= VS_WITH_SELECT;
    }
    vs_counts(&np.vs, counts);
    vs_dated(&np.vs, dated);
    vs_plain(&np.vs, 0);
    vs_offer(&np.vs, mask);
}
static void np_show_sort_controls(void) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int pick = np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].pick;
    int group = np_list_group(kind), on = group >= 0;
    if (kind == NP_PLAYLIST_INFO || kind == NP_PLAYLIST_SORT) {
        np_nav_sync();
        return;
    }
    if (!on || pick || np.manage) {
        np_card_close();
        np_nav_sync();
        return;
    }
    np_card_config(kind, group);
    np_nav_sync();
}

static void np_set_title(void) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    np_frame_t *f = &np.stack[np.depth];
    const char *title = f->title_key ? TR(f->title) : f->title;
    const char *big = f->kind == NP_PLAYLIST_INFO   ? TR("Edit Playlist Info")
                      : f->kind == NP_PLAYLIST_SORT ? TR("Change Song Sort")
                                                    : title;
    if (np.big) {
        m1_fit(np.big, big, SG_TITLE_W);
        widget_set_visible(np.big, f->kind != NP_SEARCH_RESULTS || (f->kind == NP_SEARCH_RESULTS && f->add_pid[0]), 0);
    }
    if (np.title && !np.select) m1_fit(np.title, title, np_title_room());
    if (np.title) widget_set_visible(np.title, 0, 0);
    np.title_on = 0;
    np_sync_search_ui();
    np_show_sort_controls();
}

static void np_title_update(void) {
    int off = np_off();
    int kind = np.depth >= 0 ? np.stack[np.depth].kind : NP_ROOT;
    if (np.title) {
        int on = (kind != NP_SEARCH_RESULTS || np.select || np.manage) &&
                 (np.select || np.manage || np.noscroll || m1_title_gone(off, 0));
        m1_title_set(np.title, &np.title_on, on);
    }
    if (np.fade) grid_fade(np.fade, off > 0);
}

static int np_footer_y(int kind) { return np_rows_end(kind) + (np.rows.truncated ? 24 : 0); }

static int np_footer_h(int kind) {
    return np_paged_kind(kind) && (np.page_loading_more || np.page_error) ? NP_FOOTER_H : 0;
}

static int np_content_h(void) {
    int kind = np.depth >= 0 ? np.stack[np.depth].kind : NP_ROOT;
    int h = GRID_VIEW_H;
    int end = np_rows_end(kind) + NP_BOTTOM + (np.rows.truncated ? 24 : 0) + np_footer_h(kind) +
              (np.select || np.manage || kind == NP_MOVE ? SG_BAR_H : 0);
    if (end > h) h = end;
    return h;
}

static void np_place_pills(int kind) {
    int y = SG_PILL_Y;
    if (kind == NP_SEARCH_RESULTS && np_search_songs(kind)) y = NP_SEARCH_LIST_Y + 8;
    if (np.pill_y == y) return;
    np.pill_y = y;
    if (np.btn_play) widget_move(np.btn_play, SG_PILL_X0, y);
    if (np.btn_shuffle) widget_move(np.btn_shuffle, SG_PILL_X1, y);
    if (np.ne_select) widget_move(np.ne_select, 278, y);
}

static void np_update_layout(void) {
    int kind = np.depth >= 0 ? np.stack[np.depth].kind : NP_ROOT;
    int track = np_is_track_kind(kind);
    np_edit_restore_pending();
    int h = np_content_h();
    np.az.content = h;
    np_place_pills(kind);
    if (np.view) widget_resize(np.view, NP_W, h);
    if (np.sv) widget_set_prop_int(np.sv, "virtual_h", h);
    if (np.sv && !np.loading && !np.page_loading_more) {
        int max = h > GRID_VIEW_H ? h - GRID_VIEW_H : 0;
        if (np.scroll_restore_on && !np.waiting_kind) {
            if (np.rows.n > 0) {
                int off = np.scroll_restore;
                if (off > max) off = max;
                if (off < 0) off = 0;
                widget_set_prop_int(np.sv, "yoffset", off);
                np_title_update();
            }
            np.scroll_restore_on = 0;
        }
        if (np_off() > max) {
            widget_set_prop_int(np.sv, "yoffset", max);
            np_title_update();
        }
    }
    int pills =
        np_search_songs(kind) && !np.select && !np_add_active() &&
        ((track && kind != NP_DOWNLOADS) || (np_is_cache_kind(kind) && (kind != NP_CACHED || np.cache_count > 0))) &&
        np.rows.n > 0 && !np.loading && !np.error_key;
    np_show(np.btn_play, pills);
    np_show(np.btn_shuffle, pills);
    np_show(np.ne_select, kind == NP_SEARCH_RESULTS && np_search_songs(kind) && !np.select && !np_add_active() &&
                              np_select_available(kind));
    int unlogged = kind == NP_ROOT && !np.logged;
    np_show(np.btn_scan, unlogged);
    np_show(np.btn_import, unlogged);
    int move = kind == NP_MOVE;
    if (move) {
        np_show(np.btn_play, 0);
        np_show(np.btn_shuffle, 0);
        np_show(np.ne_select, 0);
        np_show(np.btn_more, 0);
        np_show(np.np_btn, 0);
        np_show(np.btn_scan, 0);
        np_show(np.btn_import, 0);
        np_show(np.btn_selall, 0);
        np_show(np.ne_bar, 0);
    }
    np_show(np.ne_cancel, move && ne_export_active());
}

static void np_card_refresh(void) {
    if (!np.vs.card || !np.vs.on || np.card_mode != NP_CARD_VIEW) return;
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind);
    if (group < 0) return;
    vs_menu(&np.vs, 1, np_sort_effective(kind, group), np.lrev[group], np.lview[group] == NP_VIEW_LIST);
}

static void np_card_open(void) {
    if (!np.win || !np.vs.card || np.select || np.manage || np_is_pick()) return;
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind);
    if (group < 0) return;
    nerowmenu_close(&np.rm);
    nerowmenu_close(&np.popup);
    np.card_mode = NP_CARD_VIEW;
    np_card_config(kind, group);
    vs_menu(&np.vs, 1, np_sort_effective(kind, group), np.lrev[group], np.lview[group] == NP_VIEW_LIST);
    if (kind == NP_PLAYLIST_TRACKS && np.depth >= 0 && np.depth < NP_FRAMES) {
        np_frame_t *f = &np.stack[np.depth];
        if (f->id[0] && !f->owned && !np_detail_fresh_for(f->id) && !np_detail_liked(f) && !np_is_favorites_page())
            np_detail_request_bg(); /* (non-owned cached detail: fetch metadata so Collect can appear; silent offline) */
    }
}

/* A sort row: an unselected row sets its default direction, the selected row reverses it (Default stays plain and cannot reverse).
 * The card closes, the order is rebuilt and the list returns to the top. */
static void np_vs_sort_pick(int row) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind), changed = 0;
    if (group < 0 || row < 0 || row >= VS_SORTS || !(np.vs.sorts >> row & 1)) return;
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
    np_card_close();
    if (!changed) return;
    np_order_sync(1);
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

/* A view row: switches Grid/List in place, keeping the first visible logical row on screen (to its top) and the card open. */
static void np_view_pick(int view) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind);
    if (group < 0 || group == NP_LIST_SONG) return;
    int v = view == NP_VIEW_LIST ? NP_VIEW_LIST : NP_VIEW_GRID;
    if (np.lview[group] == v) {
        np_card_refresh();
        return;
    }
    int off = np_off(), raw = 0, first = 0;
    np_az_sync_geom(kind);
    if (np.rows.n > 0) {
        if (np_is_grid_kind(kind)) {
            int row = off <= np_grid_origin() ? 0 : (off - np_grid_origin()) / GRID_PITCH;
            first = row * GRID_COLS;
        } else {
            int hh = np.az.nsec ? np.az.hdr_h : 0;
            first = az_row_from(&np.az, off + hh);
        }
        if (first >= np.rows.n) first = np.rows.n - 1;
        if (first < 0) first = 0;
        raw = np_display_raw(first);
    }
    np.lview[group] = v;
    az_rail_end(&np.az);
    np_tiles_drop();
    grid_press_end(&np.down, &np.press, np.sv);
    np_az_rebuild();
    np_update_layout();
    int idx = np.rows.n > 0 ? np_raw_display(raw) : 0;
    if (idx < 0) idx = 0;
    int new_off;
    if (v == NP_VIEW_GRID)
        new_off = idx / GRID_COLS == 0 ? 0 : SG_TITLE_H + (idx / GRID_COLS) * GRID_PITCH;
    else if (idx == 0)
        new_off = 0;
    else {
        int hh = np.az.nsec ? np.az.hdr_h : 0;
        new_off = az_row_y(&np.az, idx) - hh;
        if (new_off < 0) new_off = 0;
    }
    int max = np_content_h() - GRID_VIEW_H;
    if (max < 0) max = 0;
    if (new_off > max) new_off = max;
    if (np.sv) widget_set_prop_int(np.sv, "yoffset", new_off);
    np_card_refresh();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static int np_on_vs_item(void *ctx, void *e) {
    (void)e;
    if (!np.win) return RET_OK;
    int k = (int)(long)ctx;
    if (np.select || np.manage) return RET_OK;
    if (np.card_mode == NP_CARD_ACTIONS) {
        int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
        if (k == VS_ACT2) {
            np_card_close();
            if (kind == NP_MY_CREATED)
                np_create_start();
            else if (kind == NP_MY_SUBSCRIBED)
                np_manage_enter(0);
        } else if (k == VS_ACT3 && kind == NP_MY_CREATED) {
            np_card_close();
            np_manage_enter(1);
        }
        return RET_OK;
    }
    if (np.card_mode == NP_CARD_PRIVACY) {
        if (k == 0 || k == 1) {
            np_card_close();
            np_create_privacy(k == 1 ? 10 : 0);
        }
        return RET_OK;
    }
    if (np.card_mode == NP_CARD_PRIVACY_INFO) {
        if (k == 0 || k == 1) {
            int priv = k == 1 ? 10 : 0;
            int cur = np.detail.privacy == 10 ? 10 : 0;
            np_card_close();
            if (priv != cur) np_info_privacy_send(priv);
        }
        return RET_OK;
    }
    if (np.card_mode != NP_CARD_VIEW) return RET_OK;
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (kind == NP_PLAYLIST_TRACKS && k == NP_VS_ALBUM) {
        np_frame_t *f = &np.stack[np.depth];
        int liked = np_detail_liked(f), owned = f->owned && !f->subscribed && !liked;
        if (liked) return RET_OK;
        if (owned) {
            np_card_close();
            np_edit_mode_enter();
            return RET_OK;
        }
        if (!np_detail_fresh_for(f->id)) return RET_OK;
        int collect = f->subscribed ? 0 : 1;
        np_card_close();
        np_collect_toggle(collect);
        return RET_OK;
    }
    if (kind == NP_PLAYLIST_TRACKS && k == VS_ACT2) {
        np_frame_t *f = &np.stack[np.depth];
        if (!np_detail_liked(f) && f->owned && !f->subscribed) {
            np_card_close();
            const char *name = np_detail_fresh_for(f->id) && np.detail.name[0] ? np.detail.name : f->title;
            np_info_open(f->id, name);
        }
        return RET_OK;
    }
    if (kind == NP_PLAYLIST_TRACKS && k == VS_ACT3) {
        np_frame_t *f = &np.stack[np.depth];
        if (!np_detail_liked(f) && f->owned && !f->subscribed) {
            np_card_close();
            np_sort_open();
        }
        return RET_OK;
    }
    if (k == VS_SORTS)
        np_view_pick(NP_VIEW_GRID);
    else if (k == VS_SORTS + 1)
        np_view_pick(NP_VIEW_LIST);
    else if (k == NP_VS_SELECT) {
        np_card_close();
        np_select_enter(1);
    } else if (k == NP_VS_ALBUM) {
        np_card_close();
        if (np_is_my_album_page())
            np_remove_album();
        else
            np_add_album();
    } else if (k >= 0 && k < VS_SORTS)
        np_vs_sort_pick(k);
    return RET_OK;
}

static int np_on_vs_scrim(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_card_close();
    return RET_OK;
}

static int np_on_rail(void *ctx, void *e) {
    (void)ctx;
    if (!np.az_ok) return RET_OK;
    az_rail_event(&np.az, e);
    np_title_update();
    return RET_OK;
}

static int np_on_rail_paint(void *ctx, void *e) {
    (void)ctx;
    if (np.az_ok) az_rail_paint(&np.az, e);
    return RET_OK;
}

static void np_update_status(void) {
    int kind = np.depth >= 0 ? np.stack[np.depth].kind : NP_ROOT;
    const char *key = 0;
    if (kind == NP_MOVE)
        key = 0;
    else if (np.loading)
        key = "Loading…";
    else if (np.error_key)
        key = np.error_key;
    else if (np.rows.n == 0 && kind == NP_DOWNLOADS)
        key = "No downloads";
    else if (kind == NP_PLAYLIST_SORT && np.depth >= 0 && np.depth < NP_FRAMES &&
             np_detail_fresh_for(np.stack[np.depth].id) && !np.detail.complete)
        key = "Playlist is too large";
    else if (np.rows.n == 0 && !np_is_pick() && !np_empty_add_row() &&
             (np_is_track_kind(kind) || np_is_api_menu_kind(kind) || np_is_chart_list_kind(kind) ||
              np_is_cache_kind(kind) || kind == NP_ARTISTS) &&
             !(np_paged_kind(kind) && (np.page_more || np.page_loading_more || np.page_error)))
        key = "No Results";
    if (np.status) {
        if (key) {
            widget_set_tr_text(np.status, key);
            widget_set_visible(np.status, 1, 0);
            widget_set_sensitive(np.status, 1);
        } else {
            widget_set_visible(np.status, 0, 0);
            widget_set_sensitive(np.status, 0);
        }
    }
    if (np.spin) widget_set_visible(np.spin, np.loading != 0, 0);
    if (np.view) widget_set_sensitive(np.view, 1);
    int group = np_list_group(kind);
    if (group >= 0) np_card_config(kind, group);
    np.dirty = 1;
}

static int np_sel_can(void *ctx, int i) {
    (void)ctx;
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (np.manage) {
        if ((kind != NP_MY_CREATED && kind != NP_MY_SUBSCRIBED) || i < 0 || i >= np_display_n()) return 0;
        int raw = np_display_raw(i);
        if (raw < 0 || raw >= np.rows.n) return 0;
        ne_row_t *row = &np.rows.v[raw];
        if (row->kind != NE_ROW_PLAYLIST || (row->flags & NE_ROW_LIKED)) return 0;
        return np.manage == 1 ? ((row->flags & NE_ROW_OWNED) && !(row->flags & NE_ROW_SUBSCRIBED))
                              : ((row->flags & NE_ROW_SUBSCRIBED) != 0);
    }
    if (!np_sel_kind(kind) || i < 0 || i >= np.rows.n) return 0;
    int raw = np_display_raw(i);
    if (raw < 0 || raw >= np.rows.n) return 0;
    if (np_is_cache_kind(kind)) return kind != NP_CACHED_TRACKS || np_is_song_row(&np.rows.v[raw]);
    return np_is_song_row(&np.rows.v[raw]);
}

static void np_sel_set(void *w, int on) {
    if (!w) return;
    widget_set_prop_int(w, "enable", on);
    widget_set_sensitive(w, on);
}

static void np_edit_chrome_show(int on) {
    np_show(np.ne_edit_bar, on);
    np_show(np.ne_edit_del, on);
    np_show(np.ne_edit_add, on);
    if (on) {
        np_show(np.ne_bar, 0);
        np_sel_set(np.ne_edit_del, np.select && np.sel.nsel > 0 && !np.edit_active);
        np_sel_set(np.ne_edit_add, !np.edit_active);
    } else {
        np_sel_set(np.ne_edit_del, 0);
        np_sel_set(np.ne_edit_add, 0);
    }
}

static void np_sel_sync_actions(void) {
    int marked = 0, songs = 0, kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (np.select && np.sel.bits)
        for (int i = 0; i < np.rows.n; ++i) {
            if (!m1_sel_is(&np.sel, i) || !np_sel_can((void *)0, i)) continue;
            int raw = np_display_raw(i);
            if (raw < 0 || raw >= np.rows.n) continue;
            ++marked;
            if (np.rows.v[raw].kind == NE_ROW_SONG) ++songs;
        }
    if (np.edit_mode) {
        np_edit_chrome_show(1);
        np_show(np.ne_move, 0);
        np_sel_set(np.ne_edit_del, marked > 0 && !np.edit_active);
        np_sel_set(np.ne_edit_add, !np.edit_active);
        return;
    }
    np_edit_chrome_show(0);
    if (np_is_cache_kind(kind)) {
        np_show(np.ne_dl, 0);
        np_show(np.ne_next, 0);
        np_show(np.ne_after, 0);
        np_show(np.ne_pladd, 0);
        np_show(np.ne_pldel, 0);
        np_show(np.ne_move, 1);
        np_sel_set(np.ne_move, marked > 0);
        return;
    }
    np_show(np.ne_move, 0);
    np_show(np.ne_dl, 1);
    np_show(np.ne_next, 1);
    np_show(np.ne_after, 1);
    int can_queue = marked > 0 && ne_queue_refusal() == 0;
    int can_add = songs > 0 && np.logged;
    int can_del = songs > 0 && np_can_remove_playlist();
    np_show(np.ne_pladd, kind != NP_POD_PROGRAMS);
    np_show(np.ne_pldel, np_can_remove_playlist());
    np_sel_set(np.ne_dl, marked > 0);
    np_sel_set(np.ne_next, can_queue);
    np_sel_set(np.ne_after, can_queue);
    np_sel_set(np.ne_pladd, can_add);
    np_sel_set(np.ne_pldel, can_del);
}

static void np_select_count_changed(void) {
    if (!np.select) return;
    m1_sel_head(&np.sel);
    np_sel_sync_actions();
    np_redraw();
}

static void np_select_toggle(int row) {
    if (!np.select || !np.sel.bits || np.edit_active || np.manage || np.po_phase) return;
    if (m1_sel_toggle(&np.sel, row)) np_select_count_changed();
}

static int np_on_selall(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (np.manage) {
        if (!np.sel.bits || np_write_busy()) return RET_OK;
        m1_sel_toggle_all(&np.sel);
        np_manage_changed();
        return RET_OK;
    }
    if (!np.select || !np.sel.bits || np.edit_active || np.po_phase) return RET_OK;
    m1_sel_toggle_all(&np.sel);
    np_select_count_changed();
    return RET_OK;
}

static int np_on_sel_dl(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (!np.select || np.edit_active || np.manage) return RET_OK;
    int marked = 0;
    for (int i = 0; i < np.rows.n; ++i)
        if (m1_sel_is(&np.sel, i) && np_sel_can((void *)0, i)) ++marked;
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
    if (!np.select || np.edit_active || np.manage) return;
    int marked = 0;
    for (int i = 0; i < np.rows.n; ++i)
        if (m1_sel_is(&np.sel, i) && np_sel_can((void *)0, i)) ++marked;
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

static int np_on_sel_next(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_sel_queue(0);
    return RET_OK;
}

static int np_on_sel_after(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_sel_queue(1);
    return RET_OK;
}

static int np_on_sel_pladd(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (!np.select || np.edit_active || np.manage) return RET_OK;
    char (*ids)[NE_ID] = (char (*)[NE_ID])0;
    int n = np_sel_song_ids(&ids);
    if (!n) return RET_OK;
    np_pick_free();
    np.pick_ids = ids;
    np.pick_n = n;
    np_select_enter(0);
    np_pick_playlists();
    return RET_OK;
}

static int np_on_sel_pldel(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (!np.select || np.edit_active || np.manage || !np_can_remove_playlist()) return RET_OK;
    char (*ids)[NE_ID] = (char (*)[NE_ID])0;
    int n = np_sel_song_ids(&ids);
    if (!n) return RET_OK;
    char pid[NE_ID];
    np_copy(pid, sizeof pid, np.stack[np.depth].id);
    int fav = np_is_favorites_page();
    np_select_enter(0);
    np_edit_start(pid, ids, n, 0, fav);
    return RET_OK;
}

static int np_on_sel_move(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (!np.select || np.edit_active || np.manage) return RET_OK;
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

static void np_select_enter(int on) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (on == np.select) return;
    if (on) {
        if (np.edit_active || np.manage || np.edit_mode) return;
        np_card_close();
        if (!np_select_available(kind)) return;
        nerowmenu_close(&np.rm);
        nerowmenu_close(&np.popup);
        if (!m1_sel_reset(&np.sel, (unsigned)np.rows.n)) return;
        np.select = 1;
        np.down = np.press = 0;
        grid_press_end(&np.down, &np.press, np.sv);
        m1_sel_enter(&np.sel, 1, NAV_VIEW_X);
        np_show(np.ne_select, 0);
        np_show(np.btn_more, 0);
        np_show(np.np_btn, 0);
        np_show(np.btn_play, 0);
        np_show(np.btn_shuffle, 0);
        np.title_on = -1;
        np_sync_search_ui();
        np_sel_sync_actions();
        np_update_layout();
        np_rail_update();
        np_title_update();
        np.dirty = 1;
        np_redraw();
    } else {
        np.select = 0;
        np.down = np.press = 0;
        grid_press_end(&np.down, &np.press, np.sv);
        m1_sel_enter(&np.sel, 0, NAV_VIEW_X);
        m1_sel_reset(&np.sel, 0);
        np_edit_chrome_show(0);
        np_show(np.ne_move, 0);
        np_sel_set(np.ne_move, 0);
        np_show(np.np_btn, 1);
        np_sync_search_ui();
        np_set_title();
        np_update_layout();
        np_rail_update();
        np_title_update();
        np.dirty = 1;
        np_redraw();
    }
}

static void np_write_done(void) {
    np.write_kind = 0;
    np.write_gen = 0;
    np.write_deadline = 0;
    np.write_op = 0;
    np.write_pick = 0;
    np.write_privacy = 0;
    np.write_collect = 0;
    np.write_row = 0;
    np.write_pid[0] = 0;
    np.write_text[0] = 0;
}

static int np_write_busy(void) {
    return np.write_kind != 0 || np.write_ids != (char (*)[NE_ID])0 || np.edit_active || np.po_phase != 0;
}

static void np_write_ids_free(void) {
    free(np.write_ids);
    free(np.write_res);
    np.write_ids = (char (*)[NE_ID])0;
    np.write_res = (unsigned char *)0;
    np.write_n = np.write_pos = np.write_failed = np.write_fail_code = 0;
}

static void np_write_fail(int code) {
    np_write_done();
    pod_toast(TR(np_write_key(code)));
}

static void np_write_cancel(void) {
    if (np.write_kind && np.write_gen) ne_api_drop(np.write_kind, np.write_gen);
    np_write_done();
    np_write_ids_free();
    np.create_name[0] = 0;
}

static void np_manage_keep_free(void) {
    free(np.manage_keep);
    np.manage_keep = (char (*)[NE_ID])0;
    np.manage_keep_n = 0;
}

static void np_manage_sync(void) {
    if (!np.ne_manage_act) return;
    widget_set_tr_text(np.ne_manage_act, np.manage == 1 ? "Delete" : "Uncollect");
    int any = np.manage && np.sel.nsel > 0 && !np_write_busy();
    widget_set_prop_int(np.ne_manage_act, "enable", any);
    widget_set_sensitive(np.ne_manage_act, any);
}

static void np_manage_changed(void) {
    if (!np.manage) return;
    m1_sel_head(&np.sel);
    np_manage_sync();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_manage_toggle(int row) {
    if (!np.manage || np_write_busy()) return;
    if (m1_sel_toggle(&np.sel, row)) np_manage_changed();
}

static void np_manage_mark_keep(int free_after) {
    if (!np.manage || !np.sel.bits) return;
    if (np.manage_keep && np.manage_keep_n > 0) {
        int n = np_display_n();
        for (int i = 0; i < n; ++i) {
            if (!np_sel_can((void *)0, i)) continue;
            int raw = np_display_raw(i);
            if (raw < 0 || raw >= np.rows.n) continue;
            for (int j = 0; j < np.manage_keep_n; ++j)
                if (!strcmp(np.rows.v[raw].id, np.manage_keep[j])) {
                    if (!m1_sel_is(&np.sel, i)) m1_sel_toggle(&np.sel, i);
                    break;
                }
        }
    }
    if (free_after) np_manage_keep_free();
}

static void np_manage_auto_more(void) {
    if (!np.manage || np.manage != 1 || np.depth < 0 || np.depth >= NP_FRAMES) return;
    if (np.stack[np.depth].kind != NP_MY_CREATED || np_is_pick()) return;
    if (!np.page_more || np.rows.truncated || np.rows.n >= NE_ROWS_MAX || np.page_error || np.page_loading_more) return;
    if (np.loading || np.waiting_kind || np.cache_stale || np.refreshing) return;
    np_request_more();
}

static void np_manage_rows_loaded(void) {
    if (!np.manage) return;
    if (!m1_sel_reset(&np.sel, (unsigned)np_display_n())) {
        np_manage_auto_more();
        return;
    }
    np.sel.on = 1;
    np_manage_mark_keep(1);
    m1_sel_head(&np.sel);
    np_manage_sync();
    np_manage_auto_more();
}

static void np_manage_enter(int kind_created) {
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (!np.win || np.depth < 0 || np.depth >= NP_FRAMES || np.select || np.manage || np_write_busy()) return;
    if (kind != (kind_created ? NP_MY_CREATED : NP_MY_SUBSCRIBED) || np_is_pick() || !np.logged) return;
    nerowmenu_close(&np.rm);
    nerowmenu_close(&np.popup);
    np_card_close();
    if (np.lsort[NP_LIST_PLAYLIST] != 0 || np.lrev[NP_LIST_PLAYLIST] != 0) {
        np.lsort[NP_LIST_PLAYLIST] = 0;
        np.lrev[NP_LIST_PLAYLIST] = 0;
        np_order_sync(1);
    }
    np.manage = kind_created ? 1 : 2;
    if (!m1_sel_reset(&np.sel, (unsigned)np_display_n())) {
        np.manage = 0;
        return;
    }
    np.down = np.press = 0;
    grid_press_end(&np.down, &np.press, np.sv);
    if (np.sv) widget_set_prop_int(np.sv, "yoffset", 0);
    m1_sel_enter(&np.sel, 1, NAV_CF_X);
    np_show(np.ne_bar, 0);
    np_show(np.ne_manage_bar, 1);
    np_show(np.ne_manage_act, 1);
    np_show(np.btn_play, 0);
    np_show(np.btn_shuffle, 0);
    np_show(np.btn_more, 0);
    np_show(np.btn_listplus, 0);
    np_show(np.np_btn, 0);
    np.title_on = -1;
    np_sync_search_ui();
    np_manage_sync();
    np_manage_auto_more();
    np_update_layout();
    np_rail_update();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_manage_leave(void) {
    if (!np.manage) return;
    np_lift_end_ui();
    if (np.po_phase && np.po_ctx == NP_RO_CTX_MANAGE) np_po_cancel(1);
    if (np.write_ids && np.write_res) {
        int any = 0;
        for (int j = 0; j < np.write_n; ++j)
            if (np.write_res[j] == 1) {
                np_invalidate_playlist_cache(np.write_ids[j]);
                any = 1;
            }
        if (any) {
            np_invalidate_playlist_lists();
            np_manage_remove_succeeded();
            np_order_sync(0);
        }
    }
    if (np.write_kind || np.write_ids) np_write_cancel();
    np.manage = 0;
    np_manage_keep_free();
    np.down = np.press = 0;
    grid_press_end(&np.down, &np.press, np.sv);
    m1_sel_enter(&np.sel, 0, NAV_VIEW_X);
    m1_sel_reset(&np.sel, 0);
    np_show(np.ne_manage_bar, 0);
    np_show(np.ne_manage_act, 0);
    np_sync_search_ui();
    np_set_title();
    np_rail_update();
    np_update_layout();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_manage_remove_succeeded(void) {
    if (!np.write_ids || !np.write_res || np.rows.n <= 0) return;
    int out = 0;
    for (int i = 0; i < np.rows.n; ++i) {
        int drop = 0;
        for (int j = 0; j < np.write_n; ++j)
            if (np.write_res[j] == 1 && !strcmp(np.rows.v[i].id, np.write_ids[j])) {
                drop = 1;
                break;
            }
        if (!drop) {
            if (out != i) np.rows.v[out] = np.rows.v[i];
            ++out;
        }
    }
    np.rows.n = out;
}

static void np_manage_save_failed(void) {
    np_manage_keep_free();
    if (!np.write_ids || !np.write_res) return;
    int nf = 0;
    for (int i = 0; i < np.write_n; ++i)
        if (np.write_res[i] == 2) ++nf;
    if (!nf) return;
    np.manage_keep = (char (*)[NE_ID])calloc((unsigned)nf, NE_ID);
    if (!np.manage_keep) return;
    int k = 0;
    for (int i = 0; i < np.write_n; ++i)
        if (np.write_res[i] == 2) {
            np_copy(np.manage_keep[k], NE_ID, np.write_ids[i]);
            ++k;
        }
    np.manage_keep_n = k;
}

static void np_manage_request_refresh(void) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    np_frame_t *f = &np.stack[np.depth];
    if ((f->kind != NP_MY_CREATED && f->kind != NP_MY_SUBSCRIBED) || f->pick) return;
    if (np.loading || np.waiting_kind || np.refreshing || np.page_loading_more) return;
    np.gen = ++np_seq;
    if (!np.gen) np.gen = ++np_seq;
    np.waiting_kind = NE_KIND_ROWS;
    np.req_gen = np.gen;
    np.wait_deadline = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
    np.refreshing = 1;
    np.cache_hit = 0;
    np.cache_stale = 0;
    np.refresh_retry_at = 0;
    int r = ne_api_rows(NE_SCOPE_PLAYLISTS, np.uid, 0, np.gen);
    if (r != NE_OK) {
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.wait_deadline = 0;
        np.refreshing = 0;
    }
}

static void np_manage_finish(void) {
    int created = np.manage == 1;
    int failed = np.write_failed, fail_code = np.write_fail_code, total = np.write_n;
    if (np.write_ids)
        for (int i = 0; i < np.write_n; ++i) np_invalidate_playlist_cache(np.write_ids[i]);
    np_invalidate_playlist_lists();
    if (np.write_ids && np.write_res) np_manage_remove_succeeded();
    np_order_sync(0);
    if (!failed) {
        np_write_ids_free();
        np_write_done();
        np_manage_keep_free();
        np_manage_leave();
        if (np.sv) widget_set_prop_int(np.sv, "yoffset", 0);
        if (created)
            pod_toast(TR(total == 1 ? "Playlist Deleted" : "Playlists Deleted"));
        else
            pod_toast(TR(total == 1 ? "Uncollected" : "Uncollected Playlists"));
        np_manage_request_refresh();
        np_title_update();
        np.dirty = 1;
        np_redraw();
    } else {
        np_manage_save_failed();
        np_write_ids_free();
        np_write_done();
        if (np.manage) {
            if (m1_sel_reset(&np.sel, (unsigned)np_display_n())) {
                np.sel.on = 1;
                np_manage_mark_keep(0);
            }
            m1_sel_head(&np.sel);
            np_manage_sync();
        }
        pod_toast(TR(np_write_key(fail_code ? fail_code : NE_ERR)));
        np_manage_request_refresh();
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        np_redraw();
    }
}

static void np_manage_send_next(void) {
    if (!np.manage || !np.write_ids || np.write_pos >= np.write_n) {
        np_manage_finish();
        return;
    }
    unsigned gen = ++np_seq;
    if (!gen) gen = ++np_seq;
    int del = np.manage == 1;
    const char *pid = np.write_ids[np.write_pos];
    int r = del ? ne_api_playlist_delete(pid, gen) : ne_api_playlist_sub(pid, 0, gen);
    if (r != NE_OK) {
        for (int i = np.write_pos; i < np.write_n; ++i) np.write_res[i] = 2;
        np.write_failed = 1;
        if (!np.write_fail_code) np.write_fail_code = r;
        np.write_pos = np.write_n;
        np_write_done();
        np_manage_finish();
        return;
    }
    np.write_kind = del ? NE_KIND_PLAYLIST_DELETE : NE_KIND_PLAYLIST_SUB;
    np.write_op = del ? NP_WRITE_DELETE_OP : NP_WRITE_UNSUB_OP;
    np.write_gen = gen;
    np.write_deadline = (unsigned)time_now_ms() + NP_WRITE_TIMEOUT_MS;
    np_copy(np.write_pid, sizeof np.write_pid, pid);
}

static void np_manage_act(void) {
    if (!np.win || !np.manage || np_write_busy() || np.depth < 0 || np.depth >= NP_FRAMES) return;
    int kind = np.stack[np.depth].kind;
    if (kind != (np.manage == 1 ? NP_MY_CREATED : NP_MY_SUBSCRIBED) || np_is_pick()) return;
    int marked = 0;
    for (int i = 0; i < np_display_n(); ++i)
        if (m1_sel_is(&np.sel, i) && np_sel_can((void *)0, i)) ++marked;
    if (marked <= 0) return;
    char msg[96];
    if (np.manage == 1) {
        if (marked == 1)
            np_copy(msg, sizeof msg, TR("Delete Playlist?"));
        else
            m1_fmt(msg, sizeof msg, TR("Delete %d playlists?"), marked);
    } else {
        if (marked == 1)
            np_copy(msg, sizeof msg, TR("Uncollect Playlist?"));
        else
            m1_fmt(msg, sizeof msg, TR("Uncollect %d playlists?"), marked);
    }
    if (!pod_confirm(msg)) return;
    np_write_ids_free();
    np.write_ids = (char (*)[NE_ID])calloc((unsigned)marked, NE_ID);
    np.write_res = (unsigned char *)calloc((unsigned)marked, 1);
    if (!np.write_ids || !np.write_res) {
        np_write_ids_free();
        return;
    }
    int k = 0;
    for (int i = 0; i < np_display_n() && k < marked; ++i) {
        if (!m1_sel_is(&np.sel, i) || !np_sel_can((void *)0, i)) continue;
        int raw = np_display_raw(i);
        if (raw < 0 || raw >= np.rows.n) continue;
        np_copy(np.write_ids[k], NE_ID, np.rows.v[raw].id);
        if (np.write_ids[k][0]) ++k;
    }
    if (!k) {
        np_write_ids_free();
        return;
    }
    np.write_n = k;
    np.write_pos = 0;
    np.write_failed = 0;
    np.write_fail_code = 0;
    np_write_done();
    np_manage_send_next();
    np_manage_sync();
}

static int np_create_name_ok(const char *text, char *out, unsigned cap) {
    if (!text || !out || cap < 2) return 0;
    unsigned a = 0, b = (unsigned)strlen(text);
    while (a < b && text[a] == ' ') ++a;
    while (b > a && text[b - 1] == ' ') --b;
    if (b <= a) return 0;
    unsigned len = b - a;
    if (len > 63 || len + 1 > cap) return 0;
    for (unsigned i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)text[a + i];
        if (c < 0x20 || c == 0x7f) return 0;
    }
    memcpy(out, text + a, len);
    out[len] = 0;
    return 1;
}

static void np_create_start(void) {
    if (!np.win || np_write_busy()) return;
    keyboard_open(TR("New Playlist"), TR("msg_newplaylists"), (const char *)0, np_create_name_done, (kb_cancel_fn)0,
                  KB_DONE);
}

static void np_create_name_done(const char *text) {
    if (!np.win) return;
    char clean[64];
    if (!np_create_name_ok(text, clean, sizeof clean)) return;
    np_copy(np.create_name, sizeof np.create_name, clean);
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    int group = np_list_group(kind);
    np.card_mode = NP_CARD_PRIVACY;
    np_card_config(kind, group);
    vs_menu(&np.vs, 1, 0, 0, 1);
    np.dirty = 1;
    np_redraw();
}

static void np_create_privacy(int privacy) {
    if (!np.win || !np.create_name[0] || np_write_busy()) return;
    unsigned gen = ++np_seq;
    if (!gen) gen = ++np_seq;
    int pick = np_is_pick();
    int r = ne_api_playlist_create(np.create_name, privacy, gen);
    if (r != NE_OK) {
        np.create_name[0] = 0;
        np_write_fail(r);
        np.dirty = 1;
        return;
    }
    np.write_kind = NE_KIND_PLAYLIST_CREATE;
    np.write_op = NP_WRITE_CREATE_OP;
    np.write_gen = gen;
    np.write_deadline = (unsigned)time_now_ms() + NP_WRITE_TIMEOUT_MS;
    np.write_pick = pick;
    np.write_privacy = privacy;
    np_copy(np.write_text, sizeof np.write_text, np.create_name);
    np_nav_sync();
}

static void np_insert_created_row(const char *pid, const char *name, int front) {
    if (!pid || !pid[0]) return;
    int n = np.rows.n;
    ne_row_t *nv = (ne_row_t *)calloc((unsigned)(n + 1), sizeof *nv);
    if (!nv) return;
    int at = 0;
    if (!front && n > 0) {
        at = 0;
        while (at < n && (np.rows.v[at].flags & NE_ROW_LIKED)) ++at;
    }
    if (n > 0 && np.rows.v) {
        if (at > 0) memcpy(nv, np.rows.v, (unsigned)at * sizeof *nv);
        memcpy(nv + at + 1, np.rows.v + at, (unsigned)(n - at) * sizeof *nv);
        free(np.rows.v);
    }
    ne_row_t *r = &nv[at];
    r->kind = NE_ROW_PLAYLIST;
    r->flags = NE_ROW_OWNED;
    np_copy(r->id, sizeof r->id, pid);
    np_copy(r->title, sizeof r->title, name ? name : "");
    r->track_count = 0;
    np.rows.v = nv;
    np.rows.n = n + 1;
    np_order_sync(0);
}

static void np_list_insert_created(const char *pid, const char *name) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    if (np.stack[np.depth].kind != NP_MY_CREATED || np_is_pick()) return;
    np_insert_created_row(pid, name, 0);
}

static void np_pick_insert_created(const char *pid, const char *name) {
    if (!np_is_pick()) return;
    np_insert_created_row(pid, name, 1);
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static int np_info_ready(np_frame_t **out) {
    if (!np.win || !np.logged || np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_INFO || !f->id[0] || !np_detail_editable(f->id)) return 0;
    if (out) *out = f;
    return 1;
}

static void np_info_fill_rows(void) {
    np_clear_rows();
    np_frame_t *f = (np_frame_t *)0;
    if (!np_info_ready(&f)) return;
    ne_row_t *rv = (ne_row_t *)calloc(NP_PI_N, sizeof *rv);
    if (!rv) return;
    static const char *const ART[NP_PI_N] = {"pod_ic_vsedit", "pod_ic_vseditinfo", "pod_ic_playlists",
                                             "pod_ic_vssettings", "pod_ic_vstrash"};
    static const char *const KEY[NP_PI_N] = {"Name", "Description", "Tags", "Privacy", "Delete Playlist"};
    for (int i = 0; i < NP_PI_N; ++i) {
        rv[i].kind = NE_ROW_PLAYLIST;
        np_copy(rv[i].art, sizeof rv[i].art, ART[i]);
        np_copy(rv[i].title, sizeof rv[i].title, TR(KEY[i]));
    }
    if (np.detail.name[0])
        np_copy(rv[NP_PI_NAME].sub, sizeof rv[NP_PI_NAME].sub, np.detail.name);
    else
        np_copy(rv[NP_PI_NAME].sub, sizeof rv[NP_PI_NAME].sub, f->title);
    if (np.detail.description[0])
        np_copy(rv[NP_PI_DESC].sub, sizeof rv[NP_PI_DESC].sub, np.detail.description);
    else
        np_copy(rv[NP_PI_DESC].sub, sizeof rv[NP_PI_DESC].sub, TR("Add a description"));
    if (np.detail.tags[0])
        np_copy(rv[NP_PI_TAGS].sub, sizeof rv[NP_PI_TAGS].sub, np.detail.tags);
    else
        np_copy(rv[NP_PI_TAGS].sub, sizeof rv[NP_PI_TAGS].sub, TR("None"));
    np_copy(rv[NP_PI_PRIVACY].sub, sizeof rv[NP_PI_PRIVACY].sub, TR(np.detail.privacy == 10 ? "Private" : "Public"));
    np.rows.v = rv;
    np.rows.n = NP_PI_N;
}

static int np_info_row(int row) {
    if (row < 0 || row >= NP_PI_N || np_write_busy()) return -1;
    if (!np_info_ready((np_frame_t **)0)) return -1;
    return row;
}

static void np_info_open(const char *pid, const char *name) {
    if (!np.win || !pid || !pid[0] || np_write_busy() || np.depth < 0 || np.depth >= NP_FRAMES - 1) return;
    if (np_detail_fresh_for(pid) && !np_detail_editable(pid)) return;
    np_push(NP_PLAYLIST_INFO, 0, name ? name : "", pid);
}

static void np_info_apply_meta(const char *pid, int row, const char *text, int privacy) {
    if (!pid || !pid[0]) return;
    if (!strcmp(np.detail_pid, pid)) {
        if (row == NP_PI_NAME)
            np_copy(np.detail.name, sizeof np.detail.name, text ? text : "");
        else if (row == NP_PI_DESC)
            np_copy(np.detail.description, sizeof np.detail.description, text ? text : "");
        else if (row == NP_PI_TAGS)
            np_copy(np.detail.tags, sizeof np.detail.tags, text ? text : "");
        else if (row == NP_PI_PRIVACY)
            np.detail.privacy = (unsigned char)privacy;
    }
    for (int i = 0; i <= np.depth && i < NP_FRAMES; ++i) {
        np_frame_t *g = &np.stack[i];
        if ((g->kind != NP_PLAYLIST_TRACKS && g->kind != NP_PLAYLIST_INFO) || strcmp(g->id, pid)) continue;
        if (row == NP_PI_NAME) {
            np_copy(g->title, sizeof g->title, text ? text : "");
            g->title_key = 0;
        } else if (row == NP_PI_PRIVACY)
            g->privacy = privacy == 10 ? 1 : 0;
    }
    np_invalidate_playlist_cache(pid);
    np_invalidate_playlist_lists();
    if (np.depth >= 0 && np.stack[np.depth].kind == NP_PLAYLIST_INFO && !strcmp(np.stack[np.depth].id, pid)) {
        np_info_fill_rows();
        np_order_sync(0);
        np_update_layout();
        np_set_title();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        np_redraw();
    }
    np_detail_request_bg();
}

static void np_collect_apply(const char *pid, int collect) {
    if (!pid || !pid[0]) return;
    if (!strcmp(np.detail_pid, pid)) np.detail.subscribed = collect ? 1 : 0;
    for (int i = 0; i <= np.depth && i < NP_FRAMES; ++i) {
        np_frame_t *g = &np.stack[i];
        if ((g->kind != NP_PLAYLIST_TRACKS && g->kind != NP_PLAYLIST_INFO) || strcmp(g->id, pid)) continue;
        g->subscribed = collect ? 1 : 0;
        if (collect) g->owned = 0;
    }
    np_invalidate_playlist_cache(pid);
    np_invalidate_playlist_lists();
    pod_toast(TR(collect ? "Collected" : "Uncollected"));
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
    np_detail_request_bg();
}

static void np_info_apply_delete(const char *pid) {
    if (!pid || !pid[0]) return;
    np_invalidate_playlist_cache(pid);
    np_invalidate_playlist_lists();
    np_detail_clear();
    if (np.depth >= 0 && np.stack[np.depth].kind == NP_PLAYLIST_INFO && !strcmp(np.stack[np.depth].id, pid)) --np.depth;
    if (np.depth >= 0 && np.stack[np.depth].kind == NP_PLAYLIST_TRACKS && !strcmp(np.stack[np.depth].id, pid))
        --np.depth;
    if (np.depth < 0) np.depth = 0;
    int off = np.stack[np.depth].scroll;
    np.force_refresh = 1;
    np_load(0);
    int max = np_content_h() - GRID_VIEW_H;
    if (max < 0) max = 0;
    if (off > max) off = max;
    if (off > 0 && np.sv) {
        widget_set_prop_int(np.sv, "yoffset", off);
        np_title_update();
        np.dirty = 1;
        np_redraw();
    }
    pod_toast(TR("Playlist Deleted"));
}

static void np_collect_toggle(int collect) {
    if (!np.win || !np.logged || np.depth < 0 || np.depth >= NP_FRAMES || np_write_busy()) return;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_TRACKS || !f->id[0] || np_detail_liked(f) || !np_detail_fresh_for(f->id)) return;
    if (f->owned && !f->subscribed) return;
    if (!collect && !pod_confirm(TR("Uncollect Playlist?"))) return;
    unsigned gen = ++np_seq;
    if (!gen) gen = ++np_seq;
    int r = ne_api_playlist_sub(f->id, collect ? 1 : 0, gen);
    if (r != NE_OK) {
        np_write_fail(r);
        np_update_layout();
        np_update_status();
        np.dirty = 1;
        np_redraw();
        return;
    }
    np.write_kind = NE_KIND_PLAYLIST_SUB;
    np.write_op = NP_WRITE_COLLECT_OP;
    np.write_gen = gen;
    np.write_deadline = (unsigned)time_now_ms() + NP_WRITE_TIMEOUT_MS;
    np.write_collect = collect ? 1 : 0;
    np_copy(np.write_pid, sizeof np.write_pid, f->id);
    np_update_status();
    np.dirty = 1;
    np_redraw();
}

static void np_info_meta_send(int row, int op, const char *text, int privacy) {
    np_frame_t *f = (np_frame_t *)0;
    if (!np_info_ready(&f) || np_write_busy()) return;
    unsigned gen = ++np_seq;
    if (!gen) gen = ++np_seq;
    int r = ne_api_playlist_meta(f->id, op, text, privacy, gen);
    if (r != NE_OK) {
        np_write_fail(r);
        np_update_layout();
        np_update_status();
        np.dirty = 1;
        np_redraw();
        return;
    }
    np.write_kind = NE_KIND_PLAYLIST_UPDATE;
    np.write_op = NP_WRITE_META_OP;
    np.write_gen = gen;
    np.write_deadline = (unsigned)time_now_ms() + NP_WRITE_TIMEOUT_MS;
    np.write_row = row;
    np.write_privacy = privacy;
    np_copy(np.write_pid, sizeof np.write_pid, f->id);
    np_copy(np.write_text, sizeof np.write_text, text ? text : "");
    np_update_status();
    np.dirty = 1;
    np_redraw();
}

static void np_info_privacy_send(int privacy) {
    if (privacy != 0 && privacy != 10) return;
    np_frame_t *f = (np_frame_t *)0;
    if (!np_info_ready(&f) || np_write_busy()) return;
    if ((np.detail.privacy == 10 ? 10 : 0) == privacy) return;
    np_info_meta_send(NP_PI_PRIVACY, NE_PL_META_PRIVACY, (const char *)0, privacy);
}

static void np_info_delete_send(void) {
    np_frame_t *f = (np_frame_t *)0;
    if (!np_info_ready(&f) || np_write_busy()) return;
    if (!pod_confirm(TR("Delete Playlist?"))) return;
    unsigned gen = ++np_seq;
    if (!gen) gen = ++np_seq;
    int r = ne_api_playlist_delete(f->id, gen);
    if (r != NE_OK) {
        np_write_fail(r);
        np_update_layout();
        np_update_status();
        np.dirty = 1;
        np_redraw();
        return;
    }
    np.write_kind = NE_KIND_PLAYLIST_DELETE;
    np.write_op = NP_WRITE_INFO_DEL_OP;
    np.write_gen = gen;
    np.write_deadline = (unsigned)time_now_ms() + NP_WRITE_TIMEOUT_MS;
    np_copy(np.write_pid, sizeof np.write_pid, f->id);
    np_update_status();
    np.dirty = 1;
    np_redraw();
}

static void np_info_name_done(const char *text) {
    if (!np_info_ready((np_frame_t **)0) || np_write_busy()) return;
    char clean[64];
    if (!np_create_name_ok(text, clean, sizeof clean)) return;
    if (!strcmp(clean, np.detail.name)) return;
    np_info_meta_send(NP_PI_NAME, NE_PL_META_NAME, clean, 0);
}

static void np_info_desc_done(const char *text) {
    if (!np_info_ready((np_frame_t **)0) || np_write_busy()) return;
    const char *s = text ? text : "";
    if (strlen(s) > NE_DESC_MAX) return;
    if (!strcmp(s, np.detail.description)) return;
    np_info_meta_send(NP_PI_DESC, NE_PL_META_DESC, s, 0);
}

static int np_info_tags_norm(const char *s, char *out, unsigned cap) {
    if (!s || !out || !cap) return 0;
    unsigned n = (unsigned)strlen(s);
    if (n > NE_TAGS_MAX) return 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7f) return 0;
    }
    unsigned o = 0, i = 0;
    out[0] = 0;
    while (i <= n) {
        unsigned a = i;
        while (i < n && s[i] != ';') ++i;
        unsigned b = i;
        while (a < b && s[a] == ' ') ++a;
        while (b > a && s[b - 1] == ' ') --b;
        if (b > a) {
            int dup = 0;
            for (unsigned k = 0; k < o;) {
                unsigned e = k;
                while (e < o && out[e] != ';') ++e;
                if (e - k == b - a) {
                    unsigned j = 0;
                    while (j < b - a && out[k + j] == s[a + j]) ++j;
                    if (j == b - a) {
                        dup = 1;
                        break;
                    }
                }
                k = e + 1;
            }
            if (!dup) {
                unsigned need = (o ? 1u : 0u) + (b - a);
                if (o + need + 1 > cap) return 0;
                if (o) out[o++] = ';';
                memcpy(out + o, s + a, b - a);
                o += b - a;
            }
        }
        if (i >= n) break;
        ++i;
    }
    out[o] = 0;
    return 1;
}

static void np_info_tags_done(const char *text) {
    if (!np_info_ready((np_frame_t **)0) || np_write_busy()) return;
    char norm[NE_TAGS_MAX + 1];
    if (!np_info_tags_norm(text ? text : "", norm, sizeof norm)) return;
    if (!strcmp(norm, np.detail.tags)) return;
    np_info_meta_send(NP_PI_TAGS, NE_PL_META_TAGS, norm, 0);
}

static void np_info_edit(int row) {
    np_frame_t *f = (np_frame_t *)0;
    if (row < 0 || row >= NP_PI_N || !np_info_ready(&f) || np_write_busy()) return;
    if (row == NP_PI_NAME)
        keyboard_open(TR("Rename Playlist"), TR("msg_newplaylists"), np.detail.name, np_info_name_done, (kb_cancel_fn)0,
                      KB_DONE);
    else if (row == NP_PI_DESC)
        keyboard_open(TR("Description"), TR("Add a description"), np.detail.description, np_info_desc_done,
                      (kb_cancel_fn)0, KB_DONE | KB_LONG);
    else if (row == NP_PI_TAGS)
        keyboard_open(TR("Tags"), TR("Separate tags with ;"), np.detail.tags, np_info_tags_done, (kb_cancel_fn)0,
                      KB_DONE | KB_LONG);
    else if (row == NP_PI_PRIVACY) {
        if (!np.vs.card) return;
        nerowmenu_close(&np.rm);
        nerowmenu_close(&np.popup);
        np.card_mode = NP_CARD_PRIVACY_INFO;
        np_card_config(f->kind, np_list_group(f->kind));
        vs_menu(&np.vs, 1, np.detail.privacy == 10 ? 1 : 0, 0, 1);
        np.dirty = 1;
        np_redraw();
    } else if (row == NP_PI_DELETE)
        np_info_delete_send();
}

/* ---- Playlist / track reordering and the Change Song Sort page ---- */

static void np_rows_move_idx(int from, int to) {
    if (from < 0 || to < 0 || from >= np.rows.n || to >= np.rows.n || from == to || !np.rows.v) return;
    ne_row_t tmp = np.rows.v[from];
    if (from < to)
        memmove(&np.rows.v[from], &np.rows.v[from + 1], (unsigned)(to - from) * sizeof(ne_row_t));
    else
        memmove(&np.rows.v[to + 1], &np.rows.v[to], (unsigned)(from - to) * sizeof(ne_row_t));
    np.rows.v[to] = tmp;
}

static int np_manage_sortable_row(int r) {
    if (r < 0 || r >= np_display_n()) return 0;
    int raw = np_display_raw(r);
    if (raw < 0 || raw >= np.rows.n) return 0;
    ne_row_t *row = &np.rows.v[raw];
    return row->kind == NE_ROW_PLAYLIST && (row->flags & NE_ROW_OWNED) && !(row->flags & NE_ROW_SUBSCRIBED) &&
           !(row->flags & NE_ROW_LIKED);
}

static int np_manage_reorder_on(void) {
    if (!np.manage || np.manage != 1 || !np.handle) return 0;
    if (!np.win || np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    if (np.stack[np.depth].kind != NP_MY_CREATED || np_is_pick()) return 0;
    if (np.lview[NP_LIST_PLAYLIST] != NP_VIEW_LIST) return 0;
    if (np.lsort[NP_LIST_PLAYLIST] != 0 || np.lrev[NP_LIST_PLAYLIST] != 0) return 0;
    if (np.loading || np.waiting_kind || np.page_loading_more || np.page_error || np.page_more || np.rows.truncated ||
        np.error_key || np.refreshing || np.cache_stale)
        return 0;
    if (np.rows.n <= 0 || np.rows.n > NE_ROWS_MAX) return 0;
    for (int i = 0; i < np_display_n(); ++i)
        if (np_manage_sortable_row(i)) return 1;
    return 0;
}

static int np_edit_reorder_on(void) {
    if (!np.edit_mode || !np.select || !np.handle) return 0;
    if (!np.win || np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_TRACKS || !np.edit_pid[0] || strcmp(f->id, np.edit_pid)) return 0;
    if (!np_detail_editable(np.edit_pid) || !np.detail.complete || np.detail.nids <= 0 || np.detail.nids > NE_ROWS_MAX)
        return 0;
    if (np.rows.truncated || np.rows.n != np.detail.nids) return 0;
    if (!np.edit_snapshot || np.edit_snapshot_n != np.rows.n) return 0;
    return 1;
}

static int np_row_has_handle(int r) {
    if (np.depth < 0 || np.depth >= NP_FRAMES || !np.handle) return 0;
    int kind = np.stack[np.depth].kind;
    if (kind == NP_MY_CREATED && np.manage == 1) return np_manage_reorder_on() && np_manage_sortable_row(r);
    if (kind == NP_PLAYLIST_TRACKS && np.edit_mode && np_edit_reorder_on()) {
        if (r < 0 || r >= np.rows.n) return 0;
        int raw = np_display_raw(r);
        return raw >= 0 && raw < np.rows.n && np_is_song_row(&np.rows.v[raw]);
    }
    return 0;
}

static int np_lift_base_idx(void) {
    if (np.manage == 1 && np_display_n() > 0 && np_manage_sortable_row(0) == 0) return 1;
    return 0;
}

static int np_lift_begin(int r, void *e) {
    if (!np.win || !np.view || !np.sv || !e || np.lift.on) return 0;
    if (!np_row_has_handle(r)) return 0;
    if (np_write_busy() || np.po_phase) return 0;
    int kind = np.stack[np.depth].kind;
    int base = kind == NP_MY_CREATED ? np_lift_base_idx() : 0;
    if (r < base || r >= np_display_n()) return 0;
    np.lift.sv = np.sv, np.lift.view = np.view;
    np.lift.row = np_row_h(kind);
    np.lift.top = np_rows_top(kind) + base * np.lift.row;
    np.lift.count = np_display_n() - base;
    int max = np_content_h() - GRID_VIEW_H;
    np.lift.max = max > 0 ? max : 0;
    np.lift.moved = (void (*)(void))0;
    np.lift_ctx = kind == NP_MY_CREATED ? NP_LIFT_MANAGE : NP_LIFT_EDIT;
    np.lift_base = base;
    np.down = 0;
    np.press = 0;
    m1_lift_start(&np.lift, r - base, e);
    return 1;
}

static void np_lift_end_ui(void) {
    if (np.lift.on) m1_lift_end(&np.lift, 1);
    np.lift_ctx = NP_LIFT_NONE;
}

static void np_lift_drop_event(void *e) {
    if (!np.lift.on) return;
    int ctx = np.lift_ctx, base = np.lift_base, from = 0, to = 0;
    np.down = 0;
    np.press = 0;
    grid_press_end(&np.down, &np.press, np.sv);
    if (m1_lift_drop(&np.lift, e, &from, &to)) {
        if (ctx == NP_LIFT_MANAGE)
            np_manage_reorder_drop(base + from, base + to);
        else if (ctx == NP_LIFT_EDIT)
            np_edit_reorder_drop(base + from, base + to);
    }
    np.lift_ctx = NP_LIFT_NONE;
}

static const char *np_po_fail_key(int code, int list) {
    if (code == NE_NOWIFI || code == NE_NOCLOCK || code == NE_NOCERT || code == NE_AUTH || code == NE_BLOCKED)
        return np_write_key(code);
    return list ? "Can't reorder playlist" : "Try Again";
}

static void np_po_clear(void) {
    free(np.po_ids);
    np.po_ids = (char (*)[NE_ID])0;
    np.po_phase = np.po_ctx = np.po_moved = 0;
    np.po_from = np.po_to = np.po_n = 0;
    np.po_gen = np.po_deadline = 0;
    np.po_pid[0] = 0;
}

static void np_po_drop(void) {
    if (np.po_phase == NP_RO_REQUEST && np.po_gen) {
        int kind = np.po_ctx == NP_RO_CTX_MANAGE ? NE_KIND_PLAYLIST_ORDER : NE_KIND_PLAYLIST_TRACK_ORDER;
        ne_api_drop(kind, np.po_gen);
    } else if (np.po_phase == NP_RO_READBACK && np.po_gen)
        ne_api_drop(NE_KIND_ROWS, np.po_gen);
}

static void np_po_rollback(void) {
    if (!np.po_moved) return;
    if (np.po_ctx == NP_RO_CTX_MANAGE || np.po_ctx == NP_RO_CTX_EDIT) {
        np_rows_move_idx(np.po_to, np.po_from);
        if (np.sel.bits) m1_sel_move(&np.sel, np.po_to, np.po_from);
        np_tiles_drop();
        np_order_sync(0);
    }
    np.po_moved = 0;
}

static void np_po_cancel(int rollback) {
    if (!np.po_phase && !np.po_ctx && !np.po_ids) return;
    np_po_drop();
    if (rollback) np_po_rollback();
    np_po_clear();
}

static void np_po_ui_fail(int ctx) {
    if (!np.win) return;
    if (ctx == NP_RO_CTX_EDIT && np.edit_mode) {
        if (np.select && np.sel.bits) m1_sel_head(&np.sel);
        np_sel_sync_actions();
    } else if (ctx == NP_RO_CTX_MANAGE && np.manage) {
        if (np.sel.bits) m1_sel_head(&np.sel);
        np_manage_sync();
    }
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_po_fail(int code, int drop_job) {
    int ctx = np.po_ctx, list = ctx == NP_RO_CTX_MANAGE;
    if (drop_job) np_po_drop();
    np_po_rollback();
    np_po_clear();
    pod_toast(TR(np_po_fail_key(code, list)));
    np_po_ui_fail(ctx);
}

static int np_po_track_same_set(const char *const *ids, int n) {
    if (!np.detail.ids || np.detail.nids != n || n <= 0 || !ids) return 0;
    for (int i = 0; i < n; ++i) {
        int seen = 0;
        for (int k = 0; k < n; ++k)
            if (!strcmp(np.detail.ids[k], ids[i])) {
                seen = 1;
                break;
            }
        if (!seen) return 0;
        for (int k = 0; k < i; ++k)
            if (!strcmp(ids[k], ids[i])) return 0;
    }
    return 1;
}

static void np_order_request_fail(int ctx, int code) {
    np_po_rollback();
    np_po_clear();
    pod_toast(TR(np_po_fail_key(code, ctx == NP_RO_CTX_MANAGE)));
    np_po_ui_fail(ctx);
}

static void np_order_send_manage_fail(int code) {
    np_po_rollback();
    np_po_clear();
    pod_toast(TR(np_po_fail_key(code, 1)));
    np_po_ui_fail(NP_RO_CTX_MANAGE);
}

static int np_order_send_manage(void) {
    int n = 0;
    char (*ids)[NE_ID] = (char (*)[NE_ID])calloc((unsigned)(np.rows.n > 0 ? np.rows.n : 1), NE_ID);
    if (!ids) {
        np_order_send_manage_fail(NE_ERR);
        return 0;
    }
    for (int i = 0; i < np_display_n(); ++i) {
        int raw = np_display_raw(i);
        if (raw < 0 || raw >= np.rows.n) continue;
        ne_row_t *row = &np.rows.v[raw];
        if (row->kind != NE_ROW_PLAYLIST || !(row->flags & NE_ROW_OWNED) || (row->flags & NE_ROW_SUBSCRIBED) ||
            (row->flags & NE_ROW_LIKED))
            continue;
        np_copy(ids[n], NE_ID, row->id);
        if (ids[n][0]) ++n;
    }
    if (n <= 0 || n > NE_ROWS_MAX) {
        free(ids);
        np_order_send_manage_fail(NE_ERR);
        return 0;
    }
    const char **ptrs = (const char **)calloc((unsigned)n, sizeof *ptrs);
    if (!ptrs) {
        free(ids);
        np_order_send_manage_fail(NE_ERR);
        return 0;
    }
    for (int i = 0; i < n; ++i) ptrs[i] = ids[i];
    unsigned gen = ++np_seq;
    if (!gen) gen = ++np_seq;
    int r = ne_api_playlist_order(ptrs, n, gen);
    free(ptrs);
    if (r != NE_OK) {
        free(ids);
        np_order_send_manage_fail(r);
        return 0;
    }
    np.po_phase = NP_RO_REQUEST;
    np.po_ctx = NP_RO_CTX_MANAGE;
    np.po_moved = 1;
    np.po_ids = ids;
    np.po_n = n;
    np.po_gen = gen;
    np.po_deadline = (unsigned)time_now_ms() + NP_WRITE_TIMEOUT_MS;
    return 1;
}

static void np_manage_reorder_drop(int from, int to) {
    if (!np_manage_reorder_on() || np_write_busy() || np.po_phase) return;
    if (from < 0 || to < 0 || from >= np_display_n() || to >= np_display_n() || from == to) return;
    if (!np_manage_sortable_row(from) || !np_manage_sortable_row(to)) return;
    np.po_ctx = NP_RO_CTX_MANAGE;
    np.po_from = from;
    np.po_to = to;
    np.po_moved = 1;
    np_rows_move_idx(from, to);
    if (np.sel.bits) m1_sel_move(&np.sel, from, to);
    np_tiles_drop();
    np_order_sync(0);
    if (np.sel.bits) m1_sel_head(&np.sel);
    np_manage_sync();
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
    np_order_send_manage();
}

static void np_edit_reorder_drop(int from, int to) {
    if (!np_edit_reorder_on() || np_write_busy() || np.po_phase) return;
    if (from < 0 || to < 0 || from >= np.rows.n || to >= np.rows.n || from == to) return;
    np.po_ctx = NP_RO_CTX_EDIT;
    np.po_from = from;
    np.po_to = to;
    np.po_moved = 1;
    np_rows_move_idx(from, to);
    if (np.sel.bits) m1_sel_move(&np.sel, from, to);
    np_tiles_drop();
    np_order_sync(0);
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
    char (*ids)[NE_ID] = (char (*)[NE_ID])calloc((unsigned)np.rows.n, NE_ID);
    const char **ptrs = (const char **)calloc((unsigned)np.rows.n, sizeof *ptrs);
    if (!ids || !ptrs) {
        free(ids);
        free(ptrs);
        np_order_request_fail(NP_RO_CTX_EDIT, NE_ERR);
        return;
    }
    int n = 0;
    for (int i = 0; i < np.rows.n; ++i) {
        int raw = np_display_raw(i);
        if (raw < 0 || raw >= np.rows.n || !np_is_song_row(&np.rows.v[raw])) continue;
        np_copy(ids[n], NE_ID, np.rows.v[raw].id);
        if (ids[n][0]) ++n;
    }
    for (int i = 0; i < n; ++i) ptrs[i] = ids[i];
    if (n <= 0 || n != np.rows.n || n != np.detail.nids || !np_po_track_same_set(ptrs, n)) {
        free(ids);
        free(ptrs);
        np_order_request_fail(NP_RO_CTX_EDIT, NE_ERR);
        return;
    }
    unsigned gen = ++np_seq;
    if (!gen) gen = ++np_seq;
    int r = ne_api_playlist_tracks_order(np.edit_pid, ptrs, n, gen);
    free(ptrs);
    if (r != NE_OK) {
        free(ids);
        np_order_request_fail(NP_RO_CTX_EDIT, r);
        return;
    }
    np.po_phase = NP_RO_REQUEST;
    np.po_ctx = NP_RO_CTX_EDIT;
    np.po_moved = 1;
    np.po_ids = ids;
    np.po_n = n;
    np_copy(np.po_pid, sizeof np.po_pid, np.edit_pid);
    np.po_gen = gen;
    np.po_deadline = (unsigned)time_now_ms() + NP_WRITE_TIMEOUT_MS;
}

static void np_edit_order_apply(ne_result_t *r) {
    char pid[NE_ID];
    np_copy(pid, sizeof pid, np.po_pid);
    int off = np_off();
    np_edit_marks_capture();
    np_po_clear();
    np_clear_rows();
    np.rows = r->rows;
    memset(&r->rows, 0, sizeof r->rows);
    np_detail_take(pid, &r->pl);
    np.page_offset = 0, np.page_more = 0, np.page_loading_more = 0, np.page_error = 0;
    np.loading = 0, np.error_key = 0, np.waiting_kind = 0, np.req_gen = 0, np.wait_deadline = 0;
    np.refreshing = 0, np.cache_stale = 0, np.cache_hit = 0, np.detail_refreshing = 0, np.detail_need_pending = 0;
    np_filter_rows(&np.rows, NP_PLAYLIST_TRACKS);
    np_order_sync(0);
    if (np.edit_mode && np.edit_pid[0]) {
        np.edit_info = 1;
        np_edit_setup_selection(2);
        np_edit_marks_clear();
    }
    np_invalidate_playlist_cache(pid);
    np.cache_ok = 0;
    np.cache_key[0] = 0;
    np.cache_dirty = 0;
    np_update_layout();
    int max = np_content_h() - GRID_VIEW_H;
    if (max < 0) max = 0;
    if (off > max) off = max;
    if (off < 0) off = 0;
    if (np.sv) widget_set_prop_int(np.sv, "yoffset", off);
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_po_tick(unsigned now) {
    if (!np.po_phase) return;
    ne_result_t r;
    if (np.po_phase == NP_RO_REQUEST) {
        int kind = np.po_ctx == NP_RO_CTX_MANAGE ? NE_KIND_PLAYLIST_ORDER : NE_KIND_PLAYLIST_TRACK_ORDER;
        if (np.po_gen && ne_api_take_match(kind, np.po_gen, &r)) {
            int code = r.code;
            ne_result_free(&r);
            if (code != NE_OK) {
                np_po_fail(code, 0);
                return;
            }
            if (np.po_ctx == NP_RO_CTX_MANAGE) {
                np_po_clear();
                np_invalidate_playlist_lists();
                return;
            }
            unsigned gen = ++np_seq;
            if (!gen) gen = ++np_seq;
            const char *uid = np.uid[0] ? np.uid : (const char *)0;
            int rr = ne_api_playlist_detail(np.po_pid, uid, gen);
            if (rr != NE_OK) {
                np_po_fail(rr, 0);
                return;
            }
            np.po_phase = NP_RO_READBACK;
            np.po_gen = gen;
            np.po_deadline = now + NP_WRITE_TIMEOUT_MS;
            return;
        }
        if (np.po_deadline && (int)(now - np.po_deadline) >= 0 && np.po_gen) {
            ne_api_drop(kind, np.po_gen);
            np_po_fail(NE_ERR, 0);
        }
        return;
    }
    if (np.po_gen && ne_api_take_match(NE_KIND_ROWS, np.po_gen, &r)) {
        int code = r.code, ok = 0;
        if (code == NE_OK && r.pl.complete && r.pl.nids == np.po_n && r.pl.ids && np.po_ids) {
            ok = 1;
            for (int i = 0; i < np.po_n; ++i)
                if (strcmp(r.pl.ids[i], np.po_ids[i])) {
                    ok = 0;
                    break;
                }
        }
        if (!ok) {
            ne_result_free(&r);
            np_po_fail(code == NE_OK ? NE_ERR : code, 0);
            return;
        }
        if (np.po_ctx == NP_RO_CTX_EDIT)
            np_edit_order_apply(&r);
        else if (np.po_ctx == NP_RO_CTX_SORT)
            np_sort_order_apply(&r);
        ne_result_free(&r);
        return;
    }
    if (np.po_deadline && (int)(now - np.po_deadline) >= 0 && np.po_gen) {
        ne_api_drop(NE_KIND_ROWS, np.po_gen);
        np_po_fail(NE_ERR, 0);
    }
}

static void np_sort_close_restore(void) {
    if (np.depth > 0 && np.stack[np.depth].kind == NP_PLAYLIST_SORT) --np.depth;
    if (np.depth < 0) np.depth = 0;
    np_clear_rows();
    if (np.sort_back_valid) {
        np.rows = np.sort_back;
        memset(&np.sort_back, 0, sizeof np.sort_back);
        np.sort_back_valid = 0;
    }
    np.page_offset = 0, np.page_more = 0, np.page_loading_more = 0, np.page_error = 0;
    np.loading = 0, np.error_key = 0, np.waiting_kind = 0, np.req_gen = 0, np.wait_deadline = 0;
    np.refreshing = 0, np.cache_stale = 0, np.cache_hit = 0, np.detail_refreshing = 0, np.detail_need_pending = 0;
    np.cache_ok = 0;
    np.cache_key[0] = 0;
    np.cache_dirty = 0;
    np_order_sync(0);
    np_set_title();
    np_update_layout();
    np_update_status();
    np_title_update();
    int off = np.stack[np.depth].scroll;
    int max = np_content_h() - GRID_VIEW_H;
    if (max < 0) max = 0;
    if (off > max) off = max;
    if (off < 0) off = 0;
    if (np.sv) widget_set_prop_int(np.sv, "yoffset", off);
    np.dirty = 1;
    np_redraw();
}

static void np_sort_back(void) {
    if (np.po_phase && np.po_ctx == NP_RO_CTX_SORT) np_po_cancel(0);
    if (np.waiting_kind == NE_KIND_ROWS && np.req_gen) ne_api_drop(NE_KIND_ROWS, np.req_gen);
    np.waiting_kind = 0;
    np.req_gen = 0;
    np.wait_deadline = 0;
    np_sort_close_restore();
}

static void np_sort_order_apply(ne_result_t *r) {
    char pid[NE_ID];
    np_copy(pid, sizeof pid, np.po_pid);
    np_po_clear();
    ne_rows_t newrows = r->rows;
    memset(&r->rows, 0, sizeof r->rows);
    np_clear_rows();
    if (np.sort_back_valid) {
        ne_rows_free(&np.sort_back);
        np.sort_back_valid = 0;
    }
    if (np.depth > 0 && np.stack[np.depth].kind == NP_PLAYLIST_SORT && !strcmp(np.stack[np.depth].id, pid)) --np.depth;
    if (np.depth < 0) np.depth = 0;
    np.rows = newrows;
    np_detail_take(pid, &r->pl);
    np.page_offset = 0, np.page_more = 0, np.page_loading_more = 0, np.page_error = 0;
    np.loading = 0, np.error_key = 0, np.waiting_kind = 0, np.req_gen = 0, np.wait_deadline = 0;
    np.refreshing = 0, np.cache_stale = 0, np.cache_hit = 0, np.detail_refreshing = 0, np.detail_need_pending = 0;
    np_filter_rows(&np.rows, NP_PLAYLIST_TRACKS);
    np_order_sync(0);
    np_invalidate_playlist_cache(pid);
    np.cache_ok = 0;
    np.cache_key[0] = 0;
    np.cache_dirty = 0;
    if (np.lsort[NP_LIST_SONG] != 0 || np.lrev[NP_LIST_SONG] != 0) {
        np.lsort[NP_LIST_SONG] = 0;
        np.lrev[NP_LIST_SONG] = 0;
        np_order_sync(0);
    }
    np_set_title();
    np_update_layout();
    np_update_status();
    np_title_update();
    int off = np.stack[np.depth].scroll;
    int max = np_content_h() - GRID_VIEW_H;
    if (max < 0) max = 0;
    if (off > max) off = max;
    if (off < 0) off = 0;
    if (np.sv) widget_set_prop_int(np.sv, "yoffset", off);
    np.dirty = 1;
    np_redraw();
}

static const char *const NP_SORT_KEYS[NP_SORT_N] = {
    "Manual Sort", "Added Newest First", "Added Oldest First",          "By Song Title",
    "By Album",    "By Artist",          "Keep Unavailable Songs Last",
};
static const char *const NP_SORT_ICONS[NP_SORT_N] = {
    "pod_ic_songs",  "pod_ic_recentadd", "pod_ic_recentadd", "pod_ic_songs",
    "pod_ic_albums", "pod_ic_artists",   "pod_ic_playlists",
};

static void np_sort_fill_rows(void) {
    np_clear_rows();
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_SORT || !np_detail_editable(f->id) || !np.detail.complete) return;
    ne_row_t *rv = (ne_row_t *)calloc(NP_SORT_N, sizeof *rv);
    if (!rv) return;
    for (int i = 0; i < NP_SORT_N; ++i) {
        rv[i].kind = NE_ROW_PLAYLIST;
        np_copy(rv[i].art, sizeof rv[i].art, NP_SORT_ICONS[i]);
        np_copy(rv[i].title, sizeof rv[i].title, TR(NP_SORT_KEYS[i]));
    }
    np.rows.v = rv;
    np.rows.n = NP_SORT_N;
}

static int np_sort_frame(void) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    return np.stack[np.depth].kind == NP_PLAYLIST_SORT;
}

static int np_sort_has_snapshot(void) {
    if (!np_sort_frame()) return 0;
    np_frame_t *f = &np.stack[np.depth];
    return f->id[0] && np_detail_editable(f->id) && np.detail.complete && np.detail.nids <= NE_ROWS_MAX;
}

static void np_sort_open(void) {
    if (!np.win || !np.logged || np_write_busy() || np.depth < 0 || np.depth >= NP_FRAMES - 1) return;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_TRACKS || !f->id[0] || np_is_pick() || !f->owned || f->subscribed || f->favorites ||
        np_detail_liked(f) || np_is_favorites_page())
        return;
    if (np_detail_fresh_for(f->id) && (!np.detail.owned || np.detail.subscribed || np.detail.liked)) return;
    char pid[NE_ID], name[NE_TITLE];
    np_copy(pid, sizeof pid, f->id);
    np_copy(name, sizeof name, np_detail_fresh_for(f->id) && np.detail.name[0] ? np.detail.name : f->title);
    nerowmenu_close(&np.rm);
    nerowmenu_close(&np.popup);
    if (np.sort_back_valid) {
        ne_rows_free(&np.sort_back);
        np.sort_back_valid = 0;
    }
    np.sort_back = np.rows;
    memset(&np.rows, 0, sizeof np.rows);
    np.sort_back_valid = 1;
    np_push(NP_PLAYLIST_SORT, 0, name, pid);
    if (np_detail_fresh_for(pid) && !np.detail.complete) pod_toast(TR("Playlist is too large"));
}

static const char *np_sort_name_at(const void *ctx, unsigned i) {
    const char *const *names = (const char *const *)ctx;
    return names && names[i] ? names[i] : "";
}

static int np_sort_idx_cmp(unsigned a, unsigned b) {
    int row = np.sort_row, d = 0;
    if (row == NP_SORT_NEWEST || row == NP_SORT_OLDEST) {
        unsigned ta = np.sort_at ? np.sort_at[a] : 0, tb = np.sort_at ? np.sort_at[b] : 0;
        int ma = ta == 0, mb = tb == 0;
        if (ma != mb) return ma - mb;
        if (!ma && ta != tb) return row == NP_SORT_NEWEST ? (ta > tb ? -1 : 1) : (ta < tb ? -1 : 1);
    } else if (row == NP_SORT_TITLE || row == NP_SORT_ALBUM || row == NP_SORT_ARTIST) {
        int ma = np.sort_miss ? np.sort_miss[a] : 1, mb = np.sort_miss ? np.sort_miss[b] : 1;
        if (ma != mb) return ma - mb;
        if (!ma && np.sort_keys && np.sort_keys[a] && np.sort_keys[b]) {
            d = cc_key_cmp(np.sort_keys[a], np.sort_keys[b]);
            if (d) return d;
        }
    } else if (row == NP_SORT_UNAVAIL) {
        int ma = np.sort_miss ? np.sort_miss[a] : 0, mb = np.sort_miss ? np.sort_miss[b] : 0;
        if (ma != mb) return ma - mb;
    }
    return a < b ? -1 : a > b;
}

static const ne_row_t *np_sort_track_for(const char *id) {
    if (!id || !id[0] || !np.sort_back_valid || !np.sort_back.v) return (const ne_row_t *)0;
    for (int i = 0; i < np.sort_back.n; ++i)
        if (!strcmp(np.sort_back.v[i].id, id)) return &np.sort_back.v[i];
    return (const ne_row_t *)0;
}

static int np_sort_detail_index(const char *id) {
    if (!id || !np.detail.ids) return -1;
    for (int i = 0; i < np.detail.nids; ++i)
        if (!strcmp(np.detail.ids[i], id)) return i;
    return -1;
}

static int np_sort_compute(int row, const char (*old_ids)[NE_ID], int n, char (*new_ids)[NE_ID]) {
    if (row < NP_SORT_NEWEST || row >= NP_SORT_N || !old_ids || !new_ids || n <= 0 || n > NE_ROWS_MAX) return 0;
    unsigned *idx = (unsigned *)calloc((unsigned)n, sizeof *idx);
    const char **names = (const char **)calloc((unsigned)n, sizeof *names);
    const char **keys = (const char **)0;
    unsigned *at = (unsigned *)calloc((unsigned)n, sizeof *at);
    unsigned char *miss = (unsigned char *)calloc((unsigned)n, 1);
    if (!idx || !names || !at || !miss) {
        free(idx), free(names), free(at), free(miss);
        return 0;
    }
    for (int i = 0; i < n; ++i) idx[i] = (unsigned)i;
    if (row == NP_SORT_NEWEST || row == NP_SORT_OLDEST || row == NP_SORT_UNAVAIL) {
        for (int i = 0; i < n; ++i) {
            int j = np_sort_detail_index(old_ids[i]);
            if (j < 0 && i < np.detail.nids && !strcmp(np.detail.ids[i], old_ids[i])) j = i;
            if (row == NP_SORT_UNAVAIL)
                miss[i] = j >= 0 && np.detail.unavailable ? (np.detail.unavailable[j] ? 1 : 0) : 0;
            else
                at[i] = j >= 0 && np.detail.added_at ? np.detail.added_at[j] : 0;
        }
    } else {
        for (int i = 0; i < n; ++i) {
            const ne_row_t *tr = np_sort_track_for(old_ids[i]);
            const char *nm = "";
            if (tr) nm = row == NP_SORT_TITLE ? tr->title : row == NP_SORT_ALBUM ? tr->album : tr->sub;
            if (!nm) nm = "";
            names[i] = nm;
            miss[i] = (unsigned char)(np_text_missing(nm) ? 1 : 0);
        }
        keys = cc_name_keys((unsigned)n, np_sort_name_at, (const void *)names);
        if (!keys) {
            free(idx), free(names), free(at), free(miss);
            return 0;
        }
    }
    np.sort_keys = keys;
    np.sort_at = at;
    np.sort_miss = miss;
    np.sort_n = n;
    np.sort_row = row;
    cc_heapsort(idx, (unsigned)n, np_sort_idx_cmp);
    for (int i = 0; i < n; ++i) np_copy(new_ids[i], NE_ID, old_ids[idx[i]]);
    np.sort_keys = (const char **)0;
    np.sort_at = (unsigned *)0;
    np.sort_miss = (unsigned char *)0;
    np.sort_n = np.sort_row = 0;
    free(keys), free(idx), free(names), free(at), free(miss);
    return 1;
}

static int np_sort_order_same(const char (*a)[NE_ID], const char (*b)[NE_ID], int n) {
    for (int i = 0; i < n; ++i)
        if (strcmp(a[i], b[i])) return 0;
    return 1;
}

static void np_sort_pick(int row) {
    if (!np_sort_frame() || row < 0 || row >= NP_SORT_N || np_write_busy() || np.po_phase) return;
    np_frame_t *f = &np.stack[np.depth];
    if (!np_sort_has_snapshot()) return;
    if (row == NP_SORT_MANUAL) {
        np_sort_close_restore();
        np_edit_mode_enter();
        return;
    }
    int n = np.detail.nids;
    if (n <= 0) {
        np_sort_close_restore();
        return;
    }
    char (*new_ids)[NE_ID] = (char (*)[NE_ID])calloc((unsigned)n, NE_ID);
    if (!new_ids) return;
    if (!np_sort_compute(row, (const char (*)[NE_ID])np.detail.ids, n, new_ids)) {
        free(new_ids);
        pod_toast(TR("Try Again"));
        return;
    }
    if (np_sort_order_same((const char (*)[NE_ID])np.detail.ids, new_ids, n)) {
        free(new_ids);
        np_sort_close_restore();
        return;
    }
    const char **ptrs = (const char **)calloc((unsigned)n, sizeof *ptrs);
    if (!ptrs) {
        free(new_ids);
        return;
    }
    for (int i = 0; i < n; ++i) ptrs[i] = new_ids[i];
    unsigned gen = ++np_seq;
    if (!gen) gen = ++np_seq;
    int r = ne_api_playlist_tracks_order(f->id, ptrs, n, gen);
    free(ptrs);
    if (r != NE_OK) {
        free(new_ids);
        pod_toast(TR(np_po_fail_key(r, 0)));
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        np_redraw();
        return;
    }
    np.po_phase = NP_RO_REQUEST;
    np.po_ctx = NP_RO_CTX_SORT;
    np.po_moved = 0;
    np.po_ids = new_ids;
    np.po_n = n;
    np_copy(np.po_pid, sizeof np.po_pid, f->id);
    np.po_gen = gen;
    np.po_deadline = (unsigned)time_now_ms() + NP_WRITE_TIMEOUT_MS;
}

static void np_manage_rows_appended(void) {
    if (!np.manage || !np.sel.bits) return;
    char (*keep)[NE_ID] = (char (*)[NE_ID])0;
    int nk = 0, n = np_display_n();
    if (np.sel.nsel > 0) {
        keep = (char (*)[NE_ID])calloc((unsigned)np.sel.nsel, NE_ID);
        if (keep) {
            for (int i = 0; i < n; ++i) {
                if (!m1_sel_is(&np.sel, i) || !np_sel_can((void *)0, i)) continue;
                int raw = np_display_raw(i);
                if (raw < 0 || raw >= np.rows.n) continue;
                np_copy(keep[nk], NE_ID, np.rows.v[raw].id);
                if (keep[nk][0]) ++nk;
            }
        }
    }
    if (!m1_sel_reset(&np.sel, (unsigned)n)) {
        free(keep);
        return;
    }
    np.sel.on = 1;
    if (keep && nk > 0) {
        for (int i = 0; i < n; ++i) {
            if (!np_sel_can((void *)0, i)) continue;
            int raw = np_display_raw(i);
            if (raw < 0 || raw >= np.rows.n) continue;
            for (int j = 0; j < nk; ++j)
                if (!strcmp(np.rows.v[raw].id, keep[j])) {
                    m1_sel_toggle(&np.sel, i);
                    break;
                }
        }
    }
    free(keep);
    m1_sel_head(&np.sel);
    np_manage_sync();
}

static void np_handle_paint(void *canvas, int y) {
    if (!canvas || !np.handle) return;
    int cy = y + (NP_TRACK_H - 1 - SG_HANDLE_PX) / 2, top = cy < 0 ? -cy : 0,
        bottom = cy + SG_HANDLE_PX > GRID_VIEW_H ? GRID_VIEW_H - cy : SG_HANDLE_PX, src[4], dst[4];
    if (bottom <= top) return;
    src[0] = 0, src[1] = top, src[2] = SG_HANDLE_PX, src[3] = bottom - top;
    dst[0] = SG_HANDLE_CX - SG_HANDLE_PX / 2, dst[1] = cy + top, dst[2] = SG_HANDLE_PX, dst[3] = bottom - top;
    canvas_draw_image(canvas, np.handle, src, dst);
}

static void np_write_tick(unsigned now) {
    if (!np.write_kind) return;
    if (np.write_op == NP_WRITE_CREATE_OP) {
        ne_result_t r;
        if (np.write_gen && ne_api_take_match(NE_KIND_PLAYLIST_CREATE, np.write_gen, &r)) {
            int code = r.code;
            char pid[NE_ID], name[NE_TITLE];
            np_copy(pid, sizeof pid, code == NE_OK ? r.id : "");
            np_copy(name, sizeof name, np.write_text);
            int pick = np.write_pick;
            ne_result_free(&r);
            np_write_done();
            np.create_name[0] = 0;
            if (code == NE_OK && pid[0]) {
                np_invalidate_playlist_cache(pid);
                np_invalidate_playlist_lists();
                np.cache_dirty = 0;
                if (pick) {
                    if (np_is_pick()) {
                        np_pick_insert_created(pid, name);
                        if (np.pick_ids && np.pick_n > 0) {
                            char (*ids)[NE_ID] = (char (*)[NE_ID])calloc((unsigned)np.pick_n, NE_ID);
                            if (ids) {
                                for (int i = 0; i < np.pick_n; ++i) np_copy(ids[i], NE_ID, np.pick_ids[i]);
                                np_edit_start_newpick(pid, ids, np.pick_n);
                            }
                        }
                    }
                } else {
                    np_list_insert_created(pid, name);
                    np_push_playlist(name, pid, NE_ROW_OWNED, 1);
                }
            } else {
                pod_toast(TR(np_write_key(code == NE_OK ? NE_ERR : code)));
            }
            np_nav_sync();
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            np_redraw();
            return;
        }
        if (np.write_deadline && (int)(now - np.write_deadline) >= 0 && np.write_gen) {
            ne_api_drop(NE_KIND_PLAYLIST_CREATE, np.write_gen);
            np_write_done();
            np.create_name[0] = 0;
            pod_toast(TR("Try Again"));
            np_nav_sync();
            np.dirty = 1;
        }
        return;
    }
    if (np.write_op == NP_WRITE_COLLECT_OP || np.write_op == NP_WRITE_META_OP || np.write_op == NP_WRITE_INFO_DEL_OP) {
        ne_result_t r;
        if (np.write_gen && ne_api_take_match(np.write_kind, np.write_gen, &r)) {
            int code = r.code, op = np.write_op, collect = np.write_collect, row = np.write_row,
                privacy = np.write_privacy;
            char pid[NE_ID], text[NP_DETAIL_TEXT_MAX];
            np_copy(pid, sizeof pid, np.write_pid);
            np_copy(text, sizeof text, np.write_text);
            ne_result_free(&r);
            np_write_done();
            if (code == NE_OK) {
                if (op == NP_WRITE_COLLECT_OP)
                    np_collect_apply(pid, collect);
                else if (op == NP_WRITE_META_OP)
                    np_info_apply_meta(pid, row, text, privacy);
                else
                    np_info_apply_delete(pid);
            } else {
                pod_toast(TR(np_write_key(code)));
                np_update_layout();
                np_update_status();
                np_title_update();
                np.dirty = 1;
                np_redraw();
            }
            return;
        }
        if (np.write_deadline && (int)(now - np.write_deadline) >= 0 && np.write_gen) {
            ne_api_drop(np.write_kind, np.write_gen);
            np_write_done();
            pod_toast(TR("Try Again"));
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            np_redraw();
        }
        return;
    }
    if (!np.write_ids || np.write_pos >= np.write_n) return;
    ne_result_t r;
    if (np.write_gen && ne_api_take_match(np.write_kind, np.write_gen, &r)) {
        int code = r.code;
        ne_result_free(&r);
        np.write_res[np.write_pos] = code == NE_OK ? 1 : 2;
        if (code != NE_OK) {
            np.write_failed = 1;
            if (!np.write_fail_code) np.write_fail_code = code;
        }
        np.write_pos++;
        np_write_done();
        if (np.write_pos < np.write_n)
            np_manage_send_next();
        else
            np_manage_finish();
        return;
    }
    if (np.write_deadline && (int)(now - np.write_deadline) >= 0 && np.write_gen) {
        ne_api_drop(np.write_kind, np.write_gen);
        np.write_res[np.write_pos] = 2;
        np.write_failed = 1;
        if (!np.write_fail_code) np.write_fail_code = NE_ERR;
        np.write_pos++;
        np_write_done();
        if (np.write_pos < np.write_n)
            np_manage_send_next();
        else
            np_manage_finish();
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
    np.like_wait = 0;
    np.nlike_idx = 0;
    np.cache_count = 0;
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
    np.account_deadline = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
    int r = ne_api_account(np.gen);
    if (r != NE_OK) {
        np.account_pending = 0;
        np.waiting_kind = 0;
        np.error_key = np_err_key(r);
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

static void np_invalidate_my_albums(void) {
    np_frame_t f;
    memset(&f, 0, sizeof f);
    f.kind = NP_MY_ALBUMS;
    f.area = f.type = f.initial = -1;
    char key[NE_LIST_KEY_MAX];
    if (np_cache_key_frame(&f, key, sizeof key)) ne_list_remove(key);
}

static void np_pick_free(void) {
    free(np.pick_ids);
    np.pick_ids = (char (*)[NE_ID])0;
    np.pick_n = 0;
}

static void np_edit_free(void) {
    free(np.edit_ids);
    np.edit_ids = (char (*)[NE_ID])0;
    np.edit_n = np.edit_pos = np.edit_batch = 0;
    np.edit_failed = np.edit_active = np.edit_add = np.edit_favorites = np.edit_newpick = 0;
    np.edit_target[0] = np.edit_src_id[0] = 0;
    np.edit_origin = NP_EDIT_SEL;
    np.edit_fail_code = 0;
    np.edit_src_kind = np.edit_src_cat = np.edit_src_qlen = 0;
    np.edit_gen = np.edit_at = np.edit_src_qhash = 0;
}

static void np_add_have_free(void) {
    free(np.add_have);
    np.add_have = (char (*)[NE_ID])0;
    np.add_n = 0;
}

static int np_add_has(const char *id) {
    if (!id || !id[0] || !np.add_have) return 0;
    for (int i = 0; i < np.add_n; ++i)
        if (!strcmp(np.add_have[i], id)) return 1;
    return 0;
}

static void np_add_have_add(const char *id) {
    if (!id || !id[0] || np_add_has(id) || np.add_n >= NE_ROWS_MAX) return;
    char (*nv)[NE_ID] = (char (*)[NE_ID])calloc((unsigned)(np.add_n + 1), NE_ID);
    if (!nv) return;
    for (int i = 0; i < np.add_n; ++i) np_copy(nv[i], NE_ID, np.add_have[i]);
    np_copy(nv[np.add_n], NE_ID, id);
    free(np.add_have);
    np.add_have = nv;
    ++np.add_n;
}

static void np_edit_snapshot_clear(void) {
    free(np.edit_snapshot);
    np.edit_snapshot = (char (*)[NE_ID])0;
    np.edit_snapshot_n = 0;
}

static void np_edit_snapshot_sync(void) {
    np_edit_snapshot_clear();
    if (!np.edit_mode || !np.edit_pid[0] || !np_detail_fresh_for(np.edit_pid) || !np.detail.complete ||
        np.detail.nids <= 0)
        return;
    int n = np.detail.nids > NE_ROWS_MAX ? NE_ROWS_MAX : np.detail.nids;
    np.edit_snapshot = (char (*)[NE_ID])calloc((unsigned)n, NE_ID);
    if (!np.edit_snapshot) return;
    for (int i = 0; i < n; ++i) np_copy(np.edit_snapshot[i], NE_ID, np.detail.ids[i]);
    np.edit_snapshot_n = n;
}

static void np_edit_marks_clear(void) {
    free(np.edit_marks);
    np.edit_marks = (char (*)[NE_ID])0;
    np.edit_marks_n = 0;
}

static void np_edit_marks_capture(void) {
    np_edit_marks_clear();
    if (!np.select || !np.sel.bits || np.rows.n <= 0) return;
    char (*mv)[NE_ID] = (char (*)[NE_ID])calloc((unsigned)np.rows.n, NE_ID);
    if (!mv) return;
    int k = 0;
    for (int i = 0; i < np.rows.n; ++i) {
        if (!m1_sel_is(&np.sel, i) || !np_sel_can((void *)0, i)) continue;
        int raw = np_display_raw(i);
        if (raw < 0 || raw >= np.rows.n || !np_is_song_row(&np.rows.v[raw])) continue;
        np_copy(mv[k], NE_ID, np.rows.v[raw].id);
        if (mv[k][0]) ++k;
    }
    if (!k) {
        free(mv);
        return;
    }
    np.edit_marks = mv;
    np.edit_marks_n = k;
}

static void np_add_cleanup(void) {
    np_add_have_free();
    np.add_open_pending = 0;
    np.add_from_edit = 0;
    np.edit_restore = 0;
    np_edit_snapshot_clear();
    np_edit_marks_clear();
    np.edit_mode = 0;
    np.edit_pid[0] = 0;
    np.edit_info = 0;
    np.addrow_down = 0;
}

static void np_edit_cancel(void) {
    if (np.edit_active) {
        if (np.edit_gen)
            ne_api_drop(NE_KIND_PLAYLIST_EDIT, np.edit_gen);
        else
            ne_api_drop(NE_KIND_PLAYLIST_EDIT, 0);
    }
    np_edit_free();
}

static void np_edit_chrome_hide(void) {
    if (np.select) {
        np.select = 0;
        np.down = np.press = 0;
        grid_press_end(&np.down, &np.press, np.sv);
        if (np.sel.on) m1_sel_enter(&np.sel, 0, NAV_VIEW_X);
        m1_sel_reset(&np.sel, 0);
        np_show(np.btn_selall, 0);
        np_show(np.ne_bar, 0);
    }
    np_edit_chrome_show(0);
}

static void np_edit_setup_selection(int mode) {
    np_edit_chrome_hide();
    np.select = 1;
    np.down = np.press = 0;
    grid_press_end(&np.down, &np.press, np.sv);
    if (!m1_sel_reset(&np.sel, (unsigned)np.rows.n)) {
        np.select = 0;
        return;
    }
    m1_sel_enter(&np.sel, 1, NAV_VIEW_X);
    np_show(np.ne_bar, 0);
    np_edit_chrome_show(1);
    np.title_on = -1;
    if (mode == 2 && np.edit_marks) {
        for (int i = 0; i < np.rows.n; ++i) {
            if (!np_sel_can((void *)0, i)) continue;
            int raw = np_display_raw(i);
            if (raw < 0 || raw >= np.rows.n || !np_is_song_row(&np.rows.v[raw])) continue;
            for (int j = 0; j < np.edit_marks_n; ++j)
                if (!strcmp(np.rows.v[raw].id, np.edit_marks[j])) {
                    m1_sel_toggle(&np.sel, i);
                    break;
                }
        }
    }
    m1_sel_head(&np.sel);
    np_sel_sync_actions();
    np_sync_search_ui();
    if (np.btn_return) grid_icons(np.btn_return, "ah_nav_done", "ah_nav_done_down");
}

static void np_edit_restore_pending(void) {
    if (!np.edit_restore || !np.edit_mode || np.depth < 0 || np.depth >= NP_FRAMES) return;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_TRACKS || strcmp(f->id, np.edit_pid)) return;
    if (np.loading || np.waiting_kind || np.error_key) return;
    int mode = np.edit_restore;
    np.edit_restore = 0;
    np.edit_info = np_detail_fresh_for(np.edit_pid) ? 1 : 0;
    np_edit_snapshot_sync();
    np_edit_setup_selection(mode);
    if (mode == 2) np_edit_marks_clear();
}

static void np_edit_mode_enter(void) {
    if (!np.win || !np.logged || np.depth < 0 || np.depth >= NP_FRAMES || np_write_busy() || np.edit_mode ||
        np.select || np.manage)
        return;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_TRACKS || !f->id[0] || f->favorites || np_detail_liked(f) || !f->owned || f->subscribed)
        return;
    if (np_detail_fresh_for(f->id) && !np_detail_editable(f->id)) return;
    nerowmenu_close(&np.rm);
    nerowmenu_close(&np.popup);
    np_card_close();
    np.edit_mode = 1;
    np_copy(np.edit_pid, sizeof np.edit_pid, f->id);
    int fresh = np_detail_fresh_for(f->id);
    np.edit_info = fresh ? 1 : 0;
    if (!fresh) {
        int waiting = np.waiting_kind == NE_KIND_ROWS && np.req_gen && (np.detail_need_pending || np.loading);
        if (!waiting) np_detail_need();
    } else if (!np.detail.complete)
        pod_toast(TR("Playlist is too large"));
    np.edit_restore = 0;
    np.add_open_pending = 0;
    np_edit_marks_clear();
    np_edit_snapshot_sync();
    if (np.lsort[NP_LIST_SONG] != 0 || np.lrev[NP_LIST_SONG] != 0) {
        np.lsort[NP_LIST_SONG] = 0;
        np.lrev[NP_LIST_SONG] = 0;
        np_order_sync(1);
    }
    np_edit_setup_selection(1);
    np_update_layout();
    np_update_status();
    np_rail_update();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_edit_mode_leave(void) {
    if (!np.edit_mode) return;
    np_lift_end_ui();
    if (np.po_phase && np.po_ctx == NP_RO_CTX_EDIT) np_po_cancel(1);
    if (np.edit_active) np_edit_cancel();
    np.edit_mode = 0;
    np.edit_pid[0] = 0;
    np.edit_info = 0;
    np.edit_restore = 0;
    np.add_open_pending = 0;
    np_edit_snapshot_clear();
    np_edit_marks_clear();
    if (np.select) {
        np.select = 0;
        np.down = np.press = 0;
        grid_press_end(&np.down, &np.press, np.sv);
        if (np.sel.on) m1_sel_enter(&np.sel, 0, NAV_VIEW_X);
        m1_sel_reset(&np.sel, 0);
        np_show(np.btn_selall, 0);
        np_show(np.ne_bar, 0);
    }
    np_edit_chrome_show(0);
    np_sync_search_ui();
    np_set_title();
    np_update_layout();
    np_rail_update();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_edit_delete_marked(void) {
    if (!np.win || !np.edit_mode || !np.select || np_write_busy()) return;
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_TRACKS || strcmp(f->id, np.edit_pid)) return;
    if (!np_detail_editable(np.edit_pid)) return;
    char (*ids)[NE_ID] = (char (*)[NE_ID])0;
    int n = np_sel_song_ids(&ids);
    if (n <= 0) return;
    char msg[96];
    m1_fmt(msg, sizeof msg, TR(n == 1 ? "Remove %d song from this playlist?" : "Remove %d songs from this playlist?"),
           n);
    if (!pod_confirm(msg)) {
        free(ids);
        return;
    }
    np_edit_start_mode_del(np.edit_pid, ids, n);
}

static void np_add_title(char *out, unsigned cap, const char *name) {
    const char *t = TR("Add to %s");
    const char *nm = name ? name : "";
    unsigned o = 0, i = 0, j;
    if (!out || cap < 1) return;
    while (t[i] && o + 1 < cap) {
        if (t[i] == '%' && t[i + 1] == 's') {
            for (j = 0; nm[j] && o + 1 < cap; ++j) out[o++] = nm[j];
            i += 2;
        } else
            out[o++] = t[i++];
    }
    out[o] = 0;
}

static void np_add_songs_open(const char *pid, const char *name) {
    if (!np.win || !pid || !pid[0] || np.depth < 0 || np.depth >= NP_FRAMES - 1 || !np.logged) return;
    if (!np_detail_editable(pid) || !np.detail.complete) return;
    np_add_have_free();
    int n = np.detail.nids;
    if (n > NE_ROWS_MAX) n = NE_ROWS_MAX;
    if (n > 0) {
        np.add_have = (char (*)[NE_ID])calloc((unsigned)n, NE_ID);
        if (!np.add_have) return;
        for (int i = 0; i < n; ++i) np_copy(np.add_have[i], NE_ID, np.detail.ids[i]);
        np.add_n = n;
    }
    np.add_open_pending = 0;
    np_frame_t *cur = &np.stack[np.depth];
    int from_edit = np.edit_mode && cur->kind == NP_PLAYLIST_TRACKS && !strcmp(cur->id, np.edit_pid);
    if (from_edit) {
        np_edit_marks_capture();
        np.add_from_edit = 1;
        np_edit_chrome_hide();
        np.edit_restore = 0;
    } else {
        np.add_from_edit = 0;
    }
    cur->scroll = np_off();
    ++np.depth;
    np_frame_t *f = &np.stack[np.depth];
    memset(f, 0, sizeof *f);
    f->kind = NP_SEARCH_RESULTS;
    f->title_key = 0;
    f->area = f->type = f->initial = -1;
    f->search_cat = NP_SCAT_SONGS;
    np_copy(f->add_pid, sizeof f->add_pid, pid);
    np_copy(f->add_name, sizeof f->add_name, name ? name : "");
    np_add_title(f->title, sizeof f->title, f->add_name);
    np_search_chip_reveal(NP_SCAT_SONGS);
    np_load(0);
    if (np.btn_return) grid_icons(np.btn_return, "ah_nav_done", "ah_nav_done_down");
}

static void np_edit_add_open(void) {
    if (!np.win || !np.logged || np.depth < 0 || np.depth >= NP_FRAMES || np_write_busy()) return;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_PLAYLIST_TRACKS || !f->id[0] || f->favorites || np_detail_liked(f) || !f->owned || f->subscribed)
        return;
    if (np_detail_fresh_for(f->id) && !np_detail_editable(f->id)) return;
    char pid[NE_ID], name[NE_TITLE];
    np_copy(pid, sizeof pid, f->id);
    if (!np_detail_fresh_for(f->id)) {
        int waiting = np.waiting_kind == NE_KIND_ROWS && np.req_gen && (np.detail_need_pending || np.loading);
        np.add_open_pending = 1;
        if (!waiting && !np_detail_need()) np.add_open_pending = 0;
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        np_redraw();
        return;
    }
    if (!np.detail.complete) {
        pod_toast(TR("Playlist is too large"));
        return;
    }
    np_copy(name, sizeof name, np.detail.name[0] ? np.detail.name : f->title);
    np_add_songs_open(pid, name);
}

static void np_add_songs_close(void) {
    if (!np_add_active()) return;
    if (np.edit_active) np_edit_cancel();
    int from_edit = np.add_from_edit && np.edit_mode && np.depth > 0 &&
                    np.stack[np.depth - 1].kind == NP_PLAYLIST_TRACKS &&
                    !strcmp(np.stack[np.depth - 1].id, np.edit_pid);
    int off = np.depth > 0 ? np.stack[np.depth - 1].scroll : 0;
    np_add_have_free();
    np.add_open_pending = 0;
    np.add_from_edit = 0;
    --np.depth;
    if (np.depth < 0) np.depth = 0;
    if (from_edit)
        np.edit_restore = 2;
    else {
        np.edit_restore = 0;
        if (np.edit_mode) {
            np.edit_mode = 0;
            np.edit_pid[0] = 0;
            np.edit_info = 0;
            np_edit_snapshot_clear();
            np_edit_marks_clear();
        }
    }
    np.scroll_restore = off;
    np.scroll_restore_on = off > 0 ? 1 : 0;
    np.force_refresh = 1;
    np_load(0);
    if (np.btn_return)
        grid_icons(np.btn_return, from_edit ? "ah_nav_done" : "ah_nav_back",
                   from_edit ? "ah_nav_done_down" : "ah_nav_back_down");
}

static void np_invalidate_playlist_cache(const char *id) {
    if (!id || !id[0]) return;
    np_frame_t f;
    memset(&f, 0, sizeof f);
    f.kind = NP_PLAYLIST_TRACKS;
    f.area = f.type = f.initial = -1;
    np_copy(f.id, sizeof f.id, id);
    char key[NE_LIST_KEY_MAX];
    if (np_cache_key_frame(&f, key, sizeof key)) ne_list_remove(key);
}

/* Playlist grids show track counts from these cached list pages; an edit makes them stale. */
static void np_invalidate_playlist_lists(void) {
    static const int kinds[3] = {NP_REC_PLAYLISTS, NP_MY_CREATED, NP_MY_SUBSCRIBED};
    for (int i = 0; i < 3; ++i) {
        np_frame_t f;
        memset(&f, 0, sizeof f);
        f.kind = kinds[i];
        f.area = f.type = f.initial = -1;
        char key[NE_LIST_KEY_MAX];
        if (np_cache_key_frame(&f, key, sizeof key)) ne_list_remove(key);
    }
    ne_list_remove_scope(NE_SCOPE_SEARCH_PLAYLISTS);
}

static int np_edit_source_current(void) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    const np_frame_t *f = &np.stack[np.depth];
    if (f->kind != np.edit_src_kind || strcmp(f->id, np.edit_src_id)) return 0;
    if (f->kind == NP_SEARCH_RESULTS &&
        (f->search_cat != np.edit_src_cat || (int)strlen(f->query) != np.edit_src_qlen ||
         m1_fnv(FNV_SEED, f->query) != np.edit_src_qhash))
        return 0;
    return 1;
}

static void np_restore_selection(const char (*ids)[NE_ID], int n) {
    int any = 0;
    for (int i = 0; i < np.rows.n && !any; ++i) {
        if (!np_sel_can((void *)0, i)) continue;
        int raw = np_display_raw(i);
        if (raw < 0 || raw >= np.rows.n) continue;
        for (int j = 0; j < n; ++j)
            if (!strcmp(np.rows.v[raw].id, ids[j])) {
                any = 1;
                break;
            }
    }
    if (!any) return;
    np_select_enter(1);
    if (!np.select || !np.sel.bits) return;
    int matched = 0;
    for (int i = 0; i < np.rows.n; ++i) {
        if (!np_sel_can((void *)0, i)) continue;
        int raw = np_display_raw(i);
        if (raw < 0 || raw >= np.rows.n) continue;
        for (int j = 0; j < n; ++j)
            if (!strcmp(np.rows.v[raw].id, ids[j])) {
                if (m1_sel_toggle(&np.sel, i)) ++matched;
                break;
            }
    }
    if (matched)
        np_select_count_changed();
    else
        np_select_enter(0);
}

static void np_edit_finish(void) {
    if (!np.edit_active) return;
    int failed = np.edit_failed, add = np.edit_add, fav = np.edit_favorites, n = np.edit_n;
    int newpick = np.edit_newpick, origin = np.edit_origin, fail_code = np.edit_fail_code;
    char pid[NE_ID];
    np_copy(pid, sizeof pid, np.edit_target);
    char (*ids)[NE_ID] = np.edit_ids;
    int restore = origin == NP_EDIT_SEL && !newpick && failed && ids && n > 0 && np_edit_source_current();
    np.edit_ids = (char (*)[NE_ID])0;
    np.edit_active = 0;
    np.edit_n = np.edit_pos = np.edit_batch = 0;
    np.edit_failed = np.edit_add = np.edit_favorites = np.edit_newpick = 0;
    np.edit_target[0] = np.edit_src_id[0] = 0;
    np.edit_origin = NP_EDIT_SEL;
    np.edit_fail_code = 0;
    np.edit_src_kind = np.edit_src_cat = np.edit_src_qlen = 0;
    np.edit_gen = np.edit_at = np.edit_src_qhash = 0;
    if (!add && fav && !failed && ids && n > 0)
        for (int i = 0; i < n; i += NE_BATCH) {
            const char *p[NE_BATCH];
            int k = n - i < NE_BATCH ? n - i : NE_BATCH;
            for (int j = 0; j < k; ++j) p[j] = ids[i + j];
            ne_likes_forget(p, k);
        }
    if (ids) {
        np_invalidate_playlist_cache(pid);
        np_invalidate_playlist_lists();
    }
    int on_page = np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_PLAYLIST_TRACKS &&
                  !strcmp(np.stack[np.depth].id, pid);
    if (failed)
        pod_toast(TR(np_write_key(fail_code ? fail_code : NE_ERR)));
    else
        pod_toast(TR(add ? "Added to Playlist" : "Removed from Playlist"));
    if (newpick) {
        if (!failed)
            np_pick_close();
        else {
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            np_redraw();
        }
        free(ids);
        return;
    }
    if (origin == NP_EDIT_ADD_SONG) {
        if (!failed && ids && n > 0 && np_add_active()) {
            np_frame_t *af = &np.stack[np.depth];
            if (!strcmp(af->add_pid, pid)) np_add_have_add(ids[0]);
        }
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        np_redraw();
        free(ids);
        return;
    }
    if (origin == NP_EDIT_MODE_DEL) {
        if (!failed) {
            np.edit_restore = 1;
            np_edit_marks_clear();
            if (np.edit_mode && np.select && np.sel.bits) {
                m1_sel_clear(&np.sel);
                m1_sel_head(&np.sel);
                np_sel_sync_actions();
            }
            np.force_refresh = 1;
            np_load(0);
        } else if (np.edit_mode && np.select && np.sel.bits) {
            m1_sel_head(&np.sel);
            np_sel_sync_actions();
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            np_redraw();
        }
        free(ids);
        return;
    }
    if (origin == NP_EDIT_ROW_DEL) {
        if (!failed) {
            int off = np_off();
            np.scroll_restore = off;
            np.scroll_restore_on = off > 0 ? 1 : 0;
            np.force_refresh = 1;
            np_load(0);
        } else {
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            np_redraw();
        }
        free(ids);
        return;
    }
    if (on_page && !failed) {
        np.force_refresh = 1;
        np_load(0);
    } else if (restore)
        np_restore_selection(ids, n);
    free(ids);
}

static void np_edit_send_next(void) {
    if (!np.edit_active || np.edit_pos >= np.edit_n) return;
    int batch = np.edit_n - np.edit_pos;
    if (batch > NE_BATCH) batch = NE_BATCH;
    const char *ids[NE_BATCH];
    for (int i = 0; i < batch; ++i) ids[i] = np.edit_ids[np.edit_pos + i];
    unsigned gen = ++np_seq;
    if (!gen) gen = ++np_seq;
    int r = ne_api_playlist_edit(np.edit_target, np.edit_add, ids, batch, gen);
    if (r != NE_OK) {
        np.edit_failed = 1;
        np.edit_fail_code = r;
        np_edit_finish();
        return;
    }
    np.edit_gen = gen;
    np.edit_batch = batch;
    np.edit_at = (unsigned)time_now_ms() + NP_WRITE_TIMEOUT_MS;
}

static void np_edit_tick(void) {
    if (!np.edit_active) return;
    for (;;) {
        ne_result_t r;
        if (!ne_api_take_kind(NE_KIND_PLAYLIST_EDIT, &r)) break;
        if (!np.edit_active || r.gen != np.edit_gen) {
            ne_result_free(&r);
            continue;
        }
        np.edit_at = 0;
        if (r.code == NE_OK) {
            np.edit_pos += np.edit_batch;
            np.edit_batch = 0;
            ne_result_free(&r);
            if (np.edit_pos >= np.edit_n) {
                np_edit_finish();
                return;
            }
            np_edit_send_next();
            return;
        }
        np.edit_failed = 1;
        np.edit_fail_code = r.code;
        ne_result_free(&r);
        np_edit_finish();
        return;
    }
    if (np.edit_active && np.edit_at && (int)((unsigned)time_now_ms() - np.edit_at) >= 0) {
        ne_api_drop(NE_KIND_PLAYLIST_EDIT, np.edit_gen);
        np.edit_at = 0;
        np.edit_failed = 1;
        np.edit_fail_code = NE_ERR;
        np_edit_finish();
    }
}

static void np_edit_begin(const char *pid, char (*ids)[NE_ID], int n, int add, int favorites, int newpick, int origin) {
    if (!pid || !pid[0] || !ids || n <= 0 || np.write_kind || np.write_ids || np.edit_active) {
        free(ids);
        return;
    }
    np_edit_free();
    np.edit_ids = ids;
    np.edit_n = n;
    np.edit_pos = 0;
    np.edit_add = add ? 1 : 0;
    np.edit_favorites = favorites ? 1 : 0;
    np.edit_newpick = newpick ? 1 : 0;
    np.edit_origin = origin;
    np.edit_active = 1;
    np_copy(np.edit_target, sizeof np.edit_target, pid);
    if (np.depth >= 0 && np.depth < NP_FRAMES) {
        np_frame_t *src = &np.stack[np.depth];
        np.edit_src_kind = src->kind;
        np.edit_src_cat = src->search_cat;
        np.edit_src_qlen = (int)strlen(src->query);
        np.edit_src_qhash = m1_fnv(FNV_SEED, src->query);
        np_copy(np.edit_src_id, sizeof np.edit_src_id, src->id);
    } else {
        np.edit_src_kind = NP_ROOT;
    }
    np_edit_send_next();
}

static void np_edit_start(const char *pid, char (*ids)[NE_ID], int n, int add, int favorites) {
    np_edit_begin(pid, ids, n, add, favorites, 0, NP_EDIT_SEL);
}

static void np_edit_start_newpick(const char *pid, char (*ids)[NE_ID], int n) {
    np_edit_begin(pid, ids, n, 1, 0, 1, NP_EDIT_SEL);
}

static void np_edit_start_mode_del(const char *pid, char (*ids)[NE_ID], int n) {
    np_edit_begin(pid, ids, n, 0, 0, 0, NP_EDIT_MODE_DEL);
}

static void np_edit_start_row_del(const char *pid, const char *id) {
    if (!pid || !pid[0] || !id || !id[0]) return;
    char (*ids)[NE_ID] = (char (*)[NE_ID])calloc(1, NE_ID);
    if (!ids) return;
    np_copy(ids[0], NE_ID, id);
    np_edit_begin(pid, ids, 1, 0, 0, 0, NP_EDIT_ROW_DEL);
}

static void np_edit_start_add_song(const char *pid, const char *id) {
    if (!pid || !pid[0] || !id || !id[0]) return;
    char (*ids)[NE_ID] = (char (*)[NE_ID])calloc(1, NE_ID);
    if (!ids) return;
    np_copy(ids[0], NE_ID, id);
    np_edit_begin(pid, ids, 1, 1, 0, 0, NP_EDIT_ADD_SONG);
}

static void np_pick_playlists(void) {
    if (np.depth < 0 || np.depth >= NP_FRAMES - 1) {
        np_pick_free();
        return;
    }
    np.stack[np.depth].scroll = np_off();
    ++np.depth;
    np_frame_t *f = &np.stack[np.depth];
    memset(f, 0, sizeof *f);
    f->kind = NP_MY_CREATED;
    f->title_key = 1;
    f->area = f->type = f->initial = -1;
    f->pick = 1;
    np_copy(f->title, sizeof f->title, "Add to Playlist");
    np_load(0);
}

static void np_pick_close(void) {
    if (np.depth <= 0 || np.depth >= NP_FRAMES || !np.stack[np.depth].pick) return;
    np_pick_free();
    int off = np.stack[np.depth - 1].scroll;
    --np.depth;
    np_load(0);
    int max = np_content_h() - GRID_VIEW_H;
    if (max < 0) max = 0;
    if (off > max) off = max;
    if (off > 0 && np.sv) {
        widget_set_prop_int(np.sv, "yoffset", off);
        np_title_update();
        np.dirty = 1;
    }
}

static void np_pick_target(const ne_row_t *row) {
    if (!row || row->kind != NE_ROW_PLAYLIST || !row->id[0] || !np.pick_ids || np.pick_n <= 0 || np_write_busy())
        return;
    char pid[NE_ID];
    np_copy(pid, sizeof pid, row->id);
    char (*ids)[NE_ID] = np.pick_ids;
    int n = np.pick_n;
    np.pick_ids = (char (*)[NE_ID])0;
    np.pick_n = 0;
    np_pick_close();
    np_edit_start(pid, ids, n, 1, 0);
}

static int np_cache_save(void) {
    if (!np.cache_ok || np.cache_pick) return -1;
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
    if (!np.cache_ok || np.cache_pick) return;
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
    } else if (row->state == 2)
        np_copy(out, cap, TR("Done"));
    else {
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

static void np_move_push(void) {
    if (!np.win || np_move_kind()) return;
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
    np_load(0);
    int max = np_content_h() - GRID_VIEW_H;
    if (max < 0) max = 0;
    if (off > max) off = max;
    if (off > 0 && np.sv) {
        widget_set_prop_int(np.sv, "yoffset", off);
        np_title_update();
        np.dirty = 1;
        np_redraw();
    }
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
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    if (np.select && !np.edit_mode) np_select_enter(0);
    np_cache_flush();
    np_frame_t *f = &np.stack[np.depth];
    int force = np.force_refresh;
    np.force_refresh = 0;
    np_lift_end_ui();
    if ((f->kind != NP_PLAYLIST_TRACKS && f->kind != NP_PLAYLIST_INFO && f->kind != NP_PLAYLIST_SORT) ||
        (np.detail_pid[0] && strcmp(np.detail_pid, f->id)) || (f->kind == NP_PLAYLIST_TRACKS && force))
        np_detail_clear();
    np_card_close();
    nerowmenu_close(&np.rm);
    nerowmenu_close(&np.popup);
    int keep_account = np.account_pending;
    if (np.waiting_kind && np.req_gen && np.waiting_kind != NE_KIND_ACCOUNT) ne_api_drop(np.waiting_kind, np.req_gen);
    ne_api_drop(NE_KIND_ROWS, 0);
    np.detail_need_pending = 0;
    np.detail_refreshing = 0;
    np.gen = ++np_seq;
    if (np.gen == 0) np.gen = ++np_seq;
    np.waiting_kind = 0;
    np.req_gen = 0;
    np.wait_deadline = 0;
    np.loading = 0;
    np.error_key = 0;
    np.press = np.down = np.retry_down = 0;
    np.like_wait = 0;
    np.nlike_idx = 0;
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
    np.filter_down = 0;
    np.search_down = 0;
    np.search_chip_down = 0;
    np.search_chip_drag = 0;
    if (np.sv) widget_set_prop_int(np.sv, "yoffset", 0);
    np_clear_rows();
    np.cache_pick = f->pick ? 1 : 0;
    if (f->kind == NP_ARTISTS)
        np_art_layout_chips();
    else if (f->kind == NP_SEARCH_RESULTS)
        np_search_layout_chips();
    grid_shape(&np.g, np_art_side(f->kind), np_menu_kind(f->kind) ? 0 : LIST_R, 1);
    np_set_title();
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
    } else if (f->kind == NP_PLAYLIST_INFO) {
        if (!np_detail_fresh_for(f->id)) np_detail_need();
        np_info_fill_rows();
        np_update_layout();
    } else if (f->kind == NP_PLAYLIST_SORT) {
        if (!np_detail_fresh_for(f->id)) np_detail_need();
        np_sort_fill_rows();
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
                np.error_key = np_err_key(r);
            }
        }
        np_update_layout();
    } else {
        int hit = 0, fresh = 0;
        int detail_need = f->kind == NP_PLAYLIST_TRACKS && !np_detail_fresh_for(f->id);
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
                np.error_key = 0;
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
        } else if (hit && f->kind == NP_PLAYLIST_TRACKS && (f->favorites || f->liked || np_is_favorites_page())) {
            np.waiting_kind = 0;
            np.req_gen = 0;
            np.cache_stale = 0;
        } else if (hit && fresh && (!force || detail_need)) {
            np.waiting_kind = 0;
            np.req_gen = 0;
            np.cache_stale = 0;
            if (detail_need && force) np_detail_need();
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
                    np.error_key = 0;
                    np.cache_stale = 1;
                    np.refresh_retry_at = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
                } else
                    np.error_key = np_err_key(r);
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
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_push(int kind, int title_key, const char *title, const char *id) {
    if (np.depth < 0 || np.depth >= NP_FRAMES - 1) return;
    np.add_open_pending = 0;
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
    if (np.depth < 0 || np.depth >= NP_FRAMES - 1) return;
    np.add_open_pending = 0;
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

static void np_search_done(const char *text) {
    if (!np.win || !text || !text[0] || np.depth < 0) return;
    np_copy(np.search, sizeof np.search, text);
    int cat = np.search_cat >= 0 && np.search_cat < NP_SEARCH_CAT_N ? np.search_cat : NP_SCAT_ARTISTS;
    np_frame_t *f;
    if (np.stack[np.depth].kind == NP_SEARCH_RESULTS) {
        f = &np.stack[np.depth];
    } else {
        if (np.depth >= NP_FRAMES - 1) return;
        np.stack[np.depth].scroll = np_off();
        ++np.depth;
        f = &np.stack[np.depth];
        memset(f, 0, sizeof *f);
    }
    int add = f->add_pid[0] != 0;
    if (add) cat = NP_SCAT_SONGS;
    f->kind = NP_SEARCH_RESULTS;
    f->title_key = 0;
    f->area = f->type = f->initial = -1;
    f->search_cat = add ? NP_SCAT_SONGS : cat;
    np.search_cat = f->search_cat;
    if (add)
        np_add_title(f->title, sizeof f->title, f->add_name);
    else
        np_copy(f->title, sizeof f->title, text);
    np_copy(f->query, sizeof f->query, text);
    np_search_chip_reveal(f->search_cat);
    np_load(0);
}

static void np_search_clear(void) {
    if (np.depth < 0 || np.depth >= NP_FRAMES) return;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_SEARCH_RESULTS) return;
    int add = f->add_pid[0] != 0;
    np.search[0] = 0;
    np.search_cat = add ? NP_SCAT_SONGS : f->search_cat;
    f->search_cat = np.search_cat;
    f->title_key = add ? 0 : 1;
    f->area = f->type = f->initial = -1;
    if (add)
        np_add_title(f->title, sizeof f->title, f->add_name);
    else
        np_copy(f->title, sizeof f->title, "Search");
    f->query[0] = 0;
    np_load(0);
    np_open_search();
}

static void np_search_cat_cb(int cat) {
    if (np_add_active()) {
        np.search_cat = NP_SCAT_SONGS;
        return;
    }
    if (cat >= 0 && cat < NP_SEARCH_CAT_N) np.search_cat = cat;
}

static int np_on_sfield(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_SEARCH_RESULTS) np_open_search();
    return RET_OK;
}

static int np_on_sfield_clear(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_search_clear();
    return RET_OK;
}

static void np_open_search(void) {
    if (!np.win) return;
    if (keyboard_open(TR("Search"), TR("Search"), np.search[0] ? np.search : (const char *)0, np_search_done,
                      (kb_cancel_fn)0, 0) == 0 &&
        !np_add_active())
        (void)keyboard_set_categories(np.search_cat, np_search_cat_cb);
}

static void np_open_favorites(void) {
    if (np.depth < 0 || np.depth >= NP_FRAMES - 1) return;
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
    if (np_move_kind() || np.select || np.manage || np_add_active() || r < 0 || r >= np_display_n() || np.depth < 0)
        return 0;
    int kind = np.stack[np.depth].kind;
    if (np.stack[np.depth].pick) {
        if (np_write_busy()) return 0;
        if (r == 0) {
            np_create_start();
            return 1;
        }
        int praw = np_display_raw(r);
        if (praw < 0 || praw >= np.rows.n) return 0;
        np_pick_target(&np.rows.v[praw]);
        return 1;
    }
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
            np.stack[np.depth].from_my_albums = kind == NP_MY_ALBUMS;
        } else
            np_push(NP_POD_PROGRAMS, 0, row->title, row->id);
        return 1;
    }
    if (kind == NP_CACHED) {
        if (np.depth >= NP_FRAMES - 1) return 1;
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
        if (np.depth >= NP_FRAMES - 1) return 1;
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
        if (np_is_track_row(row) && kind != NP_DOWNLOADS) {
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

/* Drop rows a settled Favorites list no longer has in the account's liked set (unlike from here or Now Playing). */
static int np_favorites_prune(void) {
    if (!np_is_favorites_page() || !ne_likes_ready() || ne_like_pending() != 0 || np.rows.n <= 0) return 0;
    int keep = 0;
    for (int i = 0; i < np.rows.n; ++i) {
        ne_row_t *row = &np.rows.v[i];
        if (np_is_song_row(row) && !np_row_liked(row)) continue;
        if (keep != i) np.rows.v[keep] = *row;
        ++keep;
    }
    if (keep == np.rows.n) return 0;
    np.rows.n = keep;
    nerowmenu_close(&np.rm);
    np.press = np.down = 0;
    np.like_wait = 0;
    np.nlike_idx = 0;
    if (np.g.tiles) {
        grid_drop(&np.g);
        grid_placeholder(&np.g);
    }
    np_order_sync(0);
    return 1;
}

static int np_row_star_w(int kind, const ne_row_t *row) {
    if (!row || row->kind != NE_ROW_SONG || !np_is_song_row(row)) return 0;
    if (kind == NP_MOVE || !(np_is_track_kind(kind) || np_is_api_menu_kind(kind))) return 0;
    if (np_is_favorites_page()) return 0;
    return np_row_liked(row) ? FS_STAR_ROOM : 0;
}

static int np_toggle_like(int r) {
    if (r < 0 || r >= np.rows.n) return -1;
    int raw = np_display_raw(r);
    if (raw < 0 || raw >= np.rows.n) return -1;
    ne_row_t *row = &np.rows.v[raw];
    if (!np_is_song_row(row)) return -1;
    unsigned char rec[REC_SIZE];
    np_like_record(row, rec);
    int v = ne_like_toggle(rec);
    if (v < 0) return -1;
    if (v)
        row->flags |= NP_ROW_LIKED;
    else
        row->flags &= (unsigned char)~NP_ROW_LIKED;
    int found = 0;
    for (int i = 0; i < np.nlike_idx; ++i)
        if (np.like_idx[i] == raw) found = 1;
    if (!found && np.nlike_idx < 8) np.like_idx[np.nlike_idx++] = raw;
    np.like_wait = 20;
    np.dirty = 1;
    return v;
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
    if (code == NE_AUTH) return "Could not sign in";
    if (code == NE_BLOCKED) return "NetEase requested verification. Import a cookie file.";
    if (code == NE_DL_ERR_SPACE) return "Card is full";
    if (code == NE_DL_ERR_STORAGE || code == NE_DL_ERR_MEM || code == NE_DL_ERR_IO) return "Storage unavailable";
    if (code == NE_DL_ERR_NOTMEDIA) return "Not audio";
    if (code == NE_DL_ERR_PLAY) return "Not available";
    if (code == NE_DL_ERR_NET) return "Download interrupted";
    return "Can't connect";
}

static void np_dl_status(const ne_row_t *row, char *out, unsigned cap) {
    if (!out || !cap) return;
    out[0] = 0;
    if (!row) return;
    int st = ne_dl_state(row->id);
    if (st == NE_DL_ACTIVE) {
        unsigned got = 0, total = 0;
        ne_dl_progress(row->id, &got, &total);
        int pct = 0;
        if (total > 0) {
            if (got >= total)
                pct = 100;
            else {
                unsigned g = got >> 4, t = total >> 4;
                pct = t ? (int)((g * 100u) / t) : 0;
                if (pct > 99) pct = 99;
            }
        }
        snprintf(out, cap, "%s %d%%", TR("Downloading"), pct);
    } else if (st == NE_DL_QUEUED)
        snprintf(out, cap, "%s", TR("Waiting"));
    else if (st == NE_DL_PAUSED)
        snprintf(out, cap, "%s", TR("Paused"));
    else if (st == NE_DL_FAILED)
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

static void np_dl_refresh(void) {
    np.dl_ver = ne_dl_version();
    if (np_is_downloads_page()) {
        if (nerowmenu_on(&np.rm) && np.rm.open) nerowmenu_close(&np.rm);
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
    int added = ne_dl_add(q, n);
    np_dl_toast_add(added, n == 1 ? &q[0] : (const ne_row_t *)0);
    if (ordered) free(q);
    np_dl_refresh();
}

static void np_remove_cached_row(int r) {
    if (r < 0 || r >= np.rows.n) return;
    r = np_display_raw(r);
    if (r < 0 || r >= np.rows.n) return;
    char id[NE_ID];
    np_copy(id, sizeof id, np.rows.v[r].id);
    if (!ne_cache_remove(id)) {
        pod_toast(TR("Storage unavailable"));
        return;
    }
    np_build_cached_rows();
    grid_placeholder(&np.g);
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static void np_cached_refresh(void) {
    if (!np.win || !np_is_cached_page()) return;
    np_build_cached_rows();
    grid_placeholder(&np.g);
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
        if (np.sv) widget_set_prop_int(np.sv, "yoffset", 0);
        np_cached_refresh();
    } else if (np.win) {
        np.dirty = 1;
    }
}

static void np_clear_cached(void) {
    if (!pod_confirm(TR("Clear all cached songs?"))) return;
    ne_export_cancel();
    if (ne_export_active()) {
        npx.clear = 1;
        return;
    }
    npx.clear = 0;
    np_clear_cached_apply();
}

enum {
    NP_RM_PLAY = 0,
    NP_RM_LIKE = 1,
    NP_RM_REMOVE = 2,
    NP_RM_DL = 3,
    NP_RM_DLCANCEL = 4,
    NP_RM_NEXT = 5,
    NP_RM_AFTER = 6,
    NP_RM_ADD = 7,
    NP_RM_RM_PL = 8,
};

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
    nerowmenu_upnext_toast(r, after);
}

static void np_on_rowmenu(int row, int act) {
    if (row < 0 || row >= np.rows.n) return;
    int raw = np_display_raw(row);
    if (raw < 0 || raw >= np.rows.n) return;
    ne_row_t copy = np.rows.v[raw];
    if (act == NP_RM_PLAY)
        np_activate_row(row);
    else if (act == NP_RM_LIKE)
        np_toggle_like(row);
    else if (act == NP_RM_REMOVE)
        np_remove_cached_row(row);
    else if (act == NP_RM_DL)
        np_dl_toggle(&copy);
    else if (act == NP_RM_DLCANCEL)
        np_dl_cancel(copy.id);
    else if (act == NP_RM_ADD) {
        if (!np_is_song_row(&copy) || !copy.id[0] || np_write_busy() || np_is_pick() || np_is_downloads_page()) return;
        np_pick_free();
        np.pick_ids = (char (*)[NE_ID])calloc(1, NE_ID);
        if (!np.pick_ids) return;
        np_copy(np.pick_ids[0], NE_ID, copy.id);
        np.pick_n = 1;
        np_pick_playlists();
    } else if (act == NP_RM_RM_PL) {
        if (!np_can_remove_row_playlist() || np_write_busy()) return;
        char pid[NE_ID], id[NE_ID];
        np_copy(pid, sizeof pid, np.stack[np.depth].id);
        np_copy(id, sizeof id, copy.id);
        np_edit_start_row_del(pid, id);
    } else if (act == NP_RM_NEXT || act == NP_RM_AFTER) {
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
    if (np.select || np_move_kind() || np_add_active() || np.edit_mode) return;
    np_card_close();
    if (r < 0 || r >= np.rows.n || !nerowmenu_on(&np.rm)) return;
    int raw = np_display_raw(r);
    if (raw < 0 || raw >= np.rows.n || !np_is_track_row(&np.rows.v[raw])) return;
    ne_row_t *cur = &np.rows.v[raw];
    int liked = np_row_liked(cur);
    int can_queue = ne_queue_refusal() == 0 && np_is_song_row(cur);
    nerowmenu_row_t brk = RM_GROUP;
    if (np_is_cached_page()) {
        nerowmenu_row_t rows[16];
        int n = 0;
        rows[n++] = (nerowmenu_row_t){"Play Now", "rm_ic_pplay", NP_RM_PLAY};
        rows[n++] = (nerowmenu_row_t){liked ? "Unlike" : "Like", "rm_ic_fav", NP_RM_LIKE};
        if (can_queue) {
            rows[n++] = brk;
            rows[n++] = (nerowmenu_row_t){"Play Next", "rm_ic_next", NP_RM_NEXT};
            rows[n++] = (nerowmenu_row_t){"Play After", "rm_ic_after", NP_RM_AFTER};
        }
        rows[n++] = brk;
        rows[n++] = (nerowmenu_row_t){"Remove", "pod_ic_remove_red", NP_RM_REMOVE};
        rows[n++] = brk;
        rows[n++] = (nerowmenu_row_t){"Add to Playlist", "rm_ic_add", NP_RM_ADD};
        nerowmenu_open_rows(&np.rm, r, rows, n, np_on_rowmenu);
        np.dirty = 1;
        return;
    }
    int st = ne_dl_state(cur->id);
    if (np_is_downloads_page()) {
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
        nerowmenu_row_t rows[2] = {
            {text, icon, NP_RM_DL},
            {"Cancel Download", "rm_ic_cxdl", NP_RM_DLCANCEL},
        };
        nerowmenu_open_rows(&np.rm, r, rows, 2, np_on_rowmenu);
        np.dirty = 1;
        return;
    }
    nerowmenu_row_t rows[16];
    int n = 0;
    rows[n++] = (nerowmenu_row_t){"Play Now", "rm_ic_pplay", NP_RM_PLAY};
    rows[n++] = (nerowmenu_row_t){liked ? "Unlike" : "Like", "rm_ic_fav", NP_RM_LIKE};
    if (can_queue) {
        rows[n++] = brk;
        rows[n++] = (nerowmenu_row_t){"Play Next", "rm_ic_next", NP_RM_NEXT};
        rows[n++] = (nerowmenu_row_t){"Play After", "rm_ic_after", NP_RM_AFTER};
    }
    rows[n++] = brk;
    const char *text = "Download", *icon = "rm_ic_dl";
    int downloading = 0;
    if (st == NE_DL_QUEUED || st == NE_DL_ACTIVE) {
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
    rows[n++] = (nerowmenu_row_t){text, icon, NP_RM_DL};
    if (downloading) rows[n++] = (nerowmenu_row_t){"Cancel Download", "rm_ic_cxdl", NP_RM_DLCANCEL};
    rows[n++] = brk;
    rows[n++] = (nerowmenu_row_t){"Add to Playlist", "rm_ic_add", NP_RM_ADD};
    if (np_can_remove_row_playlist()) {
        rows[n++] = brk;
        rows[n++] = (nerowmenu_row_t){"Remove from Playlist", "pod_ic_remove_red", NP_RM_RM_PL};
    }
    nerowmenu_open_rows(&np.rm, r, rows, n, np_on_rowmenu);
    np.dirty = 1;
}

static int np_is_addable_album_page(void) {
    if (!np.logged || np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    np_frame_t *f = &np.stack[np.depth];
    return f->kind == NP_ALBUM_TRACKS && !f->from_my_albums && f->id[0];
}

static void np_add_album(void) {
    if (!np_is_addable_album_page() || np.album_sub_pending) return;
    unsigned gen = ++np_seq;
    if (!gen) gen = ++np_seq;
    int r = ne_api_album_sub(np.stack[np.depth].id, gen);
    if (r != NE_OK) {
        pod_toast(TR(np_err_key(r)));
        return;
    }
    np.album_sub_pending = 1;
    np.album_sub_gen = gen;
    np.album_sub_at = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
}

static int np_is_my_album_page(void) {
    if (!np.logged || np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    np_frame_t *f = &np.stack[np.depth];
    return f->kind == NP_ALBUM_TRACKS && f->from_my_albums && f->id[0];
}

static void np_remove_album(void) {
    if (!np_is_my_album_page() || np.album_unsub_pending) return;
    if (!pod_confirm(TR("Remove this album from My Albums?"))) return;
    unsigned gen = ++np_seq;
    if (!gen) gen = ++np_seq;
    int r = ne_api_album_unsub(np.stack[np.depth].id, gen);
    if (r != NE_OK) {
        pod_toast(TR(np_err_key(r)));
        return;
    }
    np.album_unsub_pending = 1;
    np.album_unsub_gen = gen;
    np.album_unsub_at = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
}

static void np_on_popup(int row, int act) {
    (void)row;
    if (act == 0)
        nelogin_open();
    else if (act == 1) {
        np.force_refresh = 1;
        np.account_loaded = 0;
        np_load(0);
    } else if (act == 2)
        pod_open_neset();
    else if (act == 3)
        np_clear_cached();
    else if (act == 4)
        np_download_all_rows();
    else if (act >= 7 && act <= 9)
        np_cache_sort_pick(act - 7);
    else if (act == 10) {
        nerowmenu_close(&np.popup);
        np_select_enter(1);
    }
}

static void np_open_popup(void) {
    if (np.select || np_move_kind()) return;
    np_card_close();
    if (!nerowmenu_on(&np.popup)) return;
    if (np_is_cached_page()) {
        const char *t0 = np.cache_sort == 0 ? "sg_tick" : "";
        const char *t1 = np.cache_sort == 1 ? "sg_tick" : "";
        const char *t2 = np.cache_sort == 2 ? "sg_tick" : "";
        int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_CACHED;
        nerowmenu_row_t rows[10];
        int n = 0;
        if (np_select_available(kind)) rows[n++] = (nerowmenu_row_t){"Select", "pod_ic_vsselect", 10};
        rows[n++] = (nerowmenu_row_t){"Settings", "pod_ic_vssettings", 2};
        if (np_is_cache_root_page() && np.cache_count > 0) {
            rows[n++] = (nerowmenu_row_t)RM_GROUP;
            rows[n++] = (nerowmenu_row_t){"Clear All", "pod_ic_remove_red", 3};
        }
        rows[n++] = (nerowmenu_row_t)RM_GROUP;
        rows[n++] = (nerowmenu_row_t){"Recent", t0, 7};
        rows[n++] = (nerowmenu_row_t){"Most Played", t1, 8};
        rows[n++] = (nerowmenu_row_t){"A–Z", t2, 9};
        nerowmenu_open_rows(&np.popup, 0, rows, n, np_on_popup);
        return;
    }
    if (np.logged) {
        int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
        int can_dl = np_is_track_kind(kind) && np_search_songs(kind) && kind != NP_CACHED && kind != NP_DOWNLOADS &&
                     np.rows.n > 0;
        int can_sel = np_list_group(kind) < 0 && np_select_available(kind);
        nerowmenu_row_t rows[5];
        int n = 0;
        rows[n++] = (nerowmenu_row_t){"Account", "pod_ic_vsserver", 0};
        rows[n++] = (nerowmenu_row_t){"Refresh Data", "pod_ic_vsrefresh", 1};
        rows[n++] = (nerowmenu_row_t){"Settings", "pod_ic_vssettings", 2};
        if (can_sel) rows[n++] = (nerowmenu_row_t){"Select", "pod_ic_vsselect", 10};
        if (can_dl) rows[n++] = (nerowmenu_row_t){"Download", "rm_ic_dl", 4};
        nerowmenu_open_rows(&np.popup, 0, rows, n, np_on_popup);
    } else {
        nerowmenu_row_t rows[2] = {
            {"Scan with NetEase Cloud Music", "pod_ic_netease", 0},
            {"Settings", "pod_ic_vssettings", 2},
        };
        nerowmenu_open_rows(&np.popup, 0, rows, 2, np_on_popup);
    }
}

static void np_sync_likes(void) {
    int changed = 0;
    for (int i = 0; i < np.nlike_idx; ++i) {
        int r = np.like_idx[i];
        if (r < 0 || r >= np.rows.n) continue;
        ne_row_t *row = &np.rows.v[r];
        if (!np_is_song_row(row)) continue;
        int liked = np_row_liked(row);
        unsigned char old = row->flags & NP_ROW_LIKED;
        if (liked && !old) row->flags |= NP_ROW_LIKED, changed = 1;
        if (!liked && old) row->flags &= (unsigned char)~NP_ROW_LIKED, changed = 1;
    }
    if (changed) np.dirty = 1;
}

/* ---------------------------------------------------------------------------
 * Cover / icon tiles
 */
static int np_is_icon(const char *s) { return s && (s[0] == 'p' && s[1] == 'o' && s[2] == 'd' && s[3] == '_'); }

static int np_cover_path(const ne_row_t *row, char *path, unsigned cap) {
    if (np.depth >= 0 && np.depth < NP_FRAMES && np_is_cache_kind(np.stack[np.depth].kind))
        return ne_cached_cover_get(row->art, path, cap);
    return ne_cover_get(row->art, 0, path, cap);
}

static void np_prep_tile(grid_tile_t *t, int r) {
    if (!t || r < 0 || r >= np_display_n()) return;
    int raw = np_display_raw(r);
    if (raw < 0 || raw >= np.rows.n) return;
    ne_row_t *row = &np.rows.v[raw];
    grid_set(t, row->title, np_row_two_lines(np.stack[np.depth].kind) ? row->sub : "", 0);
    t->load = 0;
    if (np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_DOWNLOADS) {
        grid_art_res(&np.g, t, "pod_ic_netease");
        return;
    }
    if (row->art[0] && np_is_icon(row->art)) {
        grid_art_res(&np.g, t, row->art);
        return;
    }
    if (row->art[0]) {
        char path[96];
        int c = np_cover_path(row, path, sizeof path);
        if (c == 1) {
            char url[112];
            snprintf(url, sizeof url, "file://%s", path);
            grid_art_url(&np.g, t, url);
            return;
        }
        if (c == 0 || c == -2) {
            t->load = 1;
            np.cover_wait = 2;
        }
    }
    grid_art_res(&np.g, t, "pod_ic_netease");
}

static grid_tile_t *np_tile(int r, int r0, int r1, int *fresh) {
    grid_tile_t *t = grid_tile(&np.g, r, r0 - 2, r1 + 2, fresh);
    if (t && *fresh) np_prep_tile(t, r);
    return t;
}

static void np_copy_text(char *d, unsigned cap, const char *s) {
    unsigned n = 0;
    if (!cap) return;
    if (!s) s = "";
    while (s[n] && n + 1 < cap) d[n] = s[n], ++n;
    d[n] = 0;
}
/* A Grid cell's text and cover state: the title, the playlist's localized track count (or its existing sub), the album's
 * existing sub. Paint only sets this up and queues the cover fetch; np_grid_cover_tick decodes one tile per tick. */
static void np_prep_gtile(grid_tile_t *t, int a) {
    if (!t || a < 0 || a >= np.rows.n || np.depth < 0 || np.depth >= NP_FRAMES) return;
    int raw = np_display_raw(a);
    if (raw < 0 || raw >= np.rows.n) return;
    ne_row_t *row = &np.rows.v[raw];
    int group = np_list_group(np.stack[np.depth].kind);
    char sub[NE_SUB];
    if (group == NP_LIST_PLAYLIST && row->track_count > 0)
        m1_fmt(sub, sizeof sub, TR(row->track_count == 1 ? "%d track" : "%d tracks"), (int)row->track_count);
    else
        np_copy_text(sub, sizeof sub, row->sub);
    grid_set(t, row->title, sub, 0);
    t->load = 0;
    t->art = 0;
    if (row->art[0]) {
        t->load = 1;
        np.cover_wait = 2;
    }
}
static grid_tile_t *np_gtile_of(void *ctx, int a) {
    (void)ctx;
    if (!np.gg.tiles) return (grid_tile_t *)0;
    int fresh = 0;
    grid_tile_t *t = grid_tile(&np.gg, a, np.gt_lo, np.gt_hi, &fresh);
    if (t && fresh) np_prep_gtile(t, a);
    return t;
}
static void np_grid_cover_tick(void) {
    if (!np.gg.tiles) return;
    int off = np_off(), origin = np_grid_origin(), n = np.rows.n;
    if (n <= 0) return;
    int rows = (n + GRID_COLS - 1) / GRID_COLS;
    int r0 = off <= origin ? 0 : (off - origin) / GRID_PITCH;
    int r1 = off + GRID_VIEW_H - 1 < origin ? -1 : (off + GRID_VIEW_H - 1 - origin) / GRID_PITCH;
    if (r0 < 0) r0 = 0;
    if (r1 >= rows) r1 = rows - 1;
    int lo = r0 > 0 ? (r0 - 1) * GRID_COLS : 0, hi = (r1 + 3) * GRID_COLS - 1;
    if (hi > n - 1) hi = n - 1;
    for (int i = 0; i < np.gg.n; ++i) {
        grid_tile_t *t = &np.gg.tiles[i];
        if (!t->album || !t->load) continue;
        int r = t->album - 1;
        if (r < lo || r > hi) continue; /* off-screen tiles wait until they return to the window */
        int raw = np_display_raw(r);
        if (r < 0 || r >= np.rows.n || raw < 0 || raw >= np.rows.n) {
            t->load = 0;
            continue;
        }
        ne_row_t *row = &np.rows.v[raw];
        if (!row->art[0]) {
            t->load = 0;
            continue;
        }
        if (np_is_icon(row->art)) {
            grid_art_res(&np.gg, t, row->art);
            t->load = 0;
            np.dirty = 1;
            np.cover_wait = 2;
            return;
        }
        char path[96];
        int c = np_cover_path(row, path, sizeof path);
        if (c == 1) {
            char url[112];
            snprintf(url, sizeof url, "file://%s", path);
            grid_art_url(&np.gg, t, url);
            t->load = 0;
            np.dirty = 1;
            np.cover_wait = 2;
            return;
        }
        if (c == 0 || c == -2) {
            np.cover_wait = 2;
            continue;
        }
        grid_art_res(&np.gg, t, "pod_ic_netease");
        t->load = 0;
        np.dirty = 1;
        np.cover_wait = 2;
        return;
    }
}

static void np_cover_tick(void) {
    if (np_is_grid_active()) {
        np_grid_cover_tick();
        return;
    }
    for (int i = 0; i < np.g.n && np.g.tiles; ++i) {
        grid_tile_t *t = &np.g.tiles[i];
        if (!t->album || !t->load) continue;
        int r = t->album - 1;
        if (r < 0 || r >= np_display_n()) {
            t->load = 0;
            continue;
        }
        int raw = np_display_raw(r);
        if (raw < 0 || raw >= np.rows.n) {
            t->load = 0;
            continue;
        }
        ne_row_t *row = &np.rows.v[raw];
        if (!row->art[0] || np_is_icon(row->art)) {
            t->load = 0;
            continue;
        }
        char path[96];
        int c = np_cover_path(row, path, sizeof path);
        if (c == 1) {
            char url[112];
            snprintf(url, sizeof url, "file://%s", path);
            grid_art_url(&np.g, t, url);
            t->load = 0;
            np.dirty = 1;
        } else if (c < 0) {
            if (c == -2) {
                t->load = 1;
                np.cover_wait = 2;
            } else {
                grid_art_res(&np.g, t, "pod_ic_netease");
                t->load = 0;
                np.dirty = 1;
            }
        } else if (c == 0)
            np.cover_wait = 2;
    }
}

/* ---------------------------------------------------------------------------
 * Paint
 */
static void np_fill(void *canvas, int x, int y, int w, int h, unsigned c) {
    if (w <= 0 || h <= 0) return;
    canvas_set_fill_color(canvas, c);
    canvas_fill_rect(canvas, x, y, w, h);
}

static void np_wide_text(void *canvas, void *style, const char *s, int x, int y, int w, int h) {
    unsigned wide[160];
    unsigned n = 0;
    if (!canvas || !style || !s || !s[0] || w <= 0 || h <= 0) return;
    tk_utf8_to_utf16_ex(s, strlen(s), wide, sizeof wide / sizeof wide[0] - 1);
    while (n + 1 < sizeof wide / sizeof wide[0] && wide[n]) ++n;
    if (!n) return;
    int rect[4];
    rect[0] = x, rect[1] = y, rect[2] = w, rect[3] = h;
    canvas_draw_text_in_rect(canvas, wide, n, rect);
}

static int np_filter_count(int row) { return row == 0 ? NP_ART_AREA_N : row == 1 ? NP_ART_TYPE_N : NP_ART_INIT_N; }

static const char *np_filter_label(int row, int i) {
    if (row == 0) return TR(np_art_area_keys[i]);
    if (row == 1) return TR(np_art_type_keys[i]);
    return np_art_init_label(i);
}

static int np_filter_value_at(int row, int i) {
    return row == 0 ? np_art_areas[i] : row == 1 ? np_art_types[i] : np_art_initials[i];
}

static void np_filter_rect(int row, int i, int *x, int *y, int *w, int *h) {
    np_art_layout_ensure();
    int start = 0, chip_row;
    if (row == 0) {
        *x = np.art_area_x[i];
        *w = np.art_area_w[i];
        chip_row = np.art_area_row[i];
    } else if (row == 1) {
        start = np.art_area_rows;
        *x = np.art_type_x[i];
        *w = np.art_type_w[i];
        chip_row = np.art_type_row[i];
    } else {
        start = np.art_area_rows + np.art_type_rows;
        *x = np.art_init_x[i];
        *w = np.art_init_w[i];
        chip_row = np.art_init_row[i];
    }
    *y = NP_ART_BAR_Y + (start + chip_row) * NP_ART_BAR_PITCH;
    *h = NP_ART_CHIP_H;
}

/* 1 + row * 32 + i when (x, y) is within one of the artist filter chips (coordinates of the content view), else 0. */
static int np_filter_at(int x, int y) {
    for (int row = 0; row < 3; ++row) {
        int n = np_filter_count(row);
        for (int i = 0; i < n; ++i) {
            int cx, cy, cw, ch;
            np_filter_rect(row, i, &cx, &cy, &cw, &ch);
            if (x >= cx && x < cx + cw && y >= cy && y < cy + ch) return 1 + row * NP_ART_FILTER_STRIDE + i;
        }
    }
    return 0;
}

static int np_filter_value(int code, int *field, int *value) {
    if (code <= 0) return 0;
    int z = code - 1, row = z / NP_ART_FILTER_STRIDE, i = z % NP_ART_FILTER_STRIDE;
    if (row < 0 || row > 2 || i >= np_filter_count(row)) return 0;
    *field = row;
    *value = np_filter_value_at(row, i);
    return 1;
}

static void np_paint_filter_row(void *canvas, int row, int selected, int off) {
    int n = np_filter_count(row);
    void *on_style = np.st_chip_on ? np.st_chip_on : np.st_badge;
    void *off_style = np.st_chip_off ? np.st_chip_off : np.st_badge;
    for (int i = 0; i < n; ++i) {
        int x, y, w, h;
        np_filter_rect(row, i, &x, &y, &w, &h);
        if (np_filter_value_at(row, i) == selected) np_fill(canvas, x + 1, y - off + 1, w - 2, h - 2, NP_CHIP_ON);
    }
    if (on_style) widget_prepare_text_style(on_style, canvas);
    for (int i = 0; i < n; ++i) {
        int x, y, w, h;
        np_filter_rect(row, i, &x, &y, &w, &h);
        if (np_filter_value_at(row, i) == selected)
            np_wide_text(canvas, on_style, np_filter_label(row, i), x, y - off, w, h);
    }
    if (off_style) widget_prepare_text_style(off_style, canvas);
    for (int i = 0; i < n; ++i) {
        int x, y, w, h;
        np_filter_rect(row, i, &x, &y, &w, &h);
        if (np_filter_value_at(row, i) != selected)
            np_wide_text(canvas, off_style, np_filter_label(row, i), x, y - off, w, h);
    }
}

static void np_paint_search_header(void *canvas, int selected) {
    void *off_style = np.st_schip ? np.st_schip : (np.st_chip_on ? np.st_chip_on : np.st_badge);
    void *on_style = np.st_schip_on ? np.st_schip_on : off_style;
    np_search_layout_ensure();
    np_fill(canvas, 0, 0, NP_W, np_search_header_h(), 0xff000000u);
    for (int i = 0; i < NP_SEARCH_CAT_N; ++i) {
        int x = np.search_cat_x[i] - np.search_chip_sx, w = np.search_cat_w[i];
        if (x + w <= 0 || x >= NP_W) continue;
        m1_capsule(canvas, GRID_VIEW_H, x, NP_SEARCH_CHIP_Y, w, NP_SEARCH_CHIP_H, NP_SEARCH_CHIP_R,
                   i == selected ? NP_SEARCH_CHIP_ON : NP_SEARCH_CHIP_BG);
    }
    widget_prepare_text_style(on_style, canvas);
    for (int i = 0; i < NP_SEARCH_CAT_N; ++i) {
        if (i != selected) continue;
        int x = np.search_cat_x[i] - np.search_chip_sx;
        np_wide_text(canvas, on_style, TR(np_search_cat_keys[i]), x, NP_SEARCH_CHIP_Y, np.search_cat_w[i],
                     NP_SEARCH_CHIP_H);
    }
    widget_prepare_text_style(off_style, canvas);
    for (int i = 0; i < NP_SEARCH_CAT_N; ++i) {
        if (i == selected) continue;
        int x = np.search_cat_x[i] - np.search_chip_sx;
        np_wide_text(canvas, off_style, TR(np_search_cat_keys[i]), x, NP_SEARCH_CHIP_Y, np.search_cat_w[i],
                     NP_SEARCH_CHIP_H);
    }
    np_fill(canvas, 0, NP_SEARCH_SEP_Y, NP_W, 1, NP_SEARCH_SEP_BG);
}

/* The search category index at content-view coordinates, or -1; the chips stay fixed under the search field. */
static int np_search_chip_at(int x, int y) {
    np_search_layout_ensure();
    int sy = y - np_off();
    if (sy < NP_SEARCH_CHIPS_Y || sy >= NP_SEARCH_CHIPS_Y + NP_SEARCH_CHIPS_H) return -1;
    for (int i = 0; i < NP_SEARCH_CAT_N; ++i) {
        int cx = np.search_cat_x[i] - np.search_chip_sx;
        if (x >= cx && x < cx + np.search_cat_w[i]) return i;
    }
    return -1;
}

static void np_paint_grid(void *canvas, int off) {
    int n = np.rows.n;
    if (n <= 0 || !np_grid_ensure()) return;
    int origin = np_grid_origin(), rows = (n + GRID_COLS - 1) / GRID_COLS;
    int r0 = off <= origin ? 0 : (off - origin) / GRID_PITCH;
    int r1 = off + GRID_VIEW_H - 1 < origin ? -1 : (off + GRID_VIEW_H - 1 - origin) / GRID_PITCH;
    if (r0 < 0) r0 = 0;
    if (r1 >= rows) r1 = rows - 1;
    if (r1 < r0) return;
    np.gt_lo = r0 > 0 ? (r0 - 1) * GRID_COLS : 0;
    np.gt_hi = (r1 + 3) * GRID_COLS - 1;
    if (np.gt_hi > n - 1) np.gt_hi = n - 1;
    int first = r0 * GRID_COLS, last = (r1 + 1) * GRID_COLS;
    if (last > n) last = n;
    grid_paint(canvas, &np.gg, first, last, origin - off, GRID_VIEW_H, np_gtile_of, (void *)0);
    if (np.manage && np.sel.on && np.sel.mark[0] && np.sel.mark[1])
        for (int i = first; i < last; ++i) {
            if (!np_sel_can((void *)0, i)) continue;
            grid_mark_draw(canvas, np.sel.mark[m1_sel_is(&np.sel, i)], grid_cell_x(i) + GRID_COVER - SG_MARK - 6,
                           grid_cell_y(i, origin - off) + GRID_COVER - SG_MARK - 6, GRID_VIEW_H);
        }
    for (int i = 0; i < np.gg.n; ++i)
        if (np.gg.tiles[i].album && np.gg.tiles[i].load) {
            int a = np.gg.tiles[i].album - 1;
            if (a >= np.gt_lo && a <= np.gt_hi) {
                np.cover_wait = 2;
                break;
            }
        }
}

static void np_paint_pick_plus(void *canvas, int x, int y, int side) {
    if (y < 0 || y + side > GRID_VIEW_H) return;
    canvas_set_fill_color(canvas, 0xff2e2c2cu);
    for (int i = 0; i < 2; ++i) {
        canvas_fill_rect(canvas, x + 2 - i, y + i, side - 2 * (2 - i), 1);
        canvas_fill_rect(canvas, x + 2 - i, y + side - 1 - i, side - 2 * (2 - i), 1);
    }
    canvas_fill_rect(canvas, x, y + 2, side, side - 4);
    canvas_set_fill_color(canvas, 0xffffffffu);
    int cx = x + side / 2, cy = y + side / 2;
    canvas_fill_rect(canvas, cx - 8, cy - 1, 16, 2);
    canvas_fill_rect(canvas, cx - 1, cy - 8, 2, 16);
}

static void np_paint_float_row(void *canvas, int r, int y, int off, int kind, int h, int side, int ixr, int tx) {
    int raw = np_display_raw(r);
    if (raw < 0 || raw >= np.rows.n) return;
    ne_row_t *row = &np.rows.v[raw];
    int fresh = 0;
    grid_tile_t *t = np_tile(r, r, r, &fresh);
    az_fill(canvas, 0, y, y + h - 1, NP_W, NP_FLOAT_BG);
    m1_sel_paint(&np.sel, canvas, r, y, h, NP_W, SG_MARK_X, GRID_VIEW_H);
    if (t) grid_blit(canvas, &np.g, t, ixr, y + (h - side) / 2, GRID_VIEW_H);
    int handle_row = np_row_has_handle(r);
    int right =
        handle_row ? SG_HANDLE_X : (np_is_track_kind(kind) && np_is_track_row(row) ? NP_TEXT_END : LIST_CHEV_X - 10);
    if (t) {
        grid_set(t, row->title, np_row_two_lines(kind) ? row->sub : "", 0);
        t->fit = 0;
        t->favw = 0;
    }
    if (np_row_two_lines(kind)) {
        widget_prepare_text_style(np.st_title, canvas);
        if (t) grid_text(canvas, t, 0, tx, y + LIST_TITLE_Y, right - tx, LIST_TITLE_H, 0);
        widget_prepare_text_style(np.st_sub, canvas);
        if (t) grid_text(canvas, t, 1, tx, y + LIST_SUB_Y, right - tx, LIST_SUB_H, 0);
    } else {
        widget_prepare_text_style(np.st_title, canvas);
        if (t) grid_text(canvas, t, 0, tx, y + (h - LIST_TITLE_H) / 2, right - tx, LIST_TITLE_H, 0);
    }
    if (handle_row) np_handle_paint(canvas, y);
    (void)off;
}

static void np_paint(void *canvas, int off) {
    int kind = np.depth >= 0 ? np.stack[np.depth].kind : NP_ROOT;
    int top = np_rows_top(kind), h = np_row_h(kind), n = np.rows.n, side = np_art_side(kind), ix = np_art_x(kind);
    int dn = np_display_n();
    int grid = np_is_grid_kind(kind), group = np_list_group(kind), addm = np_add_active();
    int lift = np.lift.on != 0, lift_base = np.lift_base;
    int lift_src = lift ? lift_base + np.lift.on - 1 : -1;
    int x = NP_TEXT_X;
    if (kind == NP_ARTISTS) {
        np_paint_filter_row(canvas, 0, np.stack[np.depth].area, off);
        np_paint_filter_row(canvas, 1, np.stack[np.depth].type, off);
        np_paint_filter_row(canvas, 2, np.stack[np.depth].initial, off);
    }
    if (kind == NP_ROOT) {
        widget_prepare_text_style(np.st_sub, canvas);
        if (!np.logged) {
            np_wide_text(canvas, np.st_sub, TR("Sign in to NetEase Cloud Music"), SG_TITLE_X, 52 - off, SG_TITLE_W, 20);
        } else if (np.account_loaded) {
            np_wide_text(canvas, np.st_sub, np.nick[0] ? np.nick : TR("Account"), SG_TITLE_X, 52 - off, 190, 20);
            widget_prepare_text_style(np.st_value, canvas);
            np_wide_text(canvas, np.st_value, TR(np.vip ? "VIP member" : "Standard"), 200, 52 - off, SG_TITLE_W - 190,
                         20);
        } else {
            np_wide_text(canvas, np.st_sub, TR("Loading…"), SG_TITLE_X, 52 - off, SG_TITLE_W, 20);
        }
    }
    if (grid) {
        np_paint_grid(canvas, off);
    } else {
        int r0 = 0, r1 = -1, inset = 0;
        if (dn > 0) {
            if (group >= 0) {
                np_az_sync_geom(kind);
                az_span(&np.az, &r0, &r1);
                inset = az_inset(&np.az);
            } else {
                r0 = (off - top) / h;
                if (r0 < 0) r0 = 0;
                r1 = (off + GRID_VIEW_H - top) / h;
                if (r1 >= dn) r1 = dn - 1;
                if (r1 < r0) r1 = r0 - 1;
            }
            if (lift) { /* (a row may be shown one position beside where it is) */
                if (r0 > 0) --r0;
                if (r1 < dn - 1) ++r1;
            }
        }
        int shift = (np.select || np.manage) ? SG_SEL_COL : 0, tx = NP_TEXT_X + shift, ixr = ix + shift;
        for (int r = r0; r <= r1; ++r) {
            int vpos = r;
            if (lift && r >= lift_base) {
                int li = r - lift_base;
                if (li == np.lift.on - 1) continue; /* (its slot stays empty) */
                vpos = lift_base + m1_lift_vrow(&np.lift, li);
            }
            int y = (group >= 0 ? az_row_y(&np.az, vpos) : top + vpos * h) - off, fresh = 0;
            if (np_is_pick() && r == 0) {
                np_paint_pick_plus(canvas, NP_COVER_X, y + (h - NP_COVER) / 2, NP_COVER);
                widget_prepare_text_style(np.st_title, canvas);
                np_wide_text(canvas, np.st_title, TR("New Playlist"), NP_TEXT_X, y + (h - LIST_TITLE_H) / 2,
                             NP_TEXT_END - NP_TEXT_X, LIST_TITLE_H);
                np_fill(canvas, NP_TEXT_X, y + h - 1, LIST_HAIR_END - NP_TEXT_X, 1, LIST_HAIR);
                continue;
            }
            int raw = np_display_raw(r);
            if (raw < 0 || raw >= np.rows.n) continue;
            ne_row_t *row = &np.rows.v[raw];
            int handle_row = np_row_has_handle(r);
            grid_tile_t *t = np_tile(r, r0, r1, &fresh);
            if (!t) continue;
            if (np.press == r + 1 && !np.select && !np.manage) np_fill(canvas, 0, y, NP_W, h - 1, LIST_PRESS);
            m1_sel_paint(&np.sel, canvas, r, y, h, NP_W, SG_MARK_X, GRID_VIEW_H);
            grid_blit(canvas, &np.g, t, ixr, y + (h - side) / 2, GRID_VIEW_H);
            int track = np_is_track_row(row) && np_is_track_kind(kind);
            int menu = !track && np_is_track_kind(kind);
            (void)menu;
            if (!np_is_track_kind(kind) || !np_is_track_row(row)) {
                if (np.chev && !handle_row)
                    grid_blit_from(canvas, np.chev, 0, 0, POD_CHEV_W, POD_CHEV_H, LIST_CHEV_X - inset,
                                   y + (h - POD_CHEV_H) / 2, GRID_VIEW_H);
            } else if (addm && np_is_song_row(row)) {
                nerowmenu_paint_bmp(canvas, np_add_has(row->id) ? np.add_done : np.add_plus, RM_MORE_RIGHT - inset, 0,
                                    y, h, GRID_VIEW_H);
            } else if (!np.select && !np.manage && kind != NP_MOVE && nerowmenu_on(&np.rm)) {
                nerowmenu_paint(canvas, &np.rm, RM_MORE_RIGHT - inset, 0, y, h, GRID_VIEW_H);
            }
            np_fill(canvas, tx, y + h - 1, (np_is_track_kind(kind) ? NP_TEXT_END : LIST_HAIR_END) - inset - tx, 1,
                    LIST_HAIR);
            int right = np_is_track_kind(kind) && np_is_track_row(row)
                            ? (addm && np_is_song_row(row) ? nerowmenu_text_end(RM_MORE_RIGHT - inset, 0)
                               : np.select || np.manage || kind == NP_MOVE ? NP_TEXT_END - inset
                               : nerowmenu_on(&np.rm) ? nerowmenu_text_end(RM_MORE_RIGHT - inset, 0)
                                                      : NP_TEXT_END - inset)
                            : (LIST_CHEV_X - 10 - inset);
            if (handle_row) right = SG_HANDLE_X;
            int badges = 0;
            if (kind != NP_MOVE && np_is_track_kind(kind) && np_is_song_row(row)) {
                if (row->flags & NE_BADGE_VIP) badges += 30;
                if (row->flags & NE_BADGE_TRIAL) badges += 42;
            }
            int text_r = right - (badges ? badges + 4 : 0);
            int fw = np_row_star_w(kind, row);
            if (t->favw != fw) {
                grid_set(t, row->title, np_row_two_lines(kind) ? row->sub : "", 0);
                t->fit = 0;
                t->favw = fw;
            }
            if (track || (np_is_song_row(row) && np_is_track_kind(kind))) {
                widget_prepare_text_style(np.st_title, canvas);
                grid_text(canvas, t, 0, tx, y + LIST_TITLE_Y, text_r - tx - fw, LIST_TITLE_H, 0);
                if (fw) fs_star_after(canvas, np.win, t, tx, y + LIST_TITLE_Y, LIST_TITLE_H, GRID_VIEW_H);
                widget_prepare_text_style(np.st_sub, canvas);
                if (kind == NP_DOWNLOADS) {
                    char sub[160];
                    np_dl_status(row, sub, sizeof sub);
                    np_wide_text(canvas, np.st_sub, sub, tx, y + LIST_SUB_Y, text_r - tx, LIST_SUB_H);
                } else
                    grid_text(canvas, t, 1, tx, y + LIST_SUB_Y, text_r - tx, LIST_SUB_H, 0);
            } else if (np_row_two_lines(kind)) {
                int red = np_is_info_kind(kind) && raw == NP_PI_DELETE && np.st_title;
                char prev_col[16] = "#FFFFFF";
                if (red) {
                    const char *pv = widget_get_prop_str(np.st_title, "style:normal:text_color", "#FFFFFF");
                    if (pv && pv[0]) np_copy(prev_col, sizeof prev_col, pv);
                    widget_set_prop_str(np.st_title, "style:normal:text_color", "#FF6B6B");
                }
                widget_prepare_text_style(np.st_title, canvas);
                grid_text(canvas, t, 0, tx, y + LIST_TITLE_Y, text_r - tx - fw, LIST_TITLE_H, 0);
                if (red) widget_set_prop_str(np.st_title, "style:normal:text_color", prev_col);
                if (fw) fs_star_after(canvas, np.win, t, tx, y + LIST_TITLE_Y, LIST_TITLE_H, GRID_VIEW_H);
                widget_prepare_text_style(np.st_sub, canvas);
                grid_text(canvas, t, 1, tx, y + LIST_SUB_Y, text_r - tx, LIST_SUB_H, 0);
            } else {
                widget_prepare_text_style(np.st_title, canvas);
                grid_text(canvas, t, 0, tx, y + (h - LIST_TITLE_H) / 2, text_r - tx - fw, LIST_TITLE_H, 0);
            }
            if (np_is_track_kind(kind) && np_is_song_row(row)) {
                int bx = right - badges;
                if (np.st_badge && (row->flags & NE_BADGE_VIP)) {
                    widget_prepare_text_style(np.st_badge, canvas);
                    np_wide_text(canvas, np.st_badge, "VIP", bx, y + (h - 16) / 2, 30, 16);
                    bx += 30;
                }
                if (np.st_badge && (row->flags & NE_BADGE_TRIAL)) {
                    widget_prepare_text_style(np.st_badge, canvas);
                    np_wide_text(canvas, np.st_badge, "TRIAL", bx, y + (h - 16) / 2, 42, 16);
                }
            }
            if (handle_row) np_handle_paint(canvas, y);
        }
        if (lift && lift_src >= 0)
            np_paint_float_row(canvas, lift_src, m1_lift_y(&np.lift), off, kind, h, side, ixr, tx);
    }
    if (!grid && kind == NP_PLAYLIST_TRACKS && np_empty_add_row()) {
        int y = top - off;
        if (np.addrow_down) np_fill(canvas, 0, y, NP_W, h - 1, LIST_PRESS);
        np_paint_pick_plus(canvas, NP_COVER_X, y + (h - NP_COVER) / 2, NP_COVER);
        widget_prepare_text_style(np.st_title, canvas);
        np_wide_text(canvas, np.st_title, TR("Add Songs"), NP_TEXT_X, y + (h - LIST_TITLE_H) / 2,
                     NP_TEXT_END - NP_TEXT_X, LIST_TITLE_H);
    }
    int end_y = np_rows_end(kind);
    if (kind == NP_MOVE && n == 0) {
        widget_prepare_text_style(np.st_sub, canvas);
        np_wide_text(canvas, np.st_sub, TR("No Results"), 16, 170 - off, NP_W - 32, 28);
    }
    if (kind == NP_CACHED && np.cache_count > 0) {
        char count[48], size[32], line[96];
        unsigned long long total = ne_cache_total();
        m1_fmt(count, sizeof count, TR(np.cache_count == 1 ? "%d song" : "%d songs"), np.cache_count);
        m1_fmt(size, sizeof size, TR("%d MB"), (int)((total + 1048575ull) >> 20));
        snprintf(line, sizeof line, "%s · %s", count, size);
        widget_prepare_text_style(np.st_sub, canvas);
        np_wide_text(canvas, np.st_sub, line, x, end_y + 4 - off, 260, 20);
    }
    if (np.rows.truncated && n > 0) {
        widget_prepare_text_style(np.st_sub, canvas);
        np_wide_text(canvas, np.st_sub,
                     TR(np_is_chart_list_kind(kind) ? "Showing first 1000 charts" : "Showing first 1000 tracks"), x,
                     end_y + 4 - off, 260, 20);
    }
    if (np_paged_kind(kind) && (np.page_loading_more || np.page_error)) {
        widget_prepare_text_style(np.st_sub, canvas);
        np_wide_text(canvas, np.st_sub, TR(np.page_loading_more ? "Loading…" : np_err_key(np.page_error)), x,
                     end_y + 4 + (np.rows.truncated ? 24 : 0) - off, 260, 20);
    }
    if (kind == NP_SEARCH_RESULTS && np.depth >= 0 && np.depth < NP_FRAMES && !addm)
        np_paint_search_header(canvas, np.stack[np.depth].search_cat);
    if (!grid && np.az.nsec) az_paint_heads(&np.az, canvas);
}

static int np_on_paint(void *ctx, void *e) {
    (void)ctx;
    void *canvas = e ? *(void **)((char *)e + EVENT_PAINT_CANVAS) : (void *)0;
    int off = np_off();
    if (!canvas || !np.view || !np.g.tiles) return RET_OK;
    I(canvas, CANVAS_OY) += off;
    np_paint(canvas, off);
    I(canvas, CANVAS_OY) -= off;
    return RET_OK;
}

/* ---------------------------------------------------------------------------
 * Touch and actions
 */
static int np_row_at(void *e) {
    int pt[2];
    if (!e || !np.view) return -1;
    grid_ev_local(np.view, e, pt);
    int kind = np.depth >= 0 ? np.stack[np.depth].kind : NP_ROOT;
    if (kind == NP_MOVE) return -1;
    if (kind == NP_PLAYLIST_INFO) {
        int y = pt[1] - np_rows_top(kind), h = np_row_h(kind);
        if (y < 0) return -1;
        int r = y / h;
        return r >= 0 && r < NP_PI_N ? r : -1;
    }
    if (np_is_grid_kind(kind)) return np.rows.n > 0 ? grid_cell_at(pt[0], pt[1], np_grid_origin(), np.rows.n) : -1;
    if (np_list_group(kind) >= 0) {
        np_az_sync_geom(kind);
        if (az_pin_hit(&np.az, pt[1])) return -1;
        return az_at(&np.az, pt[1]);
    }
    int top = np_rows_top(kind), h = np_row_h(kind);
    int y = pt[1] - top; /* (widget_to_local includes the scroll offset) */
    if (y < 0) return -1;
    int r = y / h;
    return r >= 0 && r < np_display_n() ? r : -1;
}

static int np_tap_retry(void) {
    int kind = np.depth >= 0 ? np.stack[np.depth].kind : NP_ROOT;
    if (np_paged_kind(kind) && np.page_error) {
        np_retry_more();
        return 1;
    }
    if (np.error_key) {
        np.force_refresh = 1;
        np_load(1);
        return 1;
    }
    return 0;
}

static int np_in_empty_add(void *e) {
    if (!e || !np.view || !np_empty_add_row()) return 0;
    int pt[2];
    grid_ev_local(np.view, e, pt);
    int kind = np.stack[np.depth].kind;
    int y = pt[1] - np_rows_top(kind), h = np_row_h(kind);
    return y >= 0 && y < h;
}

static void np_add_row_tap(int r) {
    if (!np_add_active() || np_write_busy() || r < 0 || r >= np.rows.n) return;
    int raw = np_display_raw(r);
    if (raw < 0 || raw >= np.rows.n) return;
    ne_row_t *row = &np.rows.v[raw];
    if (!np_is_song_row(row) || !row->id[0] || np_add_has(row->id)) return;
    char id[NE_ID];
    np_copy(id, sizeof id, row->id);
    np_edit_start_add_song(np.stack[np.depth].add_pid, id);
}

static int np_in_footer(void *e) {
    if (!e || !np.view || np.depth < 0 || np.depth >= NP_FRAMES) return 0;
    int kind = np.stack[np.depth].kind;
    if (!np_paged_kind(kind) || !np.page_error) return 0;
    int pt[2];
    grid_ev_local(np.view, e, pt);
    int y = np_footer_y(kind);
    return pt[1] >= y && pt[1] < y + NP_FOOTER_H;
}

static void np_search_chip_reveal(int cat) {
    if (cat < 0 || cat >= NP_SEARCH_CAT_N) return;
    np_search_layout_ensure();
    int max = np.search_chip_end > NP_W ? np.search_chip_end - NP_W : 0;
    int sx = np.search_chip_sx;
    if (np.search_cat_x[cat] - sx < NP_SEARCH_CHIP_X)
        sx = np.search_cat_x[cat] - NP_SEARCH_CHIP_X;
    else if (np.search_cat_x[cat] + np.search_cat_w[cat] - sx > NP_W - NP_SEARCH_CHIP_X)
        sx = np.search_cat_x[cat] + np.search_cat_w[cat] - (NP_W - NP_SEARCH_CHIP_X);
    if (sx < 0) sx = 0;
    if (sx > max) sx = max;
    np.search_chip_sx = sx;
}

static void np_search_cat_pick(int cat) {
    if (np.depth < 0 || np.depth >= NP_FRAMES || np_add_active()) return;
    np_frame_t *f = &np.stack[np.depth];
    if (f->kind != NP_SEARCH_RESULTS || cat < 0 || cat >= NP_SEARCH_CAT_N || f->search_cat == cat) return;
    f->search_cat = cat;
    np.search_cat = cat;
    np_search_chip_reveal(cat);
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
    np_load(1);
}

static void np_cache_sort_pick(int value) {
    if (value < 0 || value >= NP_CACHE_SORT_N || np.cache_sort == value) return;
    np.cache_sort = value;
    if (np.sv) widget_set_prop_int(np.sv, "yoffset", 0);
    np_build_cached_rows();
    grid_placeholder(&np.g);
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
    np_redraw();
}

static int np_on_down(void *ctx, void *e) {
    (void)ctx;
    np.down = 0;
    np.retry_down = 0;
    np.filter_down = 0;
    np.search_down = 0;
    np.search_chip_down = 0;
    np.search_chip_drag = 0;
    np.addrow_down = 0;
    if (!e || !np.view) return RET_OK;
    if (np_in_empty_add(e)) {
        np.addrow_down = 1;
        m1_tap_at(&np.tap, e);
        return RET_OK;
    }
    if (np_in_footer(e)) {
        np.retry_down = 1;
        m1_tap_at(&np.tap, e);
        return RET_OK;
    }
    if (np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_ARTISTS) {
        int pt[2];
        grid_ev_local(np.view, e, pt);
        int code = np_filter_at(pt[0], pt[1]);
        if (code) {
            np.filter_down = code;
            m1_tap_at(&np.tap, e);
            return RET_OK;
        }
    }
    if (np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_SEARCH_RESULTS && !np_add_active()) {
        int pt[2];
        grid_ev_local(np.view, e, pt);
        int sy = pt[1] - np_off();
        if (sy >= NP_SEARCH_CHIPS_Y && sy < NP_SEARCH_CHIPS_Y + NP_SEARCH_CHIPS_H) {
            np.search_chip_down = 1;
            np.search_chip_drag = 0;
            np.search_chip_dx = pt[0];
            np.search_chip_sx0 = np.search_chip_sx;
            return RET_OK;
        }
    }
    int r = np_row_at(e);
    if (r >= 0) {
        if (m1_lift_zone(np.view, e) && np_lift_begin(r, e)) return RET_OK;
        np.down = r + 1;
        m1_tap_at(&np.tap, e);
        if (!np.select && !np.manage) grid_set_press(&np.press, r + 1, np.sv);
    }
    return RET_OK;
}

static int np_on_move(void *ctx, void *e) {
    (void)ctx;
    if (np.lift.on) {
        if (e) m1_lift_follow(&np.lift, e);
        return RET_OK;
    }
    if (!e || !np.view || np.depth < 0 || np.depth >= NP_FRAMES || np.stack[np.depth].kind != NP_SEARCH_RESULTS ||
        !np.search_chip_down)
        return RET_OK;
    int pt[2];
    grid_ev_local(np.view, e, pt);
    int dx = pt[0] - np.search_chip_dx;
    if (!np.search_chip_drag && (dx >= 6 || dx <= -6)) np.search_chip_drag = 1;
    if (np.search_chip_drag) {
        int max = np.search_chip_end > NP_W ? np.search_chip_end - NP_W : 0;
        int sx = np.search_chip_sx0 - dx;
        if (sx < 0) sx = 0;
        if (sx > max) sx = max;
        if (sx != np.search_chip_sx) {
            np.search_chip_sx = sx;
            np.dirty = 1;
            np_redraw();
        }
    }
    return RET_OK;
}

static int np_on_up(void *ctx, void *e) {
    (void)ctx;
    if (np.lift.on) {
        np_lift_drop_event(e);
        return RET_OK;
    }
    int r = np.down - 1, retry = np.retry_down, fdown = np.filter_down, sdown = np.search_down,
        cdown = np.search_chip_down, cdrag = np.search_chip_drag, adown = np.addrow_down;
    grid_press_end(&np.down, &np.press, np.sv);
    np.retry_down = 0;
    np.filter_down = 0;
    np.search_down = 0;
    np.search_chip_down = 0;
    np.search_chip_drag = 0;
    np.addrow_down = 0;
    if (!e || !np.view) return RET_OK;
    if (adown) {
        if (np_empty_add_row() && m1_tap_near(&np.tap, e) && np_in_empty_add(e)) np_edit_add_open();
        np.dirty = 1;
        np_redraw();
        return RET_OK;
    }
    if (cdown) {
        if (!cdrag) {
            int pt[2];
            grid_ev_local(np.view, e, pt);
            int cat = np_search_chip_at(pt[0], pt[1]);
            if (cat >= 0) np_search_cat_pick(cat);
        }
        return RET_OK;
    }
    if (retry) {
        if (np_in_footer(e) && m1_tap_near(&np.tap, e)) np_retry_more();
        return RET_OK;
    }
    if (fdown) {
        if (m1_tap_near(&np.tap, e)) {
            int pt[2], field = 0, value = 0;
            grid_ev_local(np.view, e, pt);
            int code = np_filter_at(pt[0], pt[1]);
            if (code == fdown && np_filter_value(code, &field, &value)) np_filter_pick(field, value);
        }
        return RET_OK;
    }
    if (sdown) {
        if (m1_tap_near(&np.tap, e)) {
            int pt[2];
            grid_ev_local(np.view, e, pt);
            int cat = np_search_chip_at(pt[0], pt[1]);
            if (cat == sdown - 1) np_search_cat_pick(cat);
        }
        return RET_OK;
    }
    if (r < 0) return RET_OK;
    if (m1_tap_near(&np.tap, e) && np_row_at(e) == r) {
        if (np_add_active()) {
            np_add_row_tap(r);
            return RET_OK;
        }
        if (np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_PLAYLIST_INFO) {
            int ir = np_info_row(r);
            if (ir >= 0) np_info_edit(ir);
            return RET_OK;
        }
        if (np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_PLAYLIST_SORT) {
            np_sort_pick(r);
            return RET_OK;
        }
        if (np.manage) {
            np_manage_toggle(r);
            return RET_OK;
        }
        if (np.select) {
            np_select_toggle(r);
            return RET_OK;
        }
        if (np_is_pick() && r == 0) {
            np_activate_row(0);
            return RET_OK;
        }
        int kind = np.stack[np.depth].kind;
        int raw = np_display_raw(r);
        if (raw < 0 || raw >= np.rows.n) raw = r;
        if (raw < 0 || raw >= np.rows.n) return RET_OK;
        if (kind != NP_MOVE && np_is_track_kind(kind) && np_is_track_row(&np.rows.v[raw])) {
            int pt[2];
            grid_ev_local(np.view, e, pt);
            int inset = np_list_group(kind) >= 0 ? az_inset(&np.az) : 0;
            if (nerowmenu_on(&np.rm) && pt[0] >= nerowmenu_zone_x(RM_MORE_RIGHT - inset)) {
                np_open_rowmenu(r);
                return RET_OK;
            }
        }
        np_activate_row(r);
    }
    return RET_OK;
}

static int np_on_abort(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_lift_end_ui();
    np.retry_down = 0;
    np.filter_down = 0;
    np.search_down = 0;
    np.search_chip_down = 0;
    np.search_chip_drag = 0;
    np.addrow_down = 0;
    grid_press_end(&np.down, &np.press, np.sv);
    return RET_OK;
}

static int neg_on_play(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_play_pill(0);
    return RET_OK;
}

static int np_on_shuffle(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_play_pill(1);
    return RET_OK;
}

static int np_on_scan(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    nelogin_open();
    return RET_OK;
}

static int np_on_import(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    nelogin_open();
    return RET_OK;
}

static int np_on_select(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_select_enter(1);
    return RET_OK;
}

static void np_open_list_actions(void) {
    if (!np.win || !np.vs.card || np.select || np.manage || np_is_pick() || np_write_busy()) return;
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (kind != NP_MY_CREATED && kind != NP_MY_SUBSCRIBED) return;
    nerowmenu_close(&np.rm);
    nerowmenu_close(&np.popup);
    np.card_mode = NP_CARD_ACTIONS;
    np_card_config(kind, np_list_group(kind));
    vs_menu(&np.vs, 1, np_sort_effective(kind, NP_LIST_PLAYLIST), np.lrev[NP_LIST_PLAYLIST], 1);
}

static int np_on_listplus(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (!np.win || np.select || np.manage || np_write_busy() || !np_listplus_on()) return RET_OK;
    if (np.card_mode == NP_CARD_ACTIONS)
        np_card_close();
    else
        np_open_list_actions();
    return RET_OK;
}

static int np_on_manage_act(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_manage_act();
    return RET_OK;
}

static int np_on_edit_del(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_edit_delete_marked();
    return RET_OK;
}

static int np_on_edit_add(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_edit_add_open();
    return RET_OK;
}

static int np_on_more(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (!np.win || np.select || np.manage || np_is_pick()) return RET_OK;
    int kind = np.depth >= 0 && np.depth < NP_FRAMES ? np.stack[np.depth].kind : NP_ROOT;
    if (kind == NP_PLAYLIST_INFO || kind == NP_PLAYLIST_SORT) return RET_OK;
    if (np_list_group(kind) >= 0) {
        if (np.card_mode == NP_CARD_VIEW && np.vs.on)
            np_card_close();
        else
            np_card_open();
    } else
        np_open_popup();
    return RET_OK;
}

static int np_on_retry_click(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    np_tap_retry();
    return RET_OK;
}

static int np_on_scroll(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (np.win) np_title_update();
    return RET_OK;
}

static int np_on_back(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (np_move_kind()) {
        np_move_leave(0);
        return RET_OK;
    }
    if (np_add_active()) {
        np_add_songs_close();
        return RET_OK;
    }
    if (np.edit_mode && np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_PLAYLIST_TRACKS) {
        np_edit_mode_leave();
        return RET_OK;
    }
    if (np.manage) {
        np_manage_leave();
        return RET_OK;
    }
    if (np.select) {
        np_select_enter(0);
        return RET_OK;
    }
    if (np.vs.card && np.vs.on) {
        np_card_close();
        return RET_OK;
    }
    if (nerowmenu_on(&np.rm) && np.rm.open) {
        nerowmenu_close(&np.rm);
        return RET_OK;
    }
    if (nerowmenu_on(&np.popup) && np.popup.open) {
        nerowmenu_close(&np.popup);
        return RET_OK;
    }
    if (np.depth <= 0) {
        if (np.po_phase || np.po_ctx || np.po_ids) np_po_cancel(1);
        if (np.write_kind || np.write_ids) np_write_cancel();
        if (np.edit_active) np_edit_cancel();
        np.add_open_pending = 0;
        navigator_back();
        return RET_OK;
    }
    if (np_sort_frame()) {
        np_sort_back();
        return RET_OK;
    }
    if (np.po_phase || np.po_ctx || np.po_ids) np_po_cancel(1);
    if (np.write_kind || np.write_ids) np_write_cancel();
    if (np.edit_active) np_edit_cancel();
    np.add_open_pending = 0;
    if (np.stack[np.depth].pick) np_pick_free();
    --np.depth;
    int off = np.stack[np.depth].scroll;
    np_load(0);
    int max = np_content_h() - GRID_VIEW_H;
    if (max < 0) max = 0;
    if (off > max) off = max;
    if (off > 0 && np.sv) {
        widget_set_prop_int(np.sv, "yoffset", off);
        np_title_update();
        np.dirty = 1;
        np_redraw();
    }
    return RET_OK;
}

static int np_on_cancel(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (np_move_kind()) np_move_leave(1);
    return RET_OK;
}

static void np_session_reset(int clear) {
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
    np_lift_end_ui();
    if (np.po_phase || np.po_ctx || np.po_ids) np_po_cancel(1);
    if (np.sort_back_valid) {
        ne_rows_free(&np.sort_back);
        np.sort_back_valid = 0;
    }
    np_view_reset();
    np_detail_clear();
    np.qpending = 0;
    ne_queue_cancel();
    np_pick_free();
    if (np.write_kind || np.write_ids) np_write_cancel();
    np_write_ids_free();
    np_write_done();
    np_manage_keep_free();
    np.create_name[0] = 0;
    np.card_mode = NP_CARD_CLOSED;
    if (np.manage) {
        np.manage = 0;
        m1_sel_enter(&np.sel, 0, NAV_VIEW_X);
        m1_sel_reset(&np.sel, 0);
    }
    np_show(np.ne_manage_bar, 0);
    np_show(np.ne_manage_act, 0);
    np_show(np.ne_edit_bar, 0);
    np_show(np.ne_edit_del, 0);
    np_show(np.ne_edit_add, 0);
    if (np.edit_active || np.edit_gen) ne_api_drop(NE_KIND_PLAYLIST_EDIT, 0);
    np_edit_free();
    np_add_cleanup();
    if (clear) {
        np.cache_dirty = 0;
        np.cache_ok = 0;
        np.cache_pick = 0;
        np.cache_key[0] = 0;
        ne_list_clear();
        ne_dl_clear();
    }
    if (np.album_sub_pending) ne_api_drop(NE_KIND_ALBUM_SUB, np.album_sub_gen);
    np.album_sub_pending = 0;
    np.album_sub_gen = 0;
    if (np.album_unsub_pending) ne_api_drop(NE_KIND_ALBUM_UNSUB, np.album_unsub_gen);
    np.album_unsub_pending = 0;
    np.album_unsub_gen = 0;
    if (np.account_pending) ne_api_drop(NE_KIND_ACCOUNT, np.account_gen);
    np.account_pending = 0;
    np.cache_sort = NP_CACHE_SORT_RECENT;
    np.search_cat = NP_SCAT_ARTISTS;
    np.cache_count = 0;
    np.account_loaded = 0;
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

static unsigned np_want_ms(void) { return m1_screen_lit() ? NE_PAGE_MS : POD_DARK_MS; }

static void np_retime(unsigned want) {
    if (np.timer && np.timer_ms != want && timer_modify(np.timer, want) == RET_OK) np.timer_ms = want;
}

static int np_arm(void) {
    if (!np.win) return 0;
    if (!np.timer) {
        np.timer_ms = np_want_ms();
        np.timer = timer_add(neg_tick, (void *)0, np.timer_ms);
    }
    return np.timer != 0;
}

static int np_on_fg(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (!np.win) return RET_OK;
    np_arm();
    int logged = ne_api_logged_in() ? 1 : 0;
    unsigned ag = ne_auth_gen();
    if (logged != np.logged || ag != np.auth_gen) {
        int was = np.logged;
        np.logged = logged;
        np.auth_gen = ag;
        np_session_reset(was && !logged);
    } else if (np.depth == 0) {
        if (np.logged && !np.account_loaded)
            np.account_loaded = 0, np_load(0);
        else
            np_load(0);
    } else {
        if (np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_ARTISTS) np_art_layout_chips();
        if (np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_SEARCH_RESULTS)
            np_search_layout_chips();
        np.dirty = 1;
        np_update_layout();
        np_update_status();
        np_title_update();
        np_redraw();
    }
    np_move_sync();
    if (np_likes_step() && np.win) {
        np_update_layout();
        np_update_status();
        np_redraw();
    }
    return RET_OK;
}

static int neg_on_bg(void *ctx, void *e) {
    (void)ctx;
    (void)e;
    if (!np.win) return RET_OK;
    m1_timer_stop(&np.timer);
    np.timer_ms = 0;
    np.dark = 0;
    np_cache_flush();
    ne_cache_flush((unsigned)time_now_ms(), 1);
    ne_cover_cancel_queued();
    nerowmenu_close(&np.rm);
    nerowmenu_close(&np.popup);
    az_rail_end(&np.az);
    grid_press_end(&np.down, &np.press, np.sv);
    np_lift_end_ui();
    np.retry_down = np.filter_down = 0;
    return RET_OK;
}

static int neg_on_destroy(void *ctx, void *e) {
    (void)e;
    if (ctx != np.win || !ctx) return RET_OK;
    if (!ne_export_active() && ne_export_count() > 0) ne_export_close();
    np_cache_flush();
    if (np.waiting_kind && np.req_gen) ne_api_drop(np.waiting_kind, np.req_gen);
    ne_api_drop(NE_KIND_ROWS, 0);
    ne_api_drop(NE_KIND_ALBUM_SUB, 0);
    ne_api_drop(NE_KIND_ALBUM_UNSUB, 0);
    ne_api_drop(NE_KIND_PLAYLIST_EDIT, 0);
    ne_api_drop(NE_KIND_PLAYLIST_ORDER, 0);
    ne_api_drop(NE_KIND_PLAYLIST_TRACK_ORDER, 0);
    if (np.write_kind && np.write_gen) ne_api_drop(np.write_kind, np.write_gen);
    np_lift_end_ui();
    np_po_clear();
    if (np.sort_back_valid) {
        ne_rows_free(&np.sort_back);
        np.sort_back_valid = 0;
    }
    if (np.handle) bitmap_destroy(np.handle);
    np_write_ids_free();
    np_manage_keep_free();
    m1_timer_stop(&np.timer);
    ne_cover_cancel_queued();
    nerowmenu_free(&np.rm);
    nerowmenu_free(&np.popup);
    if (np.rows.v) ne_rows_free(&np.rows);
    np_detail_clear();
    np_order_free();
    np_pick_free();
    np_edit_free();
    np.qpending = 0;
    ne_queue_cancel();
    m1_sel_free(&np.sel);
    grid_free(&np.g);
    grid_free(&np.gg);
    az_free(&np.az);
    if (np.chev) bitmap_destroy(np.chev);
    if (np.add_plus) bitmap_destroy(np.add_plus);
    if (np.add_done) bitmap_destroy(np.add_done);
    np_add_cleanup();
    np_seq++;
    memset(&np, 0, sizeof np);
    return RET_OK;
}

static void np_handle_account(ne_result_t *r) {
    if (np.waiting_kind == NE_KIND_ACCOUNT) {
        np.waiting_kind = 0;
        np.req_gen = 0;
    }
    np.account_pending = 0;
    np.account_deadline = 0;
    if (r->code != NE_OK) {
        np.error_key = np_err_key(r->code);
        if (np.loading) np.loading = 0;
        np_update_layout();
        np_update_status();
        np.dirty = 1;
        return;
    }
    if (np.uid[0] && strcmp(np.uid, r->uid) != 0) {
        np.fav_id[0] = 0;
        np.fav_resolve = 0;
    }
    np_copy(np.uid, sizeof np.uid, r->uid);
    np_copy(np.nick, sizeof np.nick, r->nick);
    np.vip = r->vip ? 1 : 0;
    np.account_loaded = 1;
    np.error_key = 0;
    np_likes_step();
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
    if (kind == NP_MY_CREATED && np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].pick) {
        int pout = 0;
        for (int i = 0; i < rows->n; ++i) {
            unsigned char fl = rows->v[i].flags;
            if ((fl & NE_ROW_OWNED) && !(fl & (NE_ROW_LIKED | NE_ROW_SUBSCRIBED))) {
                if (pout != i) rows->v[pout] = rows->v[i];
                ++pout;
            }
        }
        rows->n = pout;
        return;
    }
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
    if (np.manage) {
        if (!(np.manage == 1 && kind == NP_MY_CREATED && !np_is_pick())) return 0;
    } else if (np.select)
        return 0;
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
    int was_detail_bg = np.detail_refreshing;
    int was_detail_need = np.detail_need_pending;
    np.detail_need_pending = 0;
    if (kind != NP_PLAYLIST_TRACKS) np.detail_refreshing = 0;
    if (kind == NP_PLAYLIST_INFO) {
        int bg = was_detail_bg;
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.loading = 0;
        if (r->code == NE_OK) {
            char pid[NE_ID];
            np_copy(pid, sizeof pid, np.stack[np.depth].id);
            np_detail_take(pid, &r->pl);
            np.error_key = 0;
            if (!np_detail_editable(pid)) {
                if (np.depth > 0 && np.stack[np.depth].kind == NP_PLAYLIST_INFO &&
                    !strcmp(np.stack[np.depth].id, pid)) {
                    --np.depth;
                    np.force_refresh = 0;
                    np_load(0);
                }
            } else {
                np_info_fill_rows();
                np_order_sync(0);
                np_set_title();
            }
        } else if (!bg) {
            np.error_key = np_err_key(r->code);
        }
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        return;
    }
    if (kind == NP_PLAYLIST_SORT) {
        int bg = was_detail_bg;
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.wait_deadline = 0;
        np.loading = 0;
        np.detail_need_pending = 0;
        if (r->code == NE_OK) {
            char pid[NE_ID];
            np_copy(pid, sizeof pid, np.stack[np.depth].id);
            np_detail_take(pid, &r->pl);
            if (!np_detail_editable(pid)) {
                np_sort_close_restore();
            } else {
                if (np.sort_back_valid) ne_rows_free(&np.sort_back);
                np.sort_back = r->rows;
                memset(&r->rows, 0, sizeof r->rows);
                np.sort_back_valid = 1;
                np.error_key = 0;
                if (!np.detail.complete) pod_toast(TR("Playlist is too large"));
                np_sort_fill_rows();
                np_order_sync(0);
                np_set_title();
            }
        } else if (!bg) {
            np.error_key = np_err_key(r->code);
            np_sort_fill_rows();
        }
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        return;
    }
    if (kind == NP_PLAYLIST_TRACKS && was_detail_need && r->code != NE_OK) {
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.loading = 0;
        np.detail_refreshing = 0;
        np.refreshing = 0;
        np.cache_stale = 0;
        np.error_key = np_err_key(r->code);
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
        return;
    }
    if (kind == NP_PLAYLIST_TRACKS && was_detail_bg) {
        np.detail_refreshing = 0;
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.loading = 0;
        if (r->code == NE_OK) {
            char pid[NE_ID];
            np_copy(pid, sizeof pid, np.stack[np.depth].id);
            np_detail_take(pid, &r->pl);
            int more = r->rows.more && r->rows.raw_n > 0;
            int next = r->next_offset;
            np_clear_rows();
            np.rows = r->rows;
            r->rows.v = (ne_row_t *)0;
            r->rows.n = 0;
            r->rows.truncated = 0;
            np.page_offset = next;
            np.page_more = more && ne_scope_paged(np_scope_for_frame(&np.stack[np.depth]));
            np.page_error = 0;
            np.error_key = 0;
            np_filter_rows(&np.rows, kind);
            np_order_sync(0);
            if (np.cache_ok) {
                np.cache_first_n = np.rows.n;
                np.cache_first_more = np.page_more;
                np_cache_save();
            }
        }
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
            np.error_key = np_err_key(r->code);
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            return;
        }
        np.error_key = 0;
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
    int edit_same = kind == NP_PLAYLIST_TRACKS && np.edit_mode && np.edit_pid[0] && np.depth >= 0 &&
                    np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_PLAYLIST_TRACKS &&
                    !strcmp(np.stack[np.depth].id, np.edit_pid);
    if (kind == NP_PLAYLIST_TRACKS && r->code == NE_OK) {
        char pid[NE_ID];
        np_copy(pid, sizeof pid, np.stack[np.depth].id);
        np_detail_take(pid, &r->pl);
        if (edit_same && !np_detail_editable(pid)) {
            np_edit_mode_leave();
            edit_same = 0;
        }
        if (edit_same && !np.detail.complete && !np.add_open_pending) pod_toast(TR("Playlist is too large"));
        if (edit_same && np.select && np.sel.bits && !np.edit_restore) np_edit_marks_capture();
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
            np.page_offset = next;
            np.page_more = more;
            if (np_append_rows(&r->rows, kind) < 0) {
                np.page_offset = old_off;
                np.page_more = old_more;
                np.page_error = NE_ERR;
            } else {
                np.cache_hit = 0;
                np_cache_defer();
                np_order_sync(0);
                if (np.manage) np_manage_rows_appended();
            }
        }
        np_manage_auto_more();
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
        if (r->code != NE_OK) {
            np.error_key = 0;
            np.page_loading_more = 0;
            np.cache_stale = 1;
            np.refresh_retry_at = (unsigned)time_now_ms() + NE_PAGE_RETRY_MS;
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
            np.error_key = 0;
            np.page_error = 0;
            if (np.manage) np_manage_rows_loaded();
            np_update_layout();
            np_update_status();
            np_title_update();
            np.dirty = 1;
            return;
        }
        nerowmenu_close(&np.rm);
        np.press = np.down = 0;
        np.like_wait = 0;
        np.nlike_idx = 0;
        np_clear_rows();
        np.rows = r->rows;
        r->rows.v = (ne_row_t *)0;
        r->rows.n = 0;
        r->rows.truncated = 0;
        np.page_offset = next;
        np.page_more = more;
        np.page_error = 0;
        np.error_key = 0;
        np.cache_first_n = np.rows.n;
        np.cache_first_more = more;
        np.cache_hit = 0;
        np.cache_stale = 0;
        np_order_sync(0);
        if (np.manage) np_manage_rows_loaded();
        np_cache_save();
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
        np_clear_rows();
        np.page_offset = 0;
        np.page_more = 0;
        np.page_error = 0;
        np.cache_first_n = 0;
        np.cache_first_more = 0;
        np.cache_stale = 0;
        np.error_key = np_err_key(r->code);
        np_update_layout();
        np_update_status();
        np.dirty = 1;
        return;
    }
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
    np.error_key = 0;
    np.cache_first_n = np.rows.n;
    np.cache_first_more = np.page_more;
    np.cache_hit = 0;
    np.cache_stale = 0;
    np_order_sync(0);
    if (edit_same && np.select && !np.edit_restore) {
        np.edit_info = np_detail_fresh_for(np.edit_pid) ? 1 : 0;
        np_edit_setup_selection(2);
        np_edit_marks_clear();
    }
    if (np.manage) np_manage_rows_loaded();
    np_cache_save();
    np_update_layout();
    np_update_status();
    np_title_update();
    np.dirty = 1;
}

static int neg_tick(const void *timer) {
    (void)timer;
    if (!np.win) return RET_OK;
    if (!m1_screen_lit()) {
        if (!np.dark) {
            np.dark = 1;
            np_cache_flush();
            ne_cache_flush((unsigned)time_now_ms(), 1);
            ne_cover_cancel_queued();
        }
        np_retime(POD_DARK_MS);
        return RET_REPEAT;
    }
    if (np.dark) {
        np.dark = 0;
        np.dirty = 1;
    }
    np_retime(NE_PAGE_MS);
    unsigned now = (unsigned)time_now_ms();
    if (!ne_play_timer_active()) ne_play_step(now);
    {
        int qafter = 0;
        int qr = ne_queue_take_result(&qafter);
        if (qr) {
            np.qpending = 0;
            np_queue_toast(qr, qafter);
            np.dirty = 1;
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
        if (np.loading) {
            np.loading = 0;
            np.error_key = np_err_key(NE_ERR);
        }
        np.dirty = 1;
    }
    if (np.account_pending && np.waiting_kind != NE_KIND_ACCOUNT) {
        ne_result_t r;
        while (np.account_pending && ne_api_take_match(NE_KIND_ACCOUNT, np.account_gen, &r)) {
            np_handle_account(&r);
            ne_result_free(&r);
        }
    }
    if (np.waiting_kind && np.waiting_kind != NE_KIND_ACCOUNT && np.wait_deadline &&
        (int)(now - np.wait_deadline) >= 0) {
        int k = np.waiting_kind;
        ne_api_drop(k, np.req_gen);
        np.waiting_kind = 0;
        np.req_gen = 0;
        np.wait_deadline = 0;
        if (np.fav_resolve) np.fav_resolve = 0;
        if (np.detail_refreshing) {
            np.detail_refreshing = 0;
            np.loading = 0;
        } else if (np.page_loading_more) {
            np.page_loading_more = 0;
            np.page_error = NE_ERR;
        } else if (np.refreshing) {
            np.refreshing = 0;
            np.loading = 0;
            np.cache_stale = 1;
            np.refresh_retry_at = now + NE_PAGE_RETRY_MS;
        } else if (np.loading) {
            np.loading = 0;
            if (np.detail_need_pending) {
                np.detail_need_pending = 0;
                np.cache_stale = 0;
                np.error_key = np_err_key(NE_ERR);
            } else if (np.cache_hit) {
                np.cache_stale = 1;
                np.refresh_retry_at = now + NE_PAGE_RETRY_MS;
            } else {
                np.error_key = np_err_key(NE_ERR);
            }
        }
        np.dirty = 1;
    }
    while (np.waiting_kind) {
        ne_result_t r;
        if (!ne_api_take_match(np.waiting_kind, np.req_gen, &r)) break;
        if (np.waiting_kind == NE_KIND_ACCOUNT)
            np_handle_account(&r);
        else if (np.waiting_kind == NE_KIND_ROWS)
            np_handle_rows(&r);
        ne_result_free(&r);
    }
    if (np.add_open_pending && !np.loading && !np.waiting_kind && np.error_key) np.add_open_pending = 0;
    if (np.add_open_pending && !np.loading && !np.waiting_kind && !np.error_key && np.depth >= 0 &&
        np.depth < NP_FRAMES) {
        np_frame_t *f = &np.stack[np.depth];
        if (f->kind == NP_PLAYLIST_TRACKS && np_detail_fresh_for(f->id)) {
            np.add_open_pending = 0;
            if (np_detail_editable(f->id) && np.detail.complete) {
                char pid[NE_ID], name[NE_TITLE];
                np_copy(pid, sizeof pid, f->id);
                np_copy(name, sizeof name, np.detail.name[0] ? np.detail.name : f->title);
                np_add_songs_open(pid, name);
            } else if (np_detail_editable(f->id))
                pod_toast(TR("Playlist is too large"));
            np.dirty = 1;
        }
    }
    if (np.album_sub_pending && np.album_sub_at && (int)(now - np.album_sub_at) >= 0) {
        ne_api_drop(NE_KIND_ALBUM_SUB, np.album_sub_gen);
        np.album_sub_pending = 0;
        pod_toast(TR("Try Again"));
    }
    if (np.album_unsub_pending && np.album_unsub_at && (int)(now - np.album_unsub_at) >= 0) {
        ne_api_drop(NE_KIND_ALBUM_UNSUB, np.album_unsub_gen);
        np.album_unsub_pending = 0;
        pod_toast(TR("Try Again"));
    }
    for (;;) {
        ne_result_t r;
        if (!ne_api_take_kind(NE_KIND_ALBUM_SUB, &r)) break;
        if (np.album_sub_pending && r.gen == np.album_sub_gen) {
            np.album_sub_pending = 0;
            if (r.code == NE_OK) {
                np_invalidate_my_albums();
                pod_toast(TR("Added to My Albums"));
            } else
                pod_toast(TR("Try Again"));
        }
        ne_result_free(&r);
    }
    for (;;) {
        ne_result_t r;
        if (!ne_api_take_kind(NE_KIND_ALBUM_UNSUB, &r)) break;
        if (np.album_unsub_pending && r.gen == np.album_unsub_gen) {
            np.album_unsub_pending = 0;
            if (r.code == NE_OK) {
                np_invalidate_my_albums();
                if (np.depth >= 0 && np.depth < NP_FRAMES && np.stack[np.depth].kind == NP_MY_ALBUMS) {
                    np.force_refresh = 1;
                    np_load(0);
                }
                pod_toast(TR("Removed from My Albums"));
            } else
                pod_toast(TR("Try Again"));
        }
        ne_result_free(&r);
    }
    int logged = ne_api_logged_in() ? 1 : 0;
    unsigned ag = ne_auth_gen();
    if (logged != np.logged || ag != np.auth_gen) {
        int was = np.logged;
        np.logged = logged;
        np.auth_gen = ag;
        np_session_reset(was && !logged);
    }
    np_move_sync();
    np_likes_step();
    if (np.like_wait > 0) {
        np_sync_likes();
        --np.like_wait;
        if (!np.like_wait) {
            if (ne_like_pending() == 0)
                np.nlike_idx = 0;
            else
                np.like_wait = 2;
        }
    }
    if (home_off() && np.po_phase) {
        np_po_fail(NE_ERR, 1);
    }
    if (home_off() && (np.write_kind || np.write_ids)) {
        if (np.write_op == NP_WRITE_CREATE_OP) {
            if (np.write_kind && np.write_gen) ne_api_drop(np.write_kind, np.write_gen);
            np_write_done();
            np_nav_sync();
            np.create_name[0] = 0;
            pod_toast(TR("Try Again"));
        } else if (np.write_ids) {
            if (np.write_kind && np.write_gen) ne_api_drop(np.write_kind, np.write_gen);
            for (int i = np.write_pos; i < np.write_n; ++i) np.write_res[i] = 2;
            np.write_failed = 1;
            if (!np.write_fail_code) np.write_fail_code = NE_ERR;
            np.write_pos = np.write_n;
            np_write_done();
            np_manage_finish();
        } else if (np.write_op == NP_WRITE_COLLECT_OP || np.write_op == NP_WRITE_META_OP ||
                   np.write_op == NP_WRITE_INFO_DEL_OP) {
            if (np.write_kind && np.write_gen) ne_api_drop(np.write_kind, np.write_gen);
            np_write_done();
            pod_toast(TR("Try Again"));
        }
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
    }
    if (home_off() && np.edit_active) {
        if (np.edit_gen) ne_api_drop(NE_KIND_PLAYLIST_EDIT, np.edit_gen);
        np.edit_at = 0;
        np.edit_failed = 1;
        np.edit_fail_code = NE_ERR;
        np_edit_finish();
        np_update_layout();
        np_update_status();
        np_title_update();
        np.dirty = 1;
    }
    np_write_tick(now);
    np_po_tick(now);
    np_edit_tick();
    if (np.cover_wait > 0) {
        np_cover_tick();
        if (--np.cover_wait == 0) np.cover_wait = 0;
    }
    unsigned dv = ne_dl_version(), dsv = ne_dl_struct_version();
    if (np.dl_ver != dv || np.dl_struct_ver != dsv) {
        if (np_is_downloads_page()) {
            if (np.dl_struct_ver != dsv) {
                if (!(nerowmenu_on(&np.rm) && np.rm.open)) {
                    np_build_downloads_rows();
                    np_update_layout();
                    np_update_status();
                    np_title_update();
                    np.dirty = 1;
                }
            } else {
                np.dl_ver = dv;
                np.dirty = 1;
            }
        } else if (np.depth == 0) {
            int has = ne_dl_count() > 0 ? 1 : 0;
            if (has != np.dl_shown) {
                np_build_root_rows();
                np_update_layout();
                np_update_status();
                np_title_update();
                np.dirty = 1;
            } else {
                np.dl_ver = dv;
                np.dl_struct_ver = dsv;
            }
        } else {
            np.dl_ver = dv;
            np.dl_struct_ver = dsv;
        }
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
    }
    if (np.manage) np_manage_auto_more();
    if (np.depth >= 0 && np_paged_kind(np.stack[np.depth].kind) && np.page_more && !np.loading && !np.waiting_kind &&
        !np.page_loading_more && !np.page_error && (int)(now - np.page_retry_at) >= 0 && !np.cache_stale &&
        !np.refreshing && np.rows.n < NE_ROWS_MAX && np_off() + GRID_VIEW_H + NP_PAGE_NEAR >= np_content_h()) {
        if (np_request_more()) np.dirty = 1;
    }
    if (np.dirty) {
        np_update_layout();
        np_update_status();
        np_redraw();
    }
    return RET_REPEAT;
}

int nemusic_active(void) { return np.win != 0; }

int nemusic_open(void) {
    if (np.win) {
        m1_restack_window("m1plus_nemusic");
        return 0;
    }
    memset(&np, 0, sizeof np);
    if (ne_export_active()) {
        np.move_seen = 1;
        if (npx.move_close)
            np.move_close = 1;
        else
            np.move_bg = 1;
    } else {
        npx.move_close = 0;
        if (ne_export_count() > 0) ne_export_close();
        np_move_sync();
    }
    np_view_reset();
    np.logged = ne_api_logged_in() ? 1 : 0;
    np.auth_gen = ne_auth_gen();
    if (np.logged) ne_list_owner_get(np.uid, sizeof np.uid);
    np.win = window_open("m1plus_nemusic");
    if (!np.win) {
        memset(&np, 0, sizeof np);
        return -1;
    }
    widget_on(np.win, EVT_DESTROY, neg_on_destroy, np.win);
    widget_on(np.win, EVT_WINDOW_TO_FG, np_on_fg, (void *)0);
    widget_on(np.win, EVT_WINDOW_TO_BG, neg_on_bg, (void *)0);
    np.btn_return = m1_bind(np.win, "btn_return", np_on_back, (void *)0);
    np.np_btn = m1_bind(np.win, "btn_backtoplayer", m1_on_player, (void *)0);
    np.list_w = widget_lookup(np.win, "nemusic_listview", 1);
    np.sv = widget_lookup(np.win, "nemusic_scrollview", 1);
    np.view = widget_lookup(np.win, "nemusic_view", 1);
    np.status = widget_lookup(np.win, "label_status", 1);
    np.spin = widget_lookup(np.win, "ne_spin", 1);
    np.title = widget_lookup(np.win, "label_title", 1);
    np.big = widget_lookup(np.win, "nemusic_title", 1);
    np.fade = widget_lookup(np.win, "img_nb_fade", 1);
    np.st_title = widget_lookup(np.win, "label_row_title", 1);
    np.st_sub = widget_lookup(np.win, "label_row_sub", 1);
    np.st_gtitle = widget_lookup(np.win, "label_grid_title", 1);
    np.st_gsub = widget_lookup(np.win, "label_grid_sub", 1);
    np.st_badge = widget_lookup(np.win, "label_badge", 1);
    np.st_chip_on = widget_lookup(np.win, "label_chip_on", 1);
    np.st_chip_off = widget_lookup(np.win, "label_chip_off", 1);
    np.st_value = widget_lookup(np.win, "label_quality_value", 1);
    np.st_search = widget_lookup(np.win, "label_search_text", 1);
    np.st_search_hint = widget_lookup(np.win, "label_search_hint", 1);
    np.st_schip = widget_lookup(np.win, "label_search_chip", 1);
    np.st_schip_on = widget_lookup(np.win, "label_search_chip_on", 1);
    np.sfield = widget_lookup(np.win, "ne_sfield", 1);
    np.sfield_text = widget_lookup(np.win, "ne_sfield_text", 1);
    np.sfield_hint = widget_lookup(np.win, "ne_sfield_hint", 1);
    np.sfield_clear = widget_lookup(np.win, "ne_sfield_clear", 1);
    np_art_layout_chips();
    np_search_layout_chips();
    np.az.win = np.win;
    np.az.sv = np.sv;
    az_prefs(&np.az);
    np.az_ok = az_bind(&np.az, np.win);
    if (np.az_ok) {
        az_make_disc(&np.az);
        az_bind_rail(&np.az, np_on_rail, np_on_rail_paint);
    }
    np.btn_play = m1_bind(np.win, "ne_play", neg_on_play, (void *)0);
    np.btn_shuffle = m1_bind(np.win, "ne_shuffle", np_on_shuffle, (void *)0);
    np.btn_more = m1_bind(np.win, "btn_more", np_on_more, (void *)0);
    np.btn_listplus = m1_bind(np.win, "btn_listplus", np_on_listplus, (void *)0);
    np.ne_select = m1_bind(np.win, "ne_select", np_on_select, (void *)0);
    np.btn_scan = m1_bind(np.win, "ne_scan", np_on_scan, (void *)0);
    np.btn_import = m1_bind(np.win, "ne_import", np_on_import, (void *)0);
    np.btn_selall = m1_bind(np.win, "btn_selall", np_on_selall, (void *)0);
    np.ne_bar = widget_lookup(np.win, "ne_bar", 1);
    np.ne_dl = m1_bind(np.win, "ne_dl", np_on_sel_dl, (void *)0);
    np.ne_next = m1_bind(np.win, "ne_next", np_on_sel_next, (void *)0);
    np.ne_after = m1_bind(np.win, "ne_after", np_on_sel_after, (void *)0);
    np.ne_pladd = m1_bind(np.win, "ne_pladd", np_on_sel_pladd, (void *)0);
    np.ne_pldel = m1_bind(np.win, "ne_pldel", np_on_sel_pldel, (void *)0);
    np.ne_move = m1_bind(np.win, "ne_move", np_on_sel_move, (void *)0);
    np.ne_cancel = m1_bind(np.win, "ne_cancel", np_on_cancel, (void *)0);
    np.ne_manage_bar = widget_lookup(np.win, "ne_manage_bar", 1);
    np.ne_manage_act = m1_bind(np.win, "ne_manage_act", np_on_manage_act, (void *)0);
    np.ne_edit_bar = widget_lookup(np.win, "ne_edit_bar", 1);
    np.ne_edit_del = m1_bind(np.win, "ne_edit_del", np_on_edit_del, (void *)0);
    np.ne_edit_add = m1_bind(np.win, "ne_edit_add", np_on_edit_add, (void *)0);
    if (vs_bind(&np.vs, np.win, np_on_vs_item, np_on_vs_scrim, VS_ALL_SORTS | VS_WITH_VIEWS) != 0) {
        navigator_back();
        return -1;
    }
    if (np.sfield) widget_on(np.sfield, EVT_POINTER_UP, np_on_sfield, (void *)0);
    if (np.sfield_clear) widget_on(np.sfield_clear, EVT_CLICK, np_on_sfield_clear, (void *)0);
    if (!np.list_w || !np.sv || !np.view || !np.status || !np.title || !np.big || !np.st_title || !np.st_sub ||
        !np.btn_play || !np.btn_shuffle || !np.btn_return || !np.btn_selall || !np.ne_bar || !np.ne_dl || !np.ne_next ||
        !np.ne_after || !np.ne_pladd || !np.ne_pldel || !np.ne_move || !np.ne_cancel || !np.ne_select) {
        navigator_back();
        return -1;
    }
    m1_sel_init(&np.sel, np.win, np.btn_return, np.title, np.btn_selall, np.ne_bar, (void *)0, (void *)0, np_sel_can,
                (void *)0);
    m1_show(np.btn_selall, 0);
    m1_show(np.ne_bar, 0);
    np_show(np.ne_move, 0);
    np_sel_set(np.ne_move, 0);
    np_show(np.ne_cancel, 0);
    np_show(np.btn_listplus, 0);
    np_show(np.ne_manage_bar, 0);
    np_show(np.ne_manage_act, 0);
    np_show(np.ne_edit_bar, 0);
    np_show(np.ne_edit_del, 0);
    np_show(np.ne_edit_add, 0);
    if (np.btn_more) grid_title_end(np.title, NAV_VIEW_X);
    if (np.status) widget_on(np.status, EVT_CLICK, np_on_retry_click, (void *)0);
    m1_centre_pill(np.btn_play, SG_PILL_W);
    m1_centre_pill(np.btn_shuffle, SG_PILL_W);
    nerowmenu_bind_rows(&np.rm, np.win, RM_NEMUSIC_ROWS);
    if (np.rm.win && np.rm.card && np.rm.item[0] && np.rm.item[1]) np.rm.on = 1;
    nerowmenu_bind_popup(&np.popup, np.win);
    np.add_plus = nerowmenu_make_bmp(np.win, "sg_padd", RM_DOTS_PX, 0x00ffffffu);
    np.add_done = nerowmenu_make_bmp(np.win, "sg_pdone", RM_DOTS_PX, SG_HANDLE_RGB);
    np.handle = nerowmenu_make_bmp(np.win, "sg_handle", SG_HANDLE_PX, SG_HANDLE_RGB);
    if (!grid_init(&np.g, np.win, NP_TILES, NP_ICON, 0)) {
        navigator_back();
        return -1;
    }
    grid_shape(&np.g, NP_ICON, 0, 1);
    grid_placeholder(&np.g);
    np.chev = m1_make_chevron();
    widget_on(np.view, EVT_POINTER_DOWN, np_on_down, (void *)0);
    widget_on(np.view, EVT_POINTER_MOVE, np_on_move, (void *)0);
    widget_on(np.view, EVT_POINTER_UP, np_on_up, (void *)0);
    widget_on(np.view, EVT_POINTER_ABORT, np_on_abort, (void *)0);
    widget_on(np.view, EVT_AFTER_PAINT, np_on_paint, (void *)0);
    np.noscroll = grid_scroll_bind(np.sv, np_on_scroll, np.title, &np.title_on);
    np.depth = 0;
    np.stack[0].kind = NP_ROOT;
    np.stack[0].title_key = 1;
    np.stack[0].area = np.stack[0].type = np.stack[0].initial = -1;
    np_copy(np.stack[0].title, sizeof np.stack[0].title, "NetEase Cloud Music");
    if (!np_arm()) {
        navigator_back();
        return -1;
    }
    np_load(0);
    return 0;
}
