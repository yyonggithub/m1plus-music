/* Neutral extension boundary (patch/ext.h, docs/modules/extension.md): static dispatch to the NetEase provider.
 * Shared files call only ext_*; ordinary local, Subsonic and TIDAL inputs take the neutral defaults. */
#include "offsets.inc"
#include "stock.h"
#include "acts.h"
#include "covercache.h"
#include "fnv.h"
#include "i18n.h"
#include "lvhost.h"
#include "ext.h"
#include "neplay.h"
#include "necover.h"
#include "nelyric.h"
#include "nequal.h"
#include "neaudio.h"
#include "neexport.h"
#include "nestream.h"
#include "nedl.h"
#include "lvne.h"

int ext_rec_owned(void *rec) { return ne_rec_ours(rec); }

int ext_path_owned(const char *path) { return ne_cache_path_ours(path); }

int ext_rec_remote(void *rec) {
    return ext_rec_owned(rec) || ext_path_owned(rec ? cc_str(rec, REC_PATH) : (const char *)0);
}

int ext_rec_server(void *rec) { return rec && ext_rec_remote(rec); }

int ext_rec_fav(void *rec) {
    if (!rec) return -2;
    if (ne_rec_ours(rec)) {
        int liked = ne_rec_liked(rec) != 0;
        return ne_likes_ready() ? liked : -1;
    }
    if (ne_cache_path_ours(cc_str(rec, REC_PATH))) return -1;
    return -2;
}

int ext_rec_liked(void *rec) { return ne_rec_ours(rec) && ne_rec_liked(rec) != 0; }

int ext_path_fav(const char *path) { return path && ne_cache_path_ours(path) ? -1 : -2; }

unsigned ext_rec_fav_gen(void *rec) { return ne_rec_ours(rec) ? ne_likes_gen() : 0; }

int ext_rec_likes_needed(void *rec) { return ne_rec_ours(rec) != 0; }

void ext_likes_sync(void) { (void)ne_likes_sync(); }

unsigned ext_likes_gen(void) { return ne_likes_gen(); }

void ext_rec_likes_sync(void *rec) {
    if (ne_rec_ours(rec)) (void)ne_likes_sync();
}

int ext_rec_fav_toggle(void *rec) {
    if (!rec || (!ne_rec_ours(rec) && !ne_cache_path_ours(cc_str(rec, REC_PATH)))) return 0;
    lvh_toast(TR("NetEase likes are read-only"), 1200);
    return 1;
}

int ext_rec_lookup(void *rec, int artist) {
    char sid[NE_ID];
    if (!rec || !ne_rec_ours(rec)) return -1;
    if (!ne_rec_song_id(rec, sid, sizeof sid)) return 0;
    return nemusic_open_lookup(sid, artist, cc_str(rec, artist ? REC_ARTIST : REC_ALBUM)) ? 1 : 0;
}

int ext_rec_lookup_available(void *rec) { return ne_rec_ours(rec) != 0; }

int ext_rec_cover(void *rec, char *path, unsigned cap) { return ne_rec_cover(rec, path, cap); }

const char *ext_rec_now_cover(void *rec) { return ne_now_cover(rec); }

int ext_rec_thumb(void *rec, char *path, unsigned cap) { return ne_rec_thumb(rec, path, cap); }

unsigned ext_cover_gen(void) { return ne_cover_gen(); }

unsigned ext_rec_cover_ver(void *rec) { return ne_rec_ours(rec) ? ne_rec_cover_ver(rec) : 0; }

int ext_rec_song_id(void *rec, char *out, unsigned cap) { return ne_rec_song_id(rec, out, cap); }

int ext_rec_size(void *rec) { return ne_rec_size(rec); }

int ext_rec_level(void *rec, char *out, unsigned cap) { return ne_rec_level(rec, out, cap); }

const char *ext_level_label(const char *level) { return ne_level_label(level); }

unsigned ext_rec_info_ver(void *rec) {
    char sid[NE_ID], lv[16];
    unsigned h;
    int hs, hl, k;
    if (!ne_rec_ours(rec)) return 0;
    hs = ne_rec_song_id(rec, sid, sizeof sid);
    hl = ne_rec_level(rec, lv, sizeof lv);
    h = (unsigned)ne_rec_size(rec);
    for (k = 0; hs && sid[k]; ++k) h = (h ^ (unsigned char)sid[k]) * FNV_PRIME;
    for (k = 0; hl && lv[k]; ++k) h = (h ^ (unsigned char)lv[k]) * FNV_PRIME;
    return h;
}

int ext_rec_info_place(void *rec, char *out, unsigned cap) {
    char sid[NE_ID], lv[16];
    int hs, hl, n;
    if (!out || !cap) return 0;
    out[0] = 0;
    if (!ne_rec_ours(rec)) return 0;
    n = snprintf(out, cap, "%s", TR("NetEase Cloud Music"));
    hs = ne_rec_song_id(rec, sid, sizeof sid);
    hl = ne_rec_level(rec, lv, sizeof lv);
    if ((hs || hl) && n > 0 && n + 2 < (int)cap) {
        n += snprintf(out + n, cap - (unsigned)n, " (");
        if (hs && n + (int)strlen(sid) + 3 < (int)cap) n += snprintf(out + n, cap - (unsigned)n, "%s", sid);
        if (hl && n + (int)strlen(lv) + 3 < (int)cap) {
            if (hs) n += snprintf(out + n, cap - (unsigned)n, ", ");
            n += snprintf(out + n, cap - (unsigned)n, "%s", TR(ne_level_label(lv)));
        }
        if (n + 2 < (int)cap) snprintf(out + n, cap - (unsigned)n, ")");
    }
    return 1;
}

int ext_lyric_state(void) { return ne_lyric_state(); }

void ext_lyric_request(void) { ne_lyric_request_current(); }

int ext_lyric_retry(void) { return ne_lyric_retry(); }

int ext_lyric_resolve(void *rec, char *path, unsigned cap, int *handled) {
    if (handled) *handled = 0;
    if (!rec || !ne_rec_ours(rec)) return 0;
    if (handled) *handled = 1;
    return ne_lyric_access(rec, path, cap);
}

void ext_boot_early(void) { ne_stream_boot(); }

void ext_boot_ready(void) { ne_dl_boot(); }

void ext_play_retime(void) { ne_play_retime(); }

int ext_open_row(int action) {
    if (action != ACT_NEMUSIC) return 0;
    (void)nemusic_open();
    return 1;
}

void ext_destination_closed(void) { ne_export_disarm(); }

static const char *const ext_setting_files[] = {NEQUAL_FILE, NE_CACHE_FILE};

int ext_setting_file_count(void) { return (int)(sizeof ext_setting_files / sizeof ext_setting_files[0]); }

const char *ext_setting_file_path(int i) {
    return i >= 0 && i < (int)(sizeof ext_setting_files / sizeof ext_setting_files[0]) ? ext_setting_files[i]
                                                                                       : (const char *)0;
}
