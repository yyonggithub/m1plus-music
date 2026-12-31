/* NetEase Cloud Music's pure JSON and cookie helpers (patch/neparse.c; docs/modules/netease.md): bounded pcjson extraction, row batches, player URL answers and the
 * card's cookie jar. No network, no stock calls, no UI: the API worker and the tests call these. */
#pragma once

#define NE_ID 32
#define NE_TITLE 128
#define NE_SUB 128
#define NE_ART 256
#define NE_ARTISTS_MAX 256
#define NE_URL_MAX 512
#define NE_ROWS_MAX 1000
#define NE_LIKES_SET_MAX 8192
#define NE_DESC_MAX 255
#define NE_TAGS_MAX 255

enum { NE_ROW_SONG = 1, NE_ROW_PLAYLIST, NE_ROW_PODCAST, NE_ROW_PROGRAM, NE_ROW_ALBUM, NE_ROW_ARTIST };
enum { NE_BADGE_VIP = 1, NE_BADGE_TRIAL = 2, NE_BADGE_PLAYING = 4 };
/* Playlist grouping bits carried in ne_row_t.flags next to the badge bits (nepage.c splits created/subscribed lists and puts the liked list first). */
enum { NE_ROW_LIKED = 8, NE_ROW_OWNED = 16, NE_ROW_SUBSCRIBED = 32 };
enum {
    NE_SCOPE_PERSONALIZED = 1,
    NE_SCOPE_RECOMMEND,
    NE_SCOPE_PLAYLISTS,
    NE_SCOPE_PLAYLIST_TRACKS,
    NE_SCOPE_RECENT,
    NE_SCOPE_ALBUMS,
    NE_SCOPE_ALBUM_TRACKS,
    NE_SCOPE_DJ_SUB,
    NE_SCOPE_DJ_HOT,
    NE_SCOPE_DJ_PROGRAMS,
    NE_SCOPE_SONG_DETAILS,
    NE_SCOPE_TOPLIST,
    NE_SCOPE_ARTISTS,
    NE_SCOPE_ARTIST_SONGS,
    NE_SCOPE_ARTIST_ALBUMS,
    NE_SCOPE_SEARCH,
    NE_SCOPE_SEARCH_PLAYLISTS,
    NE_SCOPE_SEARCH_ALBUMS,
    NE_SCOPE_SEARCH_ARTISTS
};

typedef struct {
    unsigned char kind, flags;
    char id[NE_ID], title[NE_TITLE], sub[NE_SUB], album[NE_SUB], art[NE_ART];
    unsigned duration_ms, play_count, track_count, year;
} ne_row_t;

typedef struct {
    ne_row_t *v;
    int n;
    int truncated;
    int more; /* paged scopes: 1 has more, 0 end, -1 unknown (no API boolean) */
    int raw_n; /* paged scopes: elements in the returned array before validity filtering */
} ne_rows_t;

typedef struct {
    char title[NE_TITLE], artist[NE_ARTISTS_MAX], album[NE_SUB], album_artist[NE_SUB], album_id[NE_ID],
        cover_url[NE_ART];
    unsigned track, disc, year;
    /* The first song-detail artist entry with a name, for lookup. */
    char artist_id[NE_ID], artist_name[NE_SUB];
} ne_meta_t;

typedef struct {
    char id[NE_ID], url[NE_URL_MAX], level[16], type[8];
    unsigned br, sr, size, expi_sec;
    unsigned char valid, trial;
} ne_url_t;

typedef struct {
    char name[NE_TITLE], description[NE_DESC_MAX + 1], tags[NE_TAGS_MAX + 1];
    unsigned track_count;
    unsigned char owned, subscribed, privacy, complete, liked;
    int nids;
    char (*ids)[NE_ID];
    unsigned *added_at;
    unsigned char *unavailable;
} ne_playlist_info_t;

/* 1 for the scopes whose list endpoints take limit/offset paging. */
int ne_scope_paged(int scope);
/* Releases out->v (if any) and zeroes out (more reset to -1, raw_n to 0). */
void ne_rows_free(ne_rows_t *r);
/* The top-level "code" of a login poll answer (e.g. 801, 802, 803, 800, -462), or -1 when missing/not a whole object. */
int ne_parse_login_code(const char *j, unsigned n);
/* The non-empty "unikey" string under 128 bytes into unikey (cap bytes); 1 on success, 0 otherwise. */
int ne_parse_qr_key(const char *j, unsigned n, char *unikey, unsigned cap);
/* Account/profile answer: uid (profile.userId, else account.id) as its exact digit/string text, nickname decoded, vip 1 when vipType > 0. 1 on success. */
int ne_parse_account(const char *j, unsigned n, char *uid, unsigned cap, char *nick, unsigned ncap, int *vip);
/* The playlist.trackIds[] ids (or top-level trackIds[]), up to max, each as its exact text in ids[][NE_ID]; *count gets the number stored. 1 when the array exists. */
int ne_parse_ids(const char *j, unsigned n, char ids[][NE_ID], int max, int *count);
/* The liked-songs ids[] of /api/song/like/get into ids (up to max unique ids, numeric or digit-string ids, skipping 0/UINT64_MAX and invalid
 * values): the number stored (0..max), or -1 when the ids array is missing/malformed or ids is NULL / max < 0. */
int ne_parse_likes(const char *j, unsigned n, unsigned long long *ids, int max);
/* Parses a list answer of scope into dynamically allocated rows (out must not hold live memory); returns 1 when the expected array exists (even empty), 0 otherwise.
 * Lists stop at NE_ROWS_MAX and mark truncated when more rows (or trackCount > NE_ROWS_MAX) exist. Recent rows are deduplicated by id in first-seen order. */
int ne_parse_rows(int scope, const char *j, unsigned n, ne_rows_t *out);
/* Same, with the account uid for the playlist owned/subscribed classification (NULL: subscribed bit alone). */
int ne_parse_rows_uid(int scope, const char *j, unsigned n, ne_rows_t *out, const char *uid);
/* Parses the data[] array of /api/song/enhance/player/url/v1 into out (capacity max), preserving response order; returns the number stored, or -1 when the
 * answer is malformed or has no data array. Each entry has valid=1 only for an http(s) URL under NE_URL_MAX bytes without '|' or '}' (and an item code 200 when present). */
int ne_parse_urls(const char *j, unsigned n, ne_url_t *out, int max);
/* Parses the lrc.lyric string of /api/song/lyric into out (cap bytes, decoded, cut on a character boundary): its byte length (>0), 0 when no
 * lyric text is present (missing lrc or empty lyric), -1 when the answer is not usable. */
int ne_parse_lyric(const char *j, unsigned n, char *out, unsigned cap);
/* Parses the matching songs[] entry of /api/v3/song/detail (first when song_id is empty/NULL) into out (zeroed first): title, artists joined as
 * the song rows do, album/album id/cover, track (no), disc (disc/cd), release year from publishTime and the primary artist's id/name; album and
 * artist ids are only filled when positive decimal ids, otherwise they stay empty. 1 when the answer has a songs array (a missing matching entry
 * leaves out zeroed), 0 when the answer or its songs array is malformed. */
int ne_parse_song_meta(const char *j, unsigned n, const char *song_id, ne_meta_t *out);
/* Parses /api/v1/album/<id> into out (zeroed first): album id/name/cover/year and album artist (artist.name or artists[] joined), plus the
 * matching songs[] entry's track (no) and disc (disc/cd); 1 when the album object exists, 0 otherwise. */
int ne_parse_album_meta(const char *j, unsigned n, const char *song_id, ne_meta_t *out);
/* Parses the playlist detail answer into out (zeroed first): playlist name/description/tags/privacy/creator/subscribed,
 * trackCount and, for a complete trackIds snapshot (all valid unique ids, count == trackCount, <= NE_ROWS_MAX), the
 * ids, added_at seconds (trackIds[].at ms, 0 on missing/overflow) and unavailable flags (privileges[].st < 0).
 * owned is 1 only when uid is non-NULL, matches creator.userId and the playlist is not subscribed/liked (specialType 5);
 * liked is 1 for specialType 5 (Favorites), never editable.
 * Returns 1 when the playlist object exists (complete=0 when the snapshot is absent/partial), 0 otherwise. */
int ne_parse_playlist_info(const char *j, unsigned n, const char *uid, ne_playlist_info_t *out);
/* Releases the snapshot arrays (if allocated) and zeroes p. */
void ne_playlist_info_free(ne_playlist_info_t *p);

/* Cookie jar helpers: jar is a NUL-terminated "KEY=VALUE; KEY2=VALUE2" string, cap bytes with its NUL.
 * ne_cookie_merge folds one Set-Cookie line's whitelisted cookie into jar (control bytes refused, overflow leaves jar unchanged); returns 1 when it changed the jar.
 * ne_cookie_value copies the exact key's value into out ("" when absent) and returns out, or NULL when absent.
 * ne_cookie_parse_import extracts whitelisted keys from a pasted Cookie string (n bytes; semicolon-separated) into out; 1 when at least one key was extracted,
 * 0 when none, -1 when malformed, over 16 KiB or it does not fit. */
int ne_cookie_merge(char *jar, unsigned cap, const char *set_cookie_line);
const char *ne_cookie_value(const char *jar, const char *key, char *out, unsigned cap);
int ne_cookie_parse_import(const char *txt, unsigned n, char *out, unsigned cap);
