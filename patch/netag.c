/* Container tag writer for exported NetEase cache songs (patch/netag.h, docs/modules/neexport.md): MP3
 * ID3v2.4 (UTF-8 text frames, USLT lyrics, APIC front cover) and FLAC metadata blocks (VORBIS_COMMENT,
 * front-cover PICTURE).
 *
 * The layouts are the public specifications: ID3v2.4 (id3.org), FLAC and Vorbis comment (xiph.org). The
 * writer makes the whole new file at j->dst in 64 KiB chunks and leaves the source untouched; any failure
 * removes j->dst.
 */
#include "offsets.inc"
#include "stock.h"
#include "netag.h"

#define NT_CHUNK 65536u
#define NT_ENOSPC_ERRNO 28
#define NT_ID3_MAX 0x0fffffffu
#define NT_FLAC_MAX 0x00ffffffu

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

/* The errno of the call that just failed: NT_ENOSPC when the volume is full, else NT_EIO. */
static int nt_errcode(void) { return *__errno_location() == NT_ENOSPC_ERRNO ? NT_ENOSPC : NT_EIO; }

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

static int nt_copy_fd(int from, int to, long left, unsigned char *buf) {
    while (left > 0) {
        unsigned want = left > (long)NT_CHUNK ? NT_CHUNK : (unsigned)left;
        int r = read(from, buf, want);
        if (r <= 0) return 0;
        if (!nt_write_all(to, buf, (unsigned)r)) return 0;
        left -= r;
    }
    return 1;
}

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

static int nt_flac_copy_meta(int sfd, int dfd, long at, long end, unsigned char *buf) {
    long p = at;
    while (p < end) {
        unsigned char h[4];
        if (!nt_read_exact(sfd, p, h, 4)) return 0;
        unsigned len = nt_be24(h + 1), type = h[0] & 0x7f;
        long data = p + 4;
        if (type != 4 && type != 6) {
            if (!nt_flac_head(dfd, type, len, 0)) return 0;
            if (len && (lseek(sfd, data, 0) != data || !nt_copy_fd(sfd, dfd, len, buf))) return 0;
        }
        p = data + (long)len;
    }
    return 1;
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

static int nt_write_flac(const nt_job_t *j) {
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
    if (lyrics) {
        const unsigned char *p = (const unsigned char *)lyrics;
        if (p[0] == 0xef && p[1] == 0xbb && p[2] == 0xbf) lyrics += 3;
        lyr_len = nt_len(lyrics);
    }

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

    unsigned char b4[4];
    if (!nt_write_all(dfd, "fLaC", 4) || !nt_flac_copy_meta(sfd, dfd, meta_at, meta_end, buf) ||
        !nt_flac_head(dfd, 4, (unsigned)vc, cfd < 0)) {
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
    if (cfd >= 0 && (!nt_flac_head(dfd, 6, (unsigned)(42 + csize), 1) || !nt_pic_head(dfd, csize) ||
                     !nt_copy_fd(cfd, dfd, csize, buf))) {
        ret = nt_errcode();
        goto done;
    }
    if (meta_end < ssize && (lseek(sfd, meta_end, 0) != meta_end || !nt_copy_fd(sfd, dfd, ssize - meta_end, buf))) {
        ret = nt_errcode();
        goto done;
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

static int nt_write_mp3(const nt_job_t *j) {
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
    if (lyrics) {
        const unsigned char *p = (const unsigned char *)lyrics;
        if (p[0] == 0xef && p[1] == 0xbb && p[2] == 0xbf) lyrics += 3;
        lyr_len = nt_len(lyrics);
    }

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
    if (cfd >= 0 && (!nt_apic_head(dfd, csize) || !nt_copy_fd(cfd, dfd, csize, buf))) {
        ret = nt_errcode();
        goto done;
    }
    if (audio_at < ssize) {
        if (lseek(sfd, audio_at, 0) != audio_at || !nt_copy_fd(sfd, dfd, ssize - audio_at, buf)) {
            ret = nt_errcode();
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

int nt_write(const nt_job_t *j) {
    if (!j || !j->src || !j->dst) return NT_EFORMAT;
    if (j->type == 1) return nt_write_mp3(j);
    if (j->type == 2) return nt_write_flac(j);
    return NT_EFORMAT;
}
