/* NetEase cache export session (patch/neexport.c; docs/modules/neexport.md). */
#pragma once
#include "neparse.h"

#define NE_EXPORT_PATH 512
#define NE_EXPORT_NAME 192

enum {
    NE_XE_OK = 0,
    NE_XE_EXISTS = 1,
    NE_XE_FORMAT = 2,
    NE_XE_CARD = 3,
    NE_XE_IO = 4,
    NE_XE_TRY = 5,
    NE_XE_CANCEL = 6,
    NE_XE_KEPT = 7
};

typedef struct {
    char id[NE_ID], title[NE_TITLE];
    int state; /* 0 wait, 1 moving, 2 done, 3 failed */
    unsigned pct;
    int err;
} ne_export_row_t;

/* UI thread: snapshot cached entries for ids and protect them from LRU eviction; returns the accepted count. */
int ne_export_arm(const char *const *ids, int n);
/* Start the export session into target; 1 when accepted and started, 0 on refusal/failure. */
int ne_export_begin(const char *target);
/* Open the shared LVGL destination picker (patch/lvedit.c) starting at start (normally /mnt/mmc), with
 * ne_export_begin as the path callback. Returns 0 once open, -1 when it could not open. */
int ne_export_move_open(const char *start);
/* Cancel an armed session that never began (the move picker was closed without choosing). */
void ne_export_disarm(void);
/* 1 while the session is running. */
int ne_export_active(void);
/* The session's destination root while a session is open, NULL otherwise. */
const char *ne_export_target(void);
/* Retime an active session's timer after a screen/visibility change, or step and retime it when the page returns. */
void ne_export_retime(void);
void ne_export_sync(void);
int ne_export_count(void);
/* Copy row i into out; 1 when i is valid. */
int ne_export_row(int i, ne_export_row_t *out);
unsigned ne_export_fail_count(void), ne_export_warn_count(void);
/* Request cancel of the current song or of an armed session. */
void ne_export_cancel(void);
/* Release the finished session's rows. */
void ne_export_close(void);
/* Restart failed (not warning-only Cache kept) rows of a finished session; 1 when a retry started. */
int ne_export_retry(void);
/* Translation key for an export error, or NULL when there is none. */
const char *ne_export_err_key(int err);

/* Clean one destination path component into out (cap bytes with the NUL): illegal/control bytes and an
 * invalid UTF-8 sequence become '_', leading/trailing whitespace and trailing dots are removed, a leading
 * dot run becomes one '_', empty or "."/".." becomes "Unknown", and the result is cut on a character
 * boundary to cap - 1 bytes. */
void ne_export_component(const char *in, char *out, unsigned cap);
/* Build <root>/<artist>/<album>/<title>.<type> and its <title>.lrc and cover.jpg siblings; 1 on success,
 * 0 when root is not under /mnt/mmc, contains a ".." component, type is not mp3/flac/m4a, or a path does
 * not fit cap or NE_EXPORT_PATH. */
int ne_export_paths(const char *root, const char *artist, const char *album, const char *title, const char *type,
                    char *audio, char *lrc, char *cover, unsigned cap);
