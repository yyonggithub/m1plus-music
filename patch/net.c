/* One HTTP request over libcurl's easy interface (patch/net.h; docs/modules/network.md). demo imports the easy interface only (no multi handle), so a request blocks its thread.
 */
#include "offsets.inc"
#include "stock.h"
#include "common.h"
#include "curlopts.h"
#include "net.h"

#define NET_AGENT \
    "M1PlusMusic/1.0 (https://github.com/imfing/m1plus-mod)" /* the app's name and address (LRCLIB asks for them) */

static int net_ready __attribute__((section(".scratch")));

/* curl_global_init is not thread safe and must run once; callers may call it before starting a worker. */
int net_init(void) {
    if (net_ready) return 1;
    if (curl_global_init(CURL_GLOBAL_ALL) != CURLE_OK) return 0;
    net_ready = 1;
    return 1;
}

long net_status(const net_req_t *r) {
    long code = 0;
    if (r->h) curl_easy_getinfo(r->h, CURLINFO_RESPONSE_CODE, &code);
    return code;
}

const char *net_type(const net_req_t *r) {
    const char *type = (const char *)0;
    if (r->h) curl_easy_getinfo(r->h, CURLINFO_CONTENT_TYPE, &type);
    return type;
}

/* A libcurl string into the caller's buffer: "" when there is none; one that does not fit is cut (a type) or dropped whole (an address: half of one is another address). */
static void net_copy(char *out, unsigned size, const char *s, int cut) {
    unsigned n = 0;
    if (!out || !size) return;
    out[0] = 0;
    if (!s) return;
    while (s[n]) ++n;
    if (n >= size) {
        if (!cut) return;
        n = size - 1;
    }
    memcpy(out, s, n);
    out[n] = 0;
}

static int net_is_https(const char *url) {
    return url && (url[0] | 32) == 'h' && (url[1] | 32) == 't' && (url[2] | 32) == 't' && (url[3] | 32) == 'p' &&
           (url[4] | 32) == 's' && url[5] == ':';
}

#define SET(option, value) bad |= curl_easy_setopt(h, option, value)

#define NET_KEEP_MAX 4
static struct {
    void *h[NET_KEEP_MAX];
    unsigned long owner[NET_KEEP_MAX];
    int lock;
} nk __attribute__((section(".scratch")));

static void nk_lock(void) {
    while (__sync_lock_test_and_set(&nk.lock, 1)) {
    }
}
static void nk_unlock(void) { __sync_lock_release(&nk.lock); }

/* A small shared pool of idle handles: any worker may borrow one, and the thread that returns it
 * becomes its owner. A failed request cleans its handle at once, a worker exit drops only the
 * handles it owns, and an in-flight handle is never in the pool. */
static void *net_keep_take(int *reused) {
    void *h = (void *)0;
    *reused = 0;
    nk_lock();
    for (int i = 0; i < NET_KEEP_MAX; ++i)
        if (nk.h[i]) {
            h = nk.h[i];
            nk.h[i] = (void *)0;
            nk.owner[i] = 0;
            *reused = 1;
            break;
        }
    nk_unlock();
    if (!h) h = curl_easy_init();
    return h;
}

static void net_keep_give(void *h) {
    unsigned long owner = pthread_self();
    nk_lock();
    for (int i = 0; i < NET_KEEP_MAX; ++i)
        if (!nk.h[i]) {
            nk.h[i] = h;
            nk.owner[i] = owner;
            nk_unlock();
            return;
        }
    nk_unlock();
    curl_easy_cleanup(h);
}

void net_keep_drop(void) {
    unsigned long owner = pthread_self();
    void *gone[NET_KEEP_MAX];
    int n = 0;
    nk_lock();
    for (int i = 0; i < NET_KEEP_MAX; ++i)
        if (nk.h[i] && nk.owner[i] == owner) {
            gone[n++] = nk.h[i];
            nk.h[i] = (void *)0;
            nk.owner[i] = 0;
        }
    nk_unlock();
    for (int i = 0; i < n; ++i) curl_easy_cleanup(gone[i]);
}

/* Explicitly clear every option net_perform ever sets; demo does not import curl_easy_reset. */
static void net_reset_options(void *h) {
    curl_easy_setopt(h, CURLOPT_HEADERFUNCTION, (void *)0);
    curl_easy_setopt(h, CURLOPT_HEADERDATA, (void *)0);
    curl_easy_setopt(h, CURLOPT_NOPROGRESS, 1L);
    curl_easy_setopt(h, CURLOPT_XFERINFOFUNCTION, (void *)0);
    curl_easy_setopt(h, CURLOPT_XFERINFODATA, (void *)0);
    curl_easy_setopt(h, CURLOPT_FAILONERROR, 0L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_LIMIT, 0L);
    curl_easy_setopt(h, CURLOPT_LOW_SPEED_TIME, 0L);
    curl_easy_setopt(h, CURLOPT_NOBODY, 0L);
    curl_easy_setopt(h, CURLOPT_FILETIME, 0L);
    curl_easy_setopt(h, CURLOPT_TIMECONDITION, (long)CURL_TIMECOND_NONE);
    curl_easy_setopt(h, CURLOPT_TIMEVALUE, 0L);
    curl_easy_setopt(h, CURLOPT_RANGE, (const char *)0);
    curl_easy_setopt(h, CURLOPT_HTTPHEADER, (void *)0);
    curl_easy_setopt(h, CURLOPT_POSTFIELDS, (const char *)0);
    curl_easy_setopt(h, CURLOPT_POSTFIELDSIZE, 0L);
    curl_easy_setopt(h, CURLOPT_HTTPGET, 1L);
}

int net_perform(net_req_t *r) {
    int keep = (r->flags & NET_KEEP) != 0, reused = 0;
    void *h = keep ? net_keep_take(&reused) : curl_easy_init();
    const char *s = (const char *)0;
    unsigned f = r->flags;
    long proto = f & NET_HTTPS ? CURLPROTO_HTTPS : CURLPROTO_HTTP_HTTPS;
    int bad = 0;
    char dummy[1] = {0};
    r->http = 0, r->filetime = -1, r->length = -1;
    net_copy(r->type, r->type_size, s, 1);
    net_copy(r->loc, r->loc_size, s, 0);
    if (!h) return r->rc = NET_NOHANDLE;
    if (reused) net_reset_options(h);
    SET(CURLOPT_URL, r->url);
    SET(CURLOPT_WRITEFUNCTION, r->write);
    SET(CURLOPT_WRITEDATA, r->wdata);
    if (r->header || reused) {
        SET(CURLOPT_HEADERFUNCTION, r->header);
        SET(CURLOPT_HEADERDATA, r->hdata);
    }
    if (r->xfer || reused) {
        SET(CURLOPT_NOPROGRESS, r->xfer ? 0L : 1L);
        SET(CURLOPT_XFERINFOFUNCTION, r->xfer);
        SET(CURLOPT_XFERINFODATA, r->xdata);
    }
    if (r->err || reused) SET(CURLOPT_ERRORBUFFER, r->err ? r->err : dummy);
    if (f & NET_FAIL || reused) SET(CURLOPT_FAILONERROR, f & NET_FAIL ? 1L : 0L);
    if (r->low_limit || reused) {
        SET(CURLOPT_LOW_SPEED_LIMIT, r->low_limit ? (long)r->low_limit : 0L);
        SET(CURLOPT_LOW_SPEED_TIME, r->low_limit ? (long)r->low_time : 0L);
    }
    SET(CURLOPT_NOSIGNAL, 1L); /* a thread: no SIGALRM resolver time-outs */
    SET(CURLOPT_FOLLOWLOCATION, f & NET_NOFOLLOW ? 0L : 1L);
    SET(CURLOPT_MAXREDIRS, (long)r->redirs);
    SET(CURLOPT_PROTOCOLS, proto); /* (a redirect to file:// or ftp:// is refused) */
    SET(CURLOPT_REDIR_PROTOCOLS, f & NET_NODOWNGRADE && net_is_https(r->url) ? (long)CURLPROTO_HTTPS : proto);
    SET(CURLOPT_CONNECTTIMEOUT, (long)r->connect_s);
    SET(CURLOPT_TIMEOUT, (long)r->total_s);
    SET(CURLOPT_USERAGENT, NET_AGENT);
    SET(CURLOPT_ACCEPT_ENCODING, f & NET_NOENCODING ? (const char *)0 : f & NET_IDENTITY ? "identity" : "");
    SET(CURLOPT_CAINFO, M1_CA);
    if (f & NET_HEAD)
        SET(CURLOPT_NOBODY, 1L);
    else if (r->post) {
        SET(CURLOPT_POSTFIELDS, r->post);
        SET(CURLOPT_POSTFIELDSIZE, (long)r->post_len);
    }
    if (f & NET_FILETIME || reused) SET(CURLOPT_FILETIME, f & NET_FILETIME ? 1L : 0L);
    if (r->since || reused) {
        SET(CURLOPT_TIMECONDITION, (long)(r->since ? CURL_TIMECOND_IFMODSINCE : CURL_TIMECOND_NONE));
        SET(CURLOPT_TIMEVALUE, r->since);
    }
    if (r->range || reused) SET(CURLOPT_RANGE, r->range);
    if (r->headers || reused) SET(CURLOPT_HTTPHEADER, r->headers);
    r->h = h;
    r->rc = bad ? CURLE_FAILED_INIT : curl_easy_perform(h); /* an option libcurl refused: nothing is sent */
    if (curl_easy_getinfo(h, CURLINFO_RESPONSE_CODE, &r->http) != CURLE_OK) r->http = 0;
    if (curl_easy_getinfo(h, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &r->length) != CURLE_OK) r->length = -1;
    if (f & NET_FILETIME) curl_easy_getinfo(h, CURLINFO_FILETIME, &r->filetime);
    if (r->type && curl_easy_getinfo(h, CURLINFO_CONTENT_TYPE, &s) == CURLE_OK) net_copy(r->type, r->type_size, s, 1);
    s = (const char *)0;
    if (r->loc && curl_easy_getinfo(h, CURLINFO_REDIRECT_URL, &s) == CURLE_OK) net_copy(r->loc, r->loc_size, s, 0);
    r->h = (void *)0;
    if (keep && r->rc == CURLE_OK)
        net_keep_give(h);
    else
        curl_easy_cleanup(h);
    return r->rc;
}

/* What a result means */

int net_tls(int rc) {
    if (rc == CURLE_SSL_CACERT_BADFILE) return 2;
    return rc == CURLE_SSL_CACERT || rc == CURLE_SSL_CONNECT_ERROR || rc == CURLE_PEER_FAILED_VERIFICATION ||
           rc == CURLE_SSL_CERTPROBLEM || rc == CURLE_SSL_CIPHER || rc == CURLE_SSL_ISSUER_ERROR;
}

int net_http_passing(long http) { return http >= 500 || http == 408 || http == 429; }
