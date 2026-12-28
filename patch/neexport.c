/* NetEase cache export session and move destination (patch/neexport.h; docs/modules/neexport.md).
 *
 * Copyright (c) 2026 Xin. MIT licence (see LICENSE).
 */
#include "neexport.h"

static int xe_space(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

static int xe_illegal(unsigned char c) {
    return c < 0x20 || c == 0x7f || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
           c == '>' || c == '|';
}

/* The length 2..4 that a UTF-8 lead byte opens, 0 when it opens none. */
static unsigned xe_utf8_expect(unsigned char c) {
    if (c >= 0xc2 && c <= 0xdf) return 2;
    if (c >= 0xe0 && c <= 0xef) return 3;
    if (c >= 0xf0 && c <= 0xf4) return 4;
    return 0;
}

/* The length of the well-formed UTF-8 sequence of at most n bytes at s, 0 when it is not one. */
static unsigned xe_utf8(const unsigned char *s, unsigned n) {
    unsigned len = xe_utf8_expect(s[0]), i;
    if (!len) return 0;
    if (n < len) return 0;
    for (i = 1; i < len; ++i)
        if ((s[i] & 0xc0) != 0x80) return 0;
    if (len == 3) {
        if (s[0] == 0xe0 && s[1] < 0xa0) return 0;
        if (s[0] == 0xed && s[1] >= 0xa0) return 0;
    } else if (len == 4) {
        if (s[0] == 0xf0 && s[1] < 0x90) return 0;
        if (s[0] == 0xf4 && s[1] >= 0x90) return 0;
    }
    return len;
}

static void xe_unknown(char *out, unsigned cap) {
    static const char unknown[] = "Unknown";
    unsigned i, n = cap - 1;
    for (i = 0; i < n && unknown[i]; ++i) out[i] = unknown[i];
    out[i] = 0;
}

void ne_export_component(const char *in, char *out, unsigned cap) {
    const char *s = in ? in : "";
    unsigned n = 0, a, b, o = 0, i, limit;
    int leading = 1;
    if (!out || !cap) return;
    while (s[n]) ++n;
    a = 0;
    b = n;
    while (a < b && xe_space((unsigned char)s[a])) ++a;
    while (b > a && (xe_space((unsigned char)s[b - 1]) || s[b - 1] == '.')) --b;
    if (a == b || (b - a == 1 && s[a] == '.') || (b - a == 2 && s[a] == '.' && s[a + 1] == '.')) {
        xe_unknown(out, cap);
        return;
    }
    limit = cap - 1;
    for (i = a; i < b;) {
        unsigned char c = (unsigned char)s[i];
        if (c == '.') {
            if (leading) {
                if (o < limit) out[o++] = '_';
                ++i;
                while (i < b && s[i] == '.') ++i;
                leading = 0;
                continue;
            }
            if (o >= limit) break;
            out[o++] = '.';
            ++i;
            continue;
        }
        leading = 0;
        if (c < 0x80) {
            if (o >= limit) break;
            out[o++] = xe_illegal(c) ? '_' : (char)c;
            ++i;
            continue;
        }
        {
            unsigned len = xe_utf8((const unsigned char *)s + i, b - i);
            if (!len) {
                unsigned expect = xe_utf8_expect(c), skip = 1;
                if (o >= limit) break;
                out[o++] = '_';
                while (skip < expect && i + skip < b && ((unsigned char)s[i + skip] & 0xc0) == 0x80) ++skip;
                i += skip;
                continue;
            }
            if (o + len > limit) break;
            for (unsigned k = 0; k < len; ++k) out[o++] = s[i + k];
            i += len;
        }
    }
    while (o && (out[o - 1] == ' ' || out[o - 1] == '.')) --o;
    if (!o) {
        xe_unknown(out, cap);
        return;
    }
    out[o] = 0;
}

static unsigned xe_len(const char *s) {
    unsigned n = 0;
    while (s[n]) ++n;
    return n;
}

static int xe_root_ok(const char *root, unsigned *len) {
    static const char prefix[] = "/mnt/mmc";
    unsigned i, n, start = 0;
    if (!root) return 0;
    for (i = 0; i < 8; ++i)
        if (root[i] != prefix[i]) return 0;
    if (root[8] != '\0' && root[8] != '/') return 0;
    n = 8;
    while (root[n]) ++n;
    for (i = 0; i <= n; ++i) {
        if (i == n || root[i] == '/') {
            if (i - start == 2 && root[start] == '.' && root[start + 1] == '.') return 0;
            start = i + 1;
        }
    }
    while (n > 8 && root[n - 1] == '/') --n;
    *len = n;
    return 1;
}

/* Canonical extension for an accepted audio type, NULL otherwise. */
static const char *xe_type(const char *type) {
    unsigned i;
    static const char *const names[] = {"mp3", "flac", "m4a"};
    if (!type) return 0;
    for (unsigned t = 0; t < 3; ++t) {
        for (i = 0; type[i] && names[t][i]; ++i) {
            unsigned c = (unsigned char)type[i];
            if (c >= 'A' && c <= 'Z') c += 32;
            if (c != (unsigned char)names[t][i]) break;
        }
        if (!type[i] && !names[t][i]) return names[t];
    }
    return 0;
}

static int xe_build(char *out, unsigned cap, const char *root, unsigned rl, const char *artist, unsigned al,
                    const char *album, unsigned bl, const char *name, unsigned nl, const char *ext) {
    unsigned el = xe_len(ext), len = rl + 1 + al + 1 + bl + 1 + nl + 1 + el, p = 0, i;
    if (len >= NE_EXPORT_PATH || len >= cap) return 0;
    for (i = 0; i < rl; ++i) out[p++] = root[i];
    out[p++] = '/';
    for (i = 0; i < al; ++i) out[p++] = artist[i];
    out[p++] = '/';
    for (i = 0; i < bl; ++i) out[p++] = album[i];
    out[p++] = '/';
    for (i = 0; i < nl; ++i) out[p++] = name[i];
    out[p++] = '.';
    for (i = 0; i < el; ++i) out[p++] = ext[i];
    out[p] = 0;
    return 1;
}

int ne_export_paths(const char *root, const char *artist, const char *album, const char *title, const char *type,
                    char *audio, char *lrc, char *cover, unsigned cap) {
    char ar[NE_EXPORT_NAME], al[NE_EXPORT_NAME], ti[NE_EXPORT_NAME];
    const char *ext = xe_type(type);
    unsigned rl, alen, all, tlen;
    if (!audio || !lrc || !cover || !cap || !ext || !xe_root_ok(root, &rl)) return 0;
    ne_export_component(artist, ar, sizeof ar);
    ne_export_component(album, al, sizeof al);
    ne_export_component(title, ti, sizeof ti);
    alen = xe_len(ar);
    all = xe_len(al);
    tlen = xe_len(ti);
    if (!xe_build(audio, cap, root, rl, ar, alen, al, all, ti, tlen, ext) ||
        !xe_build(lrc, cap, root, rl, ar, alen, al, all, ti, tlen, "lrc") ||
        !xe_build(cover, cap, root, rl, ar, alen, al, all, "cover", 5, "jpg")) {
        audio[0] = lrc[0] = cover[0] = 0;
        return 0;
    }
    return 1;
}

int ne_export_begin(const char *target) {
    (void)target;
    return 0;
}

void ne_export_disarm(void) {}
