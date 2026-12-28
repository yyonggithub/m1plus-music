/* Container tag writer for exported NetEase cache songs (patch/netag.c, docs/modules/neexport.md).
 *
 * Copyright (c) 2026 Xin. MIT licence (see LICENSE).
 */
#pragma once

#define NT_OK 0
#define NT_EFORMAT (-1)
#define NT_EIO (-2)
#define NT_ENOSPC (-3)
#define NT_ECANCEL (-4)

typedef struct {
    const char *src; /* 源缓存音频 */
    const char *dst; /* 目标临时文件，由本函数创建并 fsync */
    int type; /* nt_type_of() 结果 */
    const char *title, *artist, *album_artist, *album, *lyrics; /* UTF-8, NULL 省略 */
    unsigned track, disc, year; /* 0 省略 */
    const char *cover_path; /* JPEG 路径或 NULL */
} nt_job_t;

/* "mp3"->1, "flac"->2, "m4a"->3, 其它 0 (ASCII case-insensitive). */
int nt_type_of(const char *type);
/* Write the tagged container to j->dst; NT_OK or a negative error code (j->dst is removed on failure).
 * step (NULL: none) is called at each 64 KiB copied chunk with bytes copied and an estimated total; a
 * non-zero return aborts with NT_ECANCEL and removes dst. */
int nt_write_step(const nt_job_t *j, int (*step)(void *ctx, unsigned long long done, unsigned long long total),
                  void *ctx);
/* Write without a progress/cancel callback. */
int nt_write(const nt_job_t *j);
