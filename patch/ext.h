/* Neutral extension boundary for shared/upstream files (docs/modules/extension.md). Shared callers use these
 * capabilities without naming an extension; non-extension records and paths return the neutral defaults. */
#pragma once

#define EXT_SETTING_FILE_MAX 16 /* extension setting files appended after the shared table (patch/setfiles.c) */

int ext_rec_owned(void *rec);
int ext_path_owned(const char *path);
int ext_rec_remote(void *rec); /* ext_rec_owned(rec) || ext_path_owned(REC_PATH) */
int ext_rec_server(void *rec); /* extension record or cache path classified as server/read-only */
int ext_rec_fav(void *rec); /* -2 not extension, -1 hidden, 0/1 state */
int ext_rec_liked(void *rec); /* loaded extension like state; 0 for non-extension records */
int ext_path_fav(const char *path); /* -2 not extension, -1 hidden */
unsigned ext_rec_fav_gen(void *rec); /* 0 when not extension */
int ext_rec_likes_needed(void *rec); /* 1 when this record's like state should be loaded */
void ext_likes_sync(void); /* trigger account like-state load once */
unsigned ext_likes_gen(void); /* generation of the extension's like state */
void ext_rec_likes_sync(void *rec); /* convenience no-op unless extension wants it */
int ext_rec_fav_toggle(void *rec); /* 1 handled (toast/no write) */
int ext_rec_lookup(void *rec, int artist); /* -1 not extension, 0 handled RET_OK, 1 handled RET_STOP */
int ext_rec_lookup_available(void *rec);
int ext_rec_cover(void *rec, char *path, unsigned cap);
const char *ext_rec_now_cover(void *rec);
int ext_rec_thumb(void *rec, char *path, unsigned cap);
unsigned ext_cover_gen(void);
unsigned ext_rec_cover_ver(void *rec);
int ext_rec_song_id(void *rec, char *out, unsigned cap);
int ext_rec_size(void *rec);
int ext_rec_level(void *rec, char *out, unsigned cap);
const char *ext_level_label(const char *level);
unsigned ext_rec_info_ver(void *rec);
int ext_rec_info_place(void *rec, char *out, unsigned cap);
enum { EXT_LYRIC_NONE = 0, EXT_LYRIC_LOADING = 1, EXT_LYRIC_READY = 2, EXT_LYRIC_FAILED = 3 };
int ext_lyric_state(void); /* -1 not extension, else EXT_LYRIC_* */
void ext_lyric_request(void);
int ext_lyric_retry(void);
int ext_lyric_resolve(void *rec, char *path, unsigned cap, int *handled);
void ext_boot_early(void);
void ext_boot_ready(void);
void ext_play_retime(void);
int ext_open_row(int action);
void ext_destination_closed(void);
int ext_setting_file_count(void);
const char *ext_setting_file_path(int i);
