/* NetEase cache export session (patch/neexport.c; docs/modules/neexport.md). */
#pragma once

#define NE_EXPORT_PATH 512
#define NE_EXPORT_NAME 192

/* Start the export session into target; 0 on success. */
int ne_export_begin(const char *target);
/* Cancel an armed session that never began (the move picker was closed without choosing). */
void ne_export_disarm(void);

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
