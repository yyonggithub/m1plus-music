/* Container tag writer for exported NetEase cache songs (patch/netag.h, docs/modules/neexport.md): MP3
 * ID3v2.4 (UTF-8 text frames, USLT lyrics, APIC front cover), FLAC metadata blocks (VORBIS_COMMENT,
 * front-cover PICTURE) and M4A/MP4 iTunes metadata (udta/meta/ilst text, trkn/disk, covr).
 *
 * The layouts are the public specifications: ID3v2.4 (id3.org), FLAC and Vorbis comment (xiph.org), ISO
 * BMFF (ISO/IEC 14496-12) and iTunes metadata atoms. The writer makes the whole new file at j->dst in
 * 64 KiB chunks and leaves the source untouched; any failure removes j->dst.
 */
#include "offsets.inc"
#include "stock.h"
#include "netag.h"

#define NT_CHUNK 65536u
#define NT_ENOSPC_ERRNO 28
#define NT_EDQUOT_ERRNO 1133 /* MIPS o32 errno numbers */
#define NT_ID3_MAX 0x0fffffffu
#define NT_FLAC_MAX 0x00ffffffu

typedef struct {
    int (*step)(void *, unsigned long long, unsigned long long);
    void *ctx;
    unsigned long long done, total;
} nt_progress_t;

static unsigned nt_len(const char *s) {
    unsigned n = 0;
    while (s && s[n]) ++n;
    return n;
}

static int nt_ieq(const char *a, const char *b) {
    unsigned i = 0;
    if (!a || !b) return 0;
    while (a[i] && b[i]) {
        unsigned x = (unsigned char)a[i], y = (unsigned char)b[i];
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
        ++i;
    }
    return a[i] == b[i];
}

int nt_type_of(const char *type) {
    if (nt_ieq(type, "mp3")) return 1;
    if (nt_ieq(type, "flac")) return 2;
    if (nt_ieq(type, "m4a")) return 3;
    return 0;
}

/* The errno of the call that just failed: NT_ENOSPC when the volume is full or over quota, else NT_EIO. */
static int nt_errcode(void) {
    int e = *__errno_location();
    return e == NT_ENOSPC_ERRNO || e == NT_EDQUOT_ERRNO ? NT_ENOSPC : NT_EIO;
}

/* Skip a leading UTF-8 BOM when the text is long enough to hold one; returns the new text and its length. */
static const char *nt_lyrics(const char *s, unsigned *len) {
    unsigned n = nt_len(s);
    if (n >= 3 && (unsigned char)s[0] == 0xef && (unsigned char)s[1] == 0xbb && (unsigned char)s[2] == 0xbf) {
        s += 3;
        n -= 3;
    }
    if (len) *len = n;
    return s;
}

static int nt_write_all(int fd, const void *data, unsigned n) {
    const char *p = (const char *)data;
    unsigned at = 0;
    while (at < n) {
        int w = write(fd, p + at, n - at);
        if (w <= 0) return 0;
        at += (unsigned)w;
    }
    return 1;
}

static int nt_read_exact(int fd, long at, void *buf, unsigned n) {
    unsigned got = 0;
    int r;
    if (at < 0 || lseek(fd, at, 0) != at) return 0;
    while (got < n && (r = read(fd, (char *)buf + got, n - got)) > 0) got += (unsigned)r;
    return got == n;
}

/* The end of the ID3v2 tag at offset 0, 0 when there is none: 1 ok, 0 malformed or past the file, -1 an
 * I/O error. */
static int nt_id3_end(int fd, long size, long *end) {
    unsigned char h[10];
    long n = size < 10 ? size : 10;
    *end = 0;
    if (n <= 0) return 1;
    if (!nt_read_exact(fd, 0, h, (unsigned)n)) return -1;
    if (n < 3 || h[0] != 'I' || h[1] != 'D' || h[2] != '3') return 1;
    if (n < 10 || h[3] < 2 || h[3] > 4 || ((h[6] | h[7] | h[8] | h[9]) & 0x80)) return 0;
    unsigned long long tag =
        (unsigned long long)h[6] << 21 | (unsigned long long)h[7] << 14 | (unsigned long long)h[8] << 7 | h[9];
    unsigned long long total = 10 + tag + (h[3] == 4 && (h[5] & 0x10) ? 10 : 0);
    if (total > (unsigned long long)size) return 0;
    *end = (long)total;
    return 1;
}

static int nt_sync_at(int fd, long size, long at) {
    unsigned char b[4];
    if (size - at < 4 || !nt_read_exact(fd, at, b, 4)) return 0;
    if (b[0] != 0xff || (b[1] & 0xe0) != 0xe0) return 0;
    unsigned ver = (b[1] >> 3) & 3, layer = (b[1] >> 1) & 3, br = b[2] >> 4, sr = (b[2] >> 2) & 3;
    return ver != 1 && layer != 0 && br != 0xf && sr != 3;
}

/* The first MPEG frame sync at or after *at: 1 found, 0 none, -1 read error. */
static int nt_mp3_sync(int fd, long size, long *at) {
    unsigned char buf[4096];
    long p = *at;
    while (p < size) {
        if (size - p < 4) return 0;
        long want = size - p;
        if (want > (long)sizeof buf) want = (long)sizeof buf;
        if (!nt_read_exact(fd, p, buf, (unsigned)want)) return -1;
        for (long i = 0; i + 1 < want; ++i)
            if (buf[i] == 0xff && (buf[i + 1] & 0xe0) == 0xe0 && nt_sync_at(fd, size, p + i)) {
                *at = p + i;
                return 1;
            }
        if (want < (long)sizeof buf) return 0;
        p += want - 1; /* (a frame header pair across the chunk boundary) */
    }
    return 0;
}

static int nt_add(unsigned long long *total, unsigned long long v) {
    if (v > NT_ID3_MAX - *total) return 0;
    *total += v;
    return 1;
}

static int nt_fadd(unsigned long long *total, unsigned long long v) {
    if (v > NT_FLAC_MAX - *total) return 0;
    *total += v;
    return 1;
}

static unsigned nt_be24(const unsigned char *p) { return (unsigned)p[0] << 16 | (unsigned)p[1] << 8 | p[2]; }

static void nt_put_le32(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void nt_put_be32(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static int nt_add_text(unsigned long long *total, const char *s) {
    unsigned n = nt_len(s);
    return !n || nt_add(total, 11ull + n);
}

static void nt_syncsafe(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)((v >> 21) & 0x7f);
    p[1] = (unsigned char)((v >> 14) & 0x7f);
    p[2] = (unsigned char)((v >> 7) & 0x7f);
    p[3] = (unsigned char)(v & 0x7f);
}

static int nt_frame_head(int fd, const char *id, unsigned body) {
    unsigned char h[10];
    h[0] = (unsigned char)id[0];
    h[1] = (unsigned char)id[1];
    h[2] = (unsigned char)id[2];
    h[3] = (unsigned char)id[3];
    nt_syncsafe(h + 4, body);
    h[8] = 0;
    h[9] = 0;
    return nt_write_all(fd, h, 10);
}

static int nt_text_frame(int fd, const char *id, const char *text) {
    unsigned n = nt_len(text);
    unsigned char enc = 3; /* UTF-8 */
    return nt_frame_head(fd, id, 1 + n) && nt_write_all(fd, &enc, 1) && (!n || nt_write_all(fd, text, n));
}

static int nt_uslt_frame(int fd, const char *lyrics, unsigned n) {
    static const unsigned char pre[5] = {3, 'e', 'n', 'g', 0};
    return nt_frame_head(fd, "USLT", 5 + n) && nt_write_all(fd, pre, 5) && (!n || nt_write_all(fd, lyrics, n));
}

static int nt_apic_head(int fd, long cover_size) {
    static const unsigned char pre[14] = {0, 'i', 'm', 'a', 'g', 'e', '/', 'j', 'p', 'e', 'g', 0, 3, 0};
    return nt_frame_head(fd, "APIC", (unsigned)(14 + cover_size)) && nt_write_all(fd, pre, 14);
}

/* Copy left bytes in 64 KiB chunks; returns 0 ok, 1 cancelled by the step callback, -1 I/O failure. */
static int nt_copy_fd(int from, int to, long left, unsigned char *buf, nt_progress_t *p) {
    while (left > 0) {
        unsigned want = left > (long)NT_CHUNK ? NT_CHUNK : (unsigned)left;
        int r = read(from, buf, want);
        if (r <= 0) return -1;
        if (!nt_write_all(to, buf, (unsigned)r)) return -1;
        left -= r;
        if (p) {
            p->done += (unsigned long long)r;
            if (p->step && p->step(p->ctx, p->done, p->total)) return 1;
        }
    }
    return 0;
}

static int nt_copy_status(int cr) { return cr > 0 ? NT_ECANCEL : nt_errcode(); }

static unsigned nt_dec(unsigned v, char *out) {
    char tmp[12];
    unsigned n = 0;
    if (!v) {
        out[0] = '0';
        return 1;
    }
    while (v) {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    for (unsigned i = 0; i < n; ++i) out[i] = tmp[n - 1 - i];
    return n;
}

/* value/0, the total unknown, NUL terminated. */
static void nt_pair(unsigned v, char *out) {
    unsigned n = nt_dec(v, out);
    out[n++] = '/';
    out[n++] = '0';
    out[n] = 0;
}

/* The first FLAC stream marker at or after *at: 1 found, 0 none, -1 read error. */
static int nt_flac_sync(int fd, long size, long *at) {
    unsigned char buf[4096];
    long p = *at;
    while (p < size) {
        if (size - p < 4) return 0;
        long want = size - p;
        if (want > (long)sizeof buf) want = (long)sizeof buf;
        if (!nt_read_exact(fd, p, buf, (unsigned)want)) return -1;
        for (long i = 0; i + 3 < want; ++i)
            if (buf[i] == 'f' && buf[i + 1] == 'L' && buf[i + 2] == 'a' && buf[i + 3] == 'C') {
                *at = p + i;
                return 1;
            }
        if (want < (long)sizeof buf) return 0;
        p += want - 3; /* (a marker across the chunk boundary) */
    }
    return 0;
}

/* The first audio byte after the metadata blocks following the fLaC marker: 1 ok, 0 malformed, -1 read error. */
static int nt_flac_meta_end(int fd, long at, long size, long *end) {
    long p = at;
    int first = 1;
    for (;;) {
        unsigned char h[4];
        if (p > size || size - p < 4) return 0;
        if (!nt_read_exact(fd, p, h, 4)) return -1;
        unsigned len = nt_be24(h + 1), type = h[0] & 0x7f;
        if (type == 127 || (first && (type != 0 || len != 34))) return 0;
        first = 0;
        p += 4;
        if ((unsigned long)len > (unsigned long)(size - p)) return 0;
        p += (long)len;
        if (h[0] & 0x80) {
            *end = p;
            return 1;
        }
    }
}

static int nt_flac_head(int fd, unsigned type, unsigned len, int last) {
    unsigned char h[4];
    h[0] = (unsigned char)((last ? 0x80 : 0) | (type & 0x7f));
    h[1] = (unsigned char)(len >> 16);
    h[2] = (unsigned char)(len >> 8);
    h[3] = (unsigned char)len;
    return nt_write_all(fd, h, 4);
}

static int nt_flac_copy_meta(int sfd, int dfd, long at, long end, unsigned char *buf, nt_progress_t *p) {
    long pos = at;
    while (pos < end) {
        unsigned char h[4];
        if (!nt_read_exact(sfd, pos, h, 4)) return -1;
        unsigned len = nt_be24(h + 1), type = h[0] & 0x7f;
        long data = pos + 4;
        if (type != 4 && type != 6) {
            if (!nt_flac_head(dfd, type, len, 0)) return -1;
            if (len) {
                if (lseek(sfd, data, 0) != data) return -1;
                int cr = nt_copy_fd(sfd, dfd, len, buf, p);
                if (cr) return cr;
            }
        }
        pos = data + (long)len;
    }
    return 0;
}

static int nt_vc_add(unsigned long long *total, const char *key, unsigned len, unsigned *count) {
    if (!len) return 1;
    ++*count;
    return nt_fadd(total, 4ull + nt_len(key) + 1 + len);
}

static int nt_vc_put(int fd, const char *key, const char *val, unsigned len) {
    if (!len) return 1;
    unsigned klen = nt_len(key);
    unsigned char h[4];
    nt_put_le32(h, klen + 1 + len);
    return nt_write_all(fd, h, 4) && nt_write_all(fd, key, klen) && nt_write_all(fd, "=", 1) &&
           nt_write_all(fd, val, len);
}

/* FLAC PICTURE payload: front cover (3), MIME image/jpeg, empty description, unknown dimensions, 24-bit depth. */
static int nt_pic_head(int fd, long cover_size) {
    static const char mime[] = "image/jpeg";
    unsigned char p[42];
    nt_put_be32(p, 3);
    nt_put_be32(p + 4, 10);
    for (unsigned i = 0; i < 10; ++i) p[8 + i] = (unsigned char)mime[i];
    nt_put_be32(p + 18, 0);
    nt_put_be32(p + 22, 0);
    nt_put_be32(p + 26, 0);
    nt_put_be32(p + 30, 24);
    nt_put_be32(p + 34, 0);
    nt_put_be32(p + 38, (unsigned)cover_size);
    return nt_write_all(fd, p, 42);
}

static int nt_write_flac(const nt_job_t *j, nt_progress_t *p) {
    int ret = NT_OK, sfd = -1, dfd = -1, cfd = -1;
    unsigned char *buf = (unsigned char *)0;
    long ssize = 0, meta_at = 0, meta_end = 0, csize = 0;
    const char *lyrics = j->lyrics;
    const char *vendor = "m1plus";
    unsigned lyr_len = 0, vlen = nt_len(vendor), ncom = 0;
    char trk[12], dsc[12], yr[12];
    unsigned trk_len = 0, dsc_len = 0, yr_len = 0;
    unsigned long long vc = 0;

    if (j->track) trk_len = nt_dec(j->track, trk);
    if (j->disc) dsc_len = nt_dec(j->disc, dsc);
    if (j->year) yr_len = nt_dec(j->year, yr);
    if (lyrics) lyrics = nt_lyrics(lyrics, &lyr_len);

    sfd = open(j->src, O_RDONLY, 0);
    if (sfd < 0) {
        ret = nt_errcode();
        goto done;
    }
    ssize = lseek(sfd, 0, 2);
    if (ssize < 0) {
        ret = nt_errcode();
        goto done;
    }
    long id3_end = 0;
    int id3_rc = nt_id3_end(sfd, ssize, &id3_end);
    if (id3_rc < 0) {
        ret = nt_errcode();
        goto done;
    }
    if (!id3_rc) {
        ret = NT_EFORMAT;
        goto done;
    }
    long stream_at = id3_end;
    if (id3_end > 0) {
        int sync_rc = nt_flac_sync(sfd, ssize, &stream_at);
        if (sync_rc < 0) {
            ret = nt_errcode();
            goto done;
        }
        if (!sync_rc) {
            ret = NT_EFORMAT;
            goto done;
        }
    }
    if (ssize < stream_at + 4) {
        ret = NT_EFORMAT;
        goto done;
    }
    unsigned char magic[4];
    if (!nt_read_exact(sfd, stream_at, magic, 4)) {
        ret = nt_errcode();
        goto done;
    }
    if (magic[0] != 'f' || magic[1] != 'L' || magic[2] != 'a' || magic[3] != 'C') {
        ret = NT_EFORMAT;
        goto done;
    }
    meta_at = stream_at + 4;
    int meta_rc = nt_flac_meta_end(sfd, meta_at, ssize, &meta_end);
    if (meta_rc < 0) {
        ret = nt_errcode();
        goto done;
    }
    if (!meta_rc) {
        ret = NT_EFORMAT;
        goto done;
    }

    if (j->cover_path && j->cover_path[0]) {
        cfd = open(j->cover_path, O_RDONLY, 0);
        if (cfd < 0) {
            ret = nt_errcode();
            goto done;
        }
        csize = lseek(cfd, 0, 2);
        if (csize <= 0 || lseek(cfd, 0, 0) != 0) {
            ret = csize < 0 ? nt_errcode() : NT_EIO;
            goto done;
        }
        if (csize > (long)(NT_FLAC_MAX - 42u)) {
            ret = NT_EFORMAT;
            goto done;
        }
    }

    if (!nt_fadd(&vc, 4ull + vlen) || !nt_fadd(&vc, 4) || !nt_vc_add(&vc, "TITLE", nt_len(j->title), &ncom) ||
        !nt_vc_add(&vc, "ARTIST", nt_len(j->artist), &ncom) || !nt_vc_add(&vc, "ALBUM", nt_len(j->album), &ncom) ||
        !nt_vc_add(&vc, "ALBUMARTIST", nt_len(j->album_artist), &ncom) ||
        !nt_vc_add(&vc, "TRACKNUMBER", trk_len, &ncom) || !nt_vc_add(&vc, "DISCNUMBER", dsc_len, &ncom) ||
        !nt_vc_add(&vc, "DATE", yr_len, &ncom) || !nt_vc_add(&vc, "LYRICS", lyr_len, &ncom)) {
        ret = NT_EFORMAT;
        goto done;
    }

    buf = (unsigned char *)calloc(NT_CHUNK, 1);
    if (!buf) {
        ret = NT_EIO;
        goto done;
    }
    dfd = open(j->dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (dfd < 0) {
        ret = nt_errcode();
        goto done;
    }
    p->total = (unsigned long long)ssize + (csize > 0 ? (unsigned long long)csize : 0ull) + vc + 100ull;

    unsigned char b4[4];
    if (!nt_write_all(dfd, "fLaC", 4)) {
        ret = nt_errcode();
        goto done;
    }
    {
        int cr = nt_flac_copy_meta(sfd, dfd, meta_at, meta_end, buf, p);
        if (cr) {
            ret = nt_copy_status(cr);
            goto done;
        }
    }
    if (!nt_flac_head(dfd, 4, (unsigned)vc, cfd < 0)) {
        ret = nt_errcode();
        goto done;
    }
    nt_put_le32(b4, vlen);
    if (!nt_write_all(dfd, b4, 4) || !nt_write_all(dfd, vendor, vlen)) {
        ret = nt_errcode();
        goto done;
    }
    nt_put_le32(b4, ncom);
    if (!nt_write_all(dfd, b4, 4) || !nt_vc_put(dfd, "TITLE", j->title, nt_len(j->title)) ||
        !nt_vc_put(dfd, "ARTIST", j->artist, nt_len(j->artist)) ||
        !nt_vc_put(dfd, "ALBUM", j->album, nt_len(j->album)) ||
        !nt_vc_put(dfd, "ALBUMARTIST", j->album_artist, nt_len(j->album_artist)) ||
        !nt_vc_put(dfd, "TRACKNUMBER", trk, trk_len) || !nt_vc_put(dfd, "DISCNUMBER", dsc, dsc_len) ||
        !nt_vc_put(dfd, "DATE", yr, yr_len) || !nt_vc_put(dfd, "LYRICS", lyrics, lyr_len)) {
        ret = nt_errcode();
        goto done;
    }
    if (cfd >= 0) {
        if (!nt_flac_head(dfd, 6, (unsigned)(42 + csize), 1) || !nt_pic_head(dfd, csize)) {
            ret = nt_errcode();
            goto done;
        }
        int cr = nt_copy_fd(cfd, dfd, csize, buf, p);
        if (cr) {
            ret = nt_copy_status(cr);
            goto done;
        }
    }
    if (meta_end < ssize) {
        if (lseek(sfd, meta_end, 0) != meta_end) {
            ret = nt_errcode();
            goto done;
        }
        int cr = nt_copy_fd(sfd, dfd, ssize - meta_end, buf, p);
        if (cr) {
            ret = nt_copy_status(cr);
            goto done;
        }
    }
    if (fsync(dfd) != 0) {
        ret = nt_errcode();
        goto done;
    }
    if (close(dfd) != 0) {
        dfd = -1;
        ret = nt_errcode();
        goto done;
    }
    dfd = -1;

done:
    if (buf) free(buf);
    if (cfd >= 0) close(cfd);
    if (sfd >= 0) close(sfd);
    if (dfd >= 0) close(dfd);
    if (ret != NT_OK) unlink(j->dst);
    return ret;
}

static unsigned nt_be32(const unsigned char *p) {
    return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

static unsigned long long nt_get_be64(const unsigned char *p) {
    unsigned long long v = 0;
    for (unsigned i = 0; i < 8; ++i) v = v << 8 | p[i];
    return v;
}

static void nt_put_be64(unsigned char *p, unsigned long long v) {
    for (int i = 7; i >= 0; --i) {
        p[i] = (unsigned char)v;
        v >>= 8;
    }
}

static int nt_box_is(const unsigned char *type, const char *name) {
    for (unsigned i = 0; i < 4; ++i)
        if (type[i] != (unsigned char)name[i]) return 0;
    return 1;
}

typedef struct {
    unsigned char type[4];
    long off, size;
    unsigned hdr;
} nt_box_t;

/* The box header at offset at in an fd: 1 ok, 0 malformed, -1 read error. */
static int nt_mp4_box_file(int fd, long limit, long at, nt_box_t *b) {
    unsigned char h[16];
    if (at < 0 || at > limit || limit - at < 8) return 0;
    if (!nt_read_exact(fd, at, h, 8)) return -1;
    unsigned long long size = nt_be32(h);
    unsigned hdr = 8;
    if (size == 1) {
        if (limit - at < 16) return 0;
        if (!nt_read_exact(fd, at + 8, h + 8, 8)) return -1;
        size = nt_get_be64(h + 8);
        hdr = 16;
    } else if (size == 0) {
        size = (unsigned long long)(limit - at);
    }
    if (size < hdr || size > (unsigned long long)(limit - at)) return 0;
    for (unsigned i = 0; i < 4; ++i) b->type[i] = h[4 + i];
    b->off = at;
    b->size = (long)size;
    b->hdr = hdr;
    return 1;
}

/* The box header at offset at in a memory buffer ending at limit: 1 ok, 0 malformed. */
static int nt_mp4_box_mem(const unsigned char *buf, long limit, long at, nt_box_t *b) {
    if (at < 0 || at > limit || limit - at < 8) return 0;
    unsigned long long size = nt_be32(buf + at);
    unsigned hdr = 8;
    if (size == 1) {
        if (limit - at < 16) return 0;
        size = nt_get_be64(buf + at + 8);
        hdr = 16;
    } else if (size == 0) {
        size = (unsigned long long)(limit - at);
    }
    if (size < hdr || size > (unsigned long long)(limit - at)) return 0;
    for (unsigned i = 0; i < 4; ++i) b->type[i] = buf[at + 4 + i];
    b->off = at;
    b->size = (long)size;
    b->hdr = hdr;
    return 1;
}

static int nt_mp4_container(const unsigned char *t) {
    return nt_box_is(t, "moov") || nt_box_is(t, "trak") || nt_box_is(t, "mdia") || nt_box_is(t, "minf") ||
           nt_box_is(t, "stbl") || nt_box_is(t, "edts") || nt_box_is(t, "dinf") || nt_box_is(t, "mvex") ||
           nt_box_is(t, "udta");
}

/* Shift every stco/co64 offset in the moov buffer by delta: 1 ok, 0 malformed. */
static int nt_mp4_patch(unsigned char *buf, long at, long end, long long delta, unsigned depth) {
    if (depth > 16) return 0;
    long p = at;
    while (p < end) {
        nt_box_t b;
        if (!nt_mp4_box_mem(buf, end, p, &b)) return 0;
        unsigned char *body = buf + b.off + (long)b.hdr;
        long blen = b.size - (long)b.hdr;
        if (nt_box_is(b.type, "stco") || nt_box_is(b.type, "co64")) {
            int wide = nt_box_is(b.type, "co64");
            if (blen < 8) return 0;
            unsigned count = nt_be32(body + 4);
            unsigned long long ent = wide ? 8ull : 4ull;
            if (8ull + ent * count > (unsigned long long)blen) return 0;
            for (unsigned i = 0; i < count; ++i) {
                unsigned char *e = body + 8 + (long)((unsigned long long)i * ent);
                if (!wide) {
                    unsigned long long old = nt_be32(e);
                    long long nv = (long long)old + delta;
                    if (nv < 0 || nv > 0xffffffffLL) return 0;
                    nt_put_be32(e, (unsigned)nv);
                } else {
                    unsigned long long old = nt_get_be64(e);
                    if (delta >= 0) {
                        if (old > 0xffffffffffffffffULL - (unsigned long long)delta) return 0;
                        old += (unsigned long long)delta;
                    } else {
                        unsigned long long d = (unsigned long long)(-delta);
                        if (old < d) return 0;
                        old -= d;
                    }
                    nt_put_be64(e, old);
                }
            }
        } else if (nt_mp4_container(b.type)) {
            if (!nt_mp4_patch(buf, b.off + (long)b.hdr, b.off + b.size, delta, depth + 1)) return 0;
        } else if (nt_box_is(b.type, "meta")) {
            if (blen < 4) return 0;
            if (!nt_mp4_patch(buf, b.off + (long)b.hdr + 4, b.off + b.size, delta, depth + 1)) return 0;
        }
        p = b.off + b.size;
    }
    return 1;
}

static int nt_mp4_head(int fd, const char *type, unsigned long long payload, int large_ok) {
    unsigned char h[16];
    unsigned hlen = 8;
    if (payload > 0xfffffffffffffff7ULL) return 0;
    if (payload + 8 > 0xffffffffULL) {
        if (!large_ok) return 0;
        nt_put_be32(h, 1);
        for (unsigned i = 0; i < 4; ++i) h[4 + i] = (unsigned char)type[i];
        nt_put_be64(h + 8, payload + 16);
        hlen = 16;
    } else {
        nt_put_be32(h, (unsigned)(payload + 8));
        for (unsigned i = 0; i < 4; ++i) h[4 + i] = (unsigned char)type[i];
    }
    return nt_write_all(fd, h, hlen);
}

static int nt_mp4_data(int fd, unsigned kind, unsigned long long len) {
    unsigned char h[16];
    if (len > 0xffffffffULL - 16) return 0;
    nt_put_be32(h, (unsigned)(16 + len));
    h[4] = 'd';
    h[5] = 'a';
    h[6] = 't';
    h[7] = 'a';
    nt_put_be32(h + 8, kind);
    for (unsigned i = 0; i < 4; ++i) h[12 + i] = 0;
    return nt_write_all(fd, h, 16);
}

static int nt_mp4_text(int fd, const char *atom, const char *val, unsigned len) {
    if (!len) return 1;
    return nt_mp4_head(fd, atom, 16ull + len, 0) && nt_mp4_data(fd, 1, len) && nt_write_all(fd, val, len);
}

static int nt_mp4_pair(int fd, const char *atom, unsigned v) {
    unsigned char p[6] = {0, 0, (unsigned char)(v >> 8), (unsigned char)v, 0, 0};
    return nt_mp4_head(fd, atom, 22, 0) && nt_mp4_data(fd, 0, 6) && nt_write_all(fd, p, 6);
}

static const char nt_m4a_nam[4] = {(char)0xa9, 'n', 'a', 'm'};
static const char nt_m4a_art[4] = {(char)0xa9, 'A', 'R', 'T'};
static const char nt_m4a_aart[4] = {'a', 'A', 'R', 'T'};
static const char nt_m4a_alb[4] = {(char)0xa9, 'a', 'l', 'b'};
static const char nt_m4a_day[4] = {(char)0xa9, 'd', 'a', 'y'};
static const char nt_m4a_lyr[4] = {(char)0xa9, 'l', 'y', 'r'};

static int nt_write_m4a(const nt_job_t *j, nt_progress_t *p) {
    int ret = NT_OK, sfd = -1, dfd = -1, cfd = -1;
    unsigned char *buf = (unsigned char *)0, *mbuf = (unsigned char *)0;
    long ssize = 0, csize = 0, moov_at = -1, mdat_at = -1, moov_size = 0;
    unsigned moov_hdr = 0;
    const char *lyrics = j->lyrics;
    unsigned lyr_len = 0, yr_len = 0;
    char yr[12];

    if (j->year) yr_len = nt_dec(j->year, yr);
    if (lyrics) lyrics = nt_lyrics(lyrics, &lyr_len);

    sfd = open(j->src, O_RDONLY, 0);
    if (sfd < 0) {
        ret = nt_errcode();
        goto done;
    }
    ssize = lseek(sfd, 0, 2);
    if (ssize < 0) {
        ret = nt_errcode();
        goto done;
    }

    int has_ftyp = 0, moovs = 0, mdats = 0;
    long scan = 0;
    while (scan < ssize) {
        nt_box_t b;
        int rc = nt_mp4_box_file(sfd, ssize, scan, &b);
        if (rc < 0) {
            ret = nt_errcode();
            goto done;
        }
        if (!rc) {
            ret = NT_EFORMAT;
            goto done;
        }
        if (nt_box_is(b.type, "ftyp")) {
            has_ftyp = 1;
        } else if (nt_box_is(b.type, "moov")) {
            if (++moovs > 1) {
                ret = NT_EFORMAT;
                goto done;
            }
            moov_at = b.off;
            moov_size = b.size;
            moov_hdr = b.hdr;
        } else if (nt_box_is(b.type, "mdat")) {
            if (!mdats) mdat_at = b.off;
            ++mdats;
        }
        scan = b.off + b.size;
    }
    if (!has_ftyp || moovs != 1 || mdats != 1) {
        ret = NT_EFORMAT;
        goto done;
    }

    mbuf = (unsigned char *)calloc((unsigned)moov_size, 1);
    if (!mbuf) {
        ret = NT_EIO;
        goto done;
    }
    if (!nt_read_exact(sfd, moov_at, mbuf, (unsigned)moov_size)) {
        ret = nt_errcode();
        goto done;
    }

    if (j->cover_path && j->cover_path[0]) {
        cfd = open(j->cover_path, O_RDONLY, 0);
        if (cfd < 0) {
            ret = nt_errcode();
            goto done;
        }
        csize = lseek(cfd, 0, 2);
        if (csize <= 0 || lseek(cfd, 0, 0) != 0) {
            ret = csize < 0 ? nt_errcode() : NT_EIO;
            goto done;
        }
    }
    unsigned tlen = nt_len(j->title), arlen = nt_len(j->artist), aalen = nt_len(j->album_artist);
    unsigned ablen = nt_len(j->album);
    unsigned long long entries = 0;
    if (tlen) entries += 24ull + tlen;
    if (arlen) entries += 24ull + arlen;
    if (aalen) entries += 24ull + aalen;
    if (ablen) entries += 24ull + ablen;
    if (lyr_len) entries += 24ull + lyr_len;
    if (yr_len) entries += 24ull + yr_len;
    if (j->track) entries += 30;
    if (j->disc) entries += 30;
    if (cfd >= 0) entries += 24ull + (unsigned long long)csize;
    unsigned long long ilst_total = 8ull + entries;
    unsigned long long meta_total = 8ull + 4ull + 33ull + ilst_total;
    unsigned long long udta_total = 8ull + meta_total;
    if (udta_total > 0xffffffffULL) {
        ret = NT_EFORMAT;
        goto done;
    }

    long kept = 0;
    long q = (long)moov_hdr;
    while (q < moov_size) {
        nt_box_t b;
        if (!nt_mp4_box_mem(mbuf, moov_size, q, &b)) {
            ret = NT_EFORMAT;
            goto done;
        }
        if (!nt_box_is(b.type, "udta") && !nt_box_is(b.type, "meta")) kept += b.size;
        q = b.off + b.size;
    }
    unsigned long long new_payload = (unsigned long long)kept + udta_total;
    unsigned long long mtotal = (new_payload + 8 <= 0xffffffffULL ? 8ull : 16ull) + new_payload;
    long long delta = moov_at < mdat_at ? (long long)mtotal - (long long)moov_size : 0;
    if (!nt_mp4_patch(mbuf, (long)moov_hdr, moov_size, delta, 0)) {
        ret = NT_EFORMAT;
        goto done;
    }

    buf = (unsigned char *)calloc(NT_CHUNK, 1);
    if (!buf) {
        ret = NT_EIO;
        goto done;
    }
    dfd = open(j->dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (dfd < 0) {
        ret = nt_errcode();
        goto done;
    }
    p->total = (unsigned long long)(ssize - moov_size) + mtotal;
    long pos = 0;
    while (pos < ssize) {
        nt_box_t b;
        int rc = nt_mp4_box_file(sfd, ssize, pos, &b);
        if (rc <= 0) {
            ret = rc < 0 ? nt_errcode() : NT_EFORMAT;
            goto done;
        }
        if (b.off == moov_at) {
            if (!nt_mp4_head(dfd, "moov", new_payload, 1)) {
                ret = nt_errcode();
                goto done;
            }
            long r = (long)moov_hdr;
            while (r < moov_size) {
                nt_box_t c;
                if (!nt_mp4_box_mem(mbuf, moov_size, r, &c)) {
                    ret = NT_EFORMAT;
                    goto done;
                }
                if (!nt_box_is(c.type, "udta") && !nt_box_is(c.type, "meta")) {
                    if (!nt_write_all(dfd, mbuf + c.off, (unsigned)c.size)) {
                        ret = nt_errcode();
                        goto done;
                    }
                }
                r = c.off + c.size;
            }
            static const unsigned char z4[4] = {0, 0, 0, 0};
            static const unsigned char hdlr[25] = {0,   0,   0,   0, 0, 0, 0, 0, 'm', 'd', 'i', 'r', 'a',
                                                   'p', 'p', 'l', 0, 0, 0, 0, 0, 0,   0,   0,   0};
            if (!nt_mp4_head(dfd, "udta", meta_total, 0) || !nt_mp4_head(dfd, "meta", 4ull + 33ull + ilst_total, 0) ||
                !nt_write_all(dfd, z4, 4) || !nt_mp4_head(dfd, "hdlr", 25, 0) || !nt_write_all(dfd, hdlr, 25) ||
                !nt_mp4_head(dfd, "ilst", entries, 0)) {
                ret = nt_errcode();
                goto done;
            }
            if ((tlen && !nt_mp4_text(dfd, nt_m4a_nam, j->title, tlen)) ||
                (arlen && !nt_mp4_text(dfd, nt_m4a_art, j->artist, arlen)) ||
                (aalen && !nt_mp4_text(dfd, nt_m4a_aart, j->album_artist, aalen)) ||
                (ablen && !nt_mp4_text(dfd, nt_m4a_alb, j->album, ablen)) ||
                (lyr_len && !nt_mp4_text(dfd, nt_m4a_lyr, lyrics, lyr_len)) ||
                (yr_len && !nt_mp4_text(dfd, nt_m4a_day, yr, yr_len)) ||
                (j->track && !nt_mp4_pair(dfd, "trkn", j->track)) || (j->disc && !nt_mp4_pair(dfd, "disk", j->disc))) {
                ret = nt_errcode();
                goto done;
            }
            if (cfd >= 0) {
                if (!nt_mp4_head(dfd, "covr", 16ull + (unsigned long long)csize, 0) ||
                    !nt_mp4_data(dfd, 13, (unsigned long long)csize)) {
                    ret = nt_errcode();
                    goto done;
                }
                int cr = nt_copy_fd(cfd, dfd, csize, buf, p);
                if (cr) {
                    ret = nt_copy_status(cr);
                    goto done;
                }
            }
        } else {
            if (lseek(sfd, b.off, 0) != b.off) {
                ret = nt_errcode();
                goto done;
            }
            int cr = nt_copy_fd(sfd, dfd, b.size, buf, p);
            if (cr) {
                ret = nt_copy_status(cr);
                goto done;
            }
        }
        pos = b.off + b.size;
    }
    if (fsync(dfd) != 0) {
        ret = nt_errcode();
        goto done;
    }
    if (close(dfd) != 0) {
        dfd = -1;
        ret = nt_errcode();
        goto done;
    }
    dfd = -1;

done:
    if (buf) free(buf);
    if (mbuf) free(mbuf);
    if (cfd >= 0) close(cfd);
    if (sfd >= 0) close(sfd);
    if (dfd >= 0) close(dfd);
    if (ret != NT_OK) unlink(j->dst);
    return ret;
}

static int nt_write_mp3(const nt_job_t *j, nt_progress_t *p) {
    int ret = NT_OK, sfd = -1, dfd = -1, cfd = -1;
    unsigned char *buf = (unsigned char *)0;
    long ssize = 0, audio_at = 0, csize = 0;
    const char *lyrics = j->lyrics;
    unsigned lyr_len = 0;
    char trk[24], dsc[24], yr[16];
    int has_trk = j->track != 0, has_dsc = j->disc != 0, has_yr = j->year != 0;

    if (has_trk) nt_pair(j->track, trk);
    if (has_dsc) nt_pair(j->disc, dsc);
    if (has_yr) yr[nt_dec(j->year, yr)] = 0;
    if (lyrics) lyrics = nt_lyrics(lyrics, &lyr_len);

    sfd = open(j->src, O_RDONLY, 0);
    if (sfd < 0) {
        ret = nt_errcode();
        goto done;
    }
    ssize = lseek(sfd, 0, 2);
    if (ssize < 0) {
        ret = nt_errcode();
        goto done;
    }
    long id3_end = 0;
    int id3_rc = nt_id3_end(sfd, ssize, &id3_end);
    if (id3_rc < 0) {
        ret = nt_errcode();
        goto done;
    }
    if (!id3_rc) {
        ret = NT_EFORMAT;
        goto done;
    }
    if (id3_end > 0) {
        audio_at = id3_end;
        int sync_rc = nt_mp3_sync(sfd, ssize, &audio_at);
        if (sync_rc < 0) {
            ret = nt_errcode();
            goto done;
        }
        if (!sync_rc) {
            ret = NT_EFORMAT;
            goto done;
        }
    } else if (!nt_sync_at(sfd, ssize, 0)) {
        ret = NT_EFORMAT;
        goto done;
    }

    if (j->cover_path && j->cover_path[0]) {
        cfd = open(j->cover_path, O_RDONLY, 0);
        if (cfd < 0) {
            ret = nt_errcode();
            goto done;
        }
        csize = lseek(cfd, 0, 2);
        if (csize <= 0 || lseek(cfd, 0, 0) != 0) {
            ret = csize < 0 ? nt_errcode() : NT_EIO;
            goto done;
        }
    }

    unsigned long long tag = 0;
    if (!nt_add_text(&tag, j->title) || !nt_add_text(&tag, j->artist) || !nt_add_text(&tag, j->album_artist) ||
        !nt_add_text(&tag, j->album) || (has_trk && !nt_add(&tag, 11ull + nt_len(trk))) ||
        (has_dsc && !nt_add(&tag, 11ull + nt_len(dsc))) || (has_yr && !nt_add(&tag, 11ull + nt_len(yr))) ||
        (lyr_len && !nt_add(&tag, 15ull + lyr_len)) || (cfd >= 0 && !nt_add(&tag, 24ull + (unsigned long long)csize))) {
        ret = NT_EFORMAT;
        goto done;
    }

    buf = (unsigned char *)calloc(NT_CHUNK, 1);
    if (!buf) {
        ret = NT_EIO;
        goto done;
    }
    dfd = open(j->dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (dfd < 0) {
        ret = nt_errcode();
        goto done;
    }
    p->total = 10ull + tag + (audio_at < ssize ? (unsigned long long)(ssize - audio_at) : 0ull);

    unsigned char th[10] = {'I', 'D', '3', 4, 0, 0, 0, 0, 0, 0};
    nt_syncsafe(th + 6, (unsigned)tag);
    if (!nt_write_all(dfd, th, 10)) {
        ret = nt_errcode();
        goto done;
    }
    if ((j->title && j->title[0] && !nt_text_frame(dfd, "TIT2", j->title)) ||
        (j->artist && j->artist[0] && !nt_text_frame(dfd, "TPE1", j->artist)) ||
        (j->album_artist && j->album_artist[0] && !nt_text_frame(dfd, "TPE2", j->album_artist)) ||
        (j->album && j->album[0] && !nt_text_frame(dfd, "TALB", j->album)) ||
        (has_trk && !nt_text_frame(dfd, "TRCK", trk)) || (has_dsc && !nt_text_frame(dfd, "TPOS", dsc)) ||
        (has_yr && !nt_text_frame(dfd, "TDRC", yr)) || (lyr_len && !nt_uslt_frame(dfd, lyrics, lyr_len))) {
        ret = nt_errcode();
        goto done;
    }
    if (cfd >= 0) {
        if (!nt_apic_head(dfd, csize)) {
            ret = nt_errcode();
            goto done;
        }
        int cr = nt_copy_fd(cfd, dfd, csize, buf, p);
        if (cr) {
            ret = nt_copy_status(cr);
            goto done;
        }
    }
    if (audio_at < ssize) {
        if (lseek(sfd, audio_at, 0) != audio_at) {
            ret = nt_errcode();
            goto done;
        }
        int cr = nt_copy_fd(sfd, dfd, ssize - audio_at, buf, p);
        if (cr) {
            ret = nt_copy_status(cr);
            goto done;
        }
    }
    if (fsync(dfd) != 0) {
        ret = nt_errcode();
        goto done;
    }
    if (close(dfd) != 0) {
        dfd = -1;
        ret = nt_errcode();
        goto done;
    }
    dfd = -1;

done:
    if (buf) free(buf);
    if (cfd >= 0) close(cfd);
    if (sfd >= 0) close(sfd);
    if (dfd >= 0) close(dfd);
    if (ret != NT_OK) unlink(j->dst);
    return ret;
}

int nt_write_step(const nt_job_t *j, int (*step)(void *ctx, unsigned long long done, unsigned long long total),
                  void *ctx) {
    if (!j || !j->src || !j->dst) return NT_EFORMAT;
    nt_progress_t p;
    memset(&p, 0, sizeof p);
    p.step = step;
    p.ctx = ctx;
    if (j->type == 1) return nt_write_mp3(j, &p);
    if (j->type == 2) return nt_write_flac(j, &p);
    if (j->type == 3) return nt_write_m4a(j, &p);
    return NT_EFORMAT;
}

int nt_write(const nt_job_t *j) {
    return nt_write_step(j, (int (*)(void *, unsigned long long, unsigned long long))0, (void *)0);
}
