/* Android: the slice of libcurl's easy API the restore tools use
   (third_party/curl_include/curl/curl.h), as host/curl_shim.m gives it to iOS on
   NSURLSession. Here it is HTTP/1.1 over a socket, with TLS from the vendored
   mbedtls, checked against Android's own CA certificates. Synchronous, like
   curl_easy_perform: one request per connection (Connection: close), redirects
   followed when asked, chunked or sized bodies streamed to the write callback. */
#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "curl/curl.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/error.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

typedef struct {
    char *url, *useragent;
    const void *postfields;
    long postsize;
    int post, follow, verify, verbose, noprogress;
    curl_write_callback write_cb, header_cb;
    void *write_data, *header_data;
    curl_xferinfo_callback xferinfo;
    curl_progress_callback progress;
    void *xferinfo_data;
    struct curl_slist *headers;
    char *errorbuffer;
    long response_code;
    int responded; /* the current request got a status line */
    int tls12;     /* connect with TLS 1.2 at most (after a connection was reset) */
} Easy;

/* ---- TLS, set up once ---- */

static pthread_once_t tls_once = PTHREAD_ONCE_INIT;
static mbedtls_entropy_context entropy;
static mbedtls_ctr_drbg_context drbg;
static pthread_mutex_t drbg_mu = PTHREAD_MUTEX_INITIALIZER;
static mbedtls_x509_crt cas;
static int ncas;

static void tls_init(void) {
    psa_crypto_init(); /* TLS 1.3 runs on PSA */
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);
    mbedtls_ctr_drbg_seed(&drbg, mbedtls_entropy_func, &entropy, (const unsigned char *)"henge", 5);
    mbedtls_x509_crt_init(&cas);
    /* The system's CAs, and the updatable ones (Android 14 and later keep them in the Conscrypt APEX). */
    const char *dirs[] = {getenv("HV_CA_PATH"), "/apex/com.android.conscrypt/cacerts", "/system/etc/security/cacerts"};
    for (size_t i = 0; i < sizeof dirs / sizeof *dirs; i++) {
        if (!dirs[i] || access(dirs[i], R_OK) != 0) continue;
        mbedtls_x509_crt_parse_path(&cas, dirs[i]); /* > 0: some files were not certificates; the rest count */
        int n = 0;
        for (mbedtls_x509_crt *c = &cas; c && c->raw.len; c = c->next) n++;
        ncas = n;
        if (n) break;
    }
}

static int drbg_random(void *p, unsigned char *out, size_t len) {
    pthread_mutex_lock(&drbg_mu);
    int r = mbedtls_ctr_drbg_random(p, out, len);
    pthread_mutex_unlock(&drbg_mu);
    return r;
}

/* ---- A connection: plain or TLS ---- */

typedef struct {
    mbedtls_net_context net;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    int tls;
    /* what was read past the headers */
    unsigned char buf[16384];
    size_t have, at;
    int err; /* the last error a read returned (mbedtls or socket) */
} Conn;

static void fail(Easy *e, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char msg[CURL_ERROR_SIZE];
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    if (e->errorbuffer) snprintf(e->errorbuffer, CURL_ERROR_SIZE, "%s", msg);
    if (e->verbose || getenv("HV_CURL_LOG")) fprintf(stderr, "curl: %s\n", msg);
}

static int conn_open(Easy *e, Conn *c, int tls, const char *host, const char *port) {
    memset(c, 0, sizeof *c);
    mbedtls_net_init(&c->net);
    int r = mbedtls_net_connect(&c->net, host, port, MBEDTLS_NET_PROTO_TCP);
    if (r != 0) {
        fail(e, "cannot connect to %s:%s (%d)", host, port, r);
        return -1;
    }
    /* A dead server must not hang the restore forever: 5 minutes per read. */
    struct timeval tv = {300, 0};
    setsockopt(c->net.fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    if (!tls) return 0;
    c->tls = 1;
    pthread_once(&tls_once, tls_init);
    mbedtls_ssl_init(&c->ssl);
    mbedtls_ssl_config_init(&c->conf);
    mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    mbedtls_ssl_conf_rng(&c->conf, drbg_random, &drbg);
    if (e->tls12 || getenv("HV_TLS12")) mbedtls_ssl_conf_max_tls_version(&c->conf, MBEDTLS_SSL_VERSION_TLS1_2);
    if (e->verify && ncas) {
        mbedtls_ssl_conf_ca_chain(&c->conf, &cas, NULL);
        mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    } else {
        if (e->verify) fprintf(stderr, "curl: no CA certificates found; %s is not checked\n", host);
        mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_NONE);
    }
    if ((r = mbedtls_ssl_setup(&c->ssl, &c->conf)) != 0 || (r = mbedtls_ssl_set_hostname(&c->ssl, host)) != 0) {
        fail(e, "TLS setup failed (%d)", r);
        return -1;
    }
    mbedtls_ssl_set_bio(&c->ssl, &c->net, mbedtls_net_send, mbedtls_net_recv, NULL);
    while ((r = mbedtls_ssl_handshake(&c->ssl)) != 0) {
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        char why[128];
        mbedtls_strerror(r, why, sizeof why);
        uint32_t flags = mbedtls_ssl_get_verify_result(&c->ssl);
        fail(e, "TLS handshake with %s failed: %s (verify flags %x)", host, why, flags);
        return -1;
    }
    return 0;
}

static void conn_close(Conn *c) {
    if (c->tls) {
        mbedtls_ssl_close_notify(&c->ssl);
        mbedtls_ssl_free(&c->ssl);
        mbedtls_ssl_config_free(&c->conf);
    }
    mbedtls_net_free(&c->net);
}

static int conn_write(Conn *c, const void *p, size_t n) {
    const unsigned char *b = p;
    while (n) {
        int r = c->tls ? mbedtls_ssl_write(&c->ssl, b, n) : mbedtls_net_send(&c->net, b, n);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r <= 0) return -1;
        b += r, n -= (size_t)r;
    }
    return 0;
}

/* Up to n bytes: from what is buffered first. 0 at the end, -1 on an error. */
static long conn_read(Conn *c, void *p, size_t n) {
    if (c->at < c->have) {
        size_t k = c->have - c->at < n ? c->have - c->at : n;
        memcpy(p, c->buf + c->at, k);
        c->at += k;
        return (long)k;
    }
    for (;;) {
        int r = c->tls ? mbedtls_ssl_read(&c->ssl, p, n) : mbedtls_net_recv(&c->net, p, n);
        if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY || r == 0) return 0;
        if (r == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;
        if (r < 0) c->err = r;
        return r < 0 ? -1 : r;
    }
}

static int conn_getc(Conn *c) {
    unsigned char ch;
    return conn_read(c, &ch, 1) == 1 ? ch : -1;
}

/* One line, without its CRLF. */
static int conn_line(Conn *c, char *out, size_t max) {
    size_t n = 0;
    for (;;) {
        int ch = conn_getc(c);
        if (ch < 0) return n ? (int)n : -1;
        if (ch == '\n') break;
        if (n + 1 < max) out[n++] = (char)ch;
    }
    if (n && out[n - 1] == '\r') n--;
    out[n] = 0;
    return (int)n;
}

/* Reads ahead: the header lines come a byte at a time from conn_getc, so fill the buffer in big reads. */
static int conn_fill(Conn *c) {
    if (c->at < c->have) return 0;
    long r = conn_read(c, c->buf, sizeof c->buf);
    if (r <= 0) return (int)r - 1;
    c->have = (size_t)r, c->at = 0;
    return 0;
}

/* ---- URLs ---- */

typedef struct {
    int tls;
    char host[256], port[8], path[4096];
} Url;

static int parse_url(const char *s, Url *u) {
    memset(u, 0, sizeof *u);
    if (!strncasecmp(s, "https://", 8)) u->tls = 1, s += 8;
    else if (!strncasecmp(s, "http://", 7)) s += 7;
    else return -1;
    const char *slash = strchr(s, '/');
    size_t hl = slash ? (size_t)(slash - s) : strlen(s);
    if (!hl || hl >= sizeof u->host) return -1;
    memcpy(u->host, s, hl);
    char *colon = strrchr(u->host, ':');
    if (colon && !strchr(colon, ']')) {
        snprintf(u->port, sizeof u->port, "%s", colon + 1);
        *colon = 0;
    } else {
        snprintf(u->port, sizeof u->port, "%s", u->tls ? "443" : "80");
    }
    snprintf(u->path, sizeof u->path, "%s", slash ? slash : "/");
    return 0;
}

/* A Location, absolute or relative to the URL it came from. */
static char *resolve(const Url *base, const char *loc) {
    char *out = malloc(8192);
    if (!strncasecmp(loc, "http://", 7) || !strncasecmp(loc, "https://", 8)) snprintf(out, 8192, "%s", loc);
    else if (loc[0] == '/' && loc[1] == '/') snprintf(out, 8192, "%s:%s", base->tls ? "https" : "http", loc);
    else if (loc[0] == '/') snprintf(out, 8192, "%s://%s:%s%s", base->tls ? "https" : "http", base->host, base->port, loc);
    else {
        char dir[4096];
        snprintf(dir, sizeof dir, "%s", base->path);
        char *q = strchr(dir, '?');
        if (q) *q = 0;
        char *last = strrchr(dir, '/');
        if (last) last[1] = 0;
        snprintf(out, 8192, "%s://%s:%s%s%s", base->tls ? "https" : "http", base->host, base->port, dir, loc);
    }
    return out;
}

/* ---- The easy API ---- */

CURLcode curl_global_init(long flags) {
    (void)flags;
    return CURLE_OK;
}

void curl_global_cleanup(void) {}

CURL *curl_easy_init(void) {
    Easy *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->noprogress = 1;
    e->verify = 1;
    return (CURL *)e;
}

void curl_easy_cleanup(CURL *c) {
    Easy *e = (Easy *)c;
    if (!e) return;
    free(e->url);
    free(e->useragent);
    free(e);
}

CURLcode curl_easy_setopt(CURL *c, CURLoption opt, ...) {
    Easy *e = (Easy *)c;
    va_list ap;
    va_start(ap, opt);
    /* Integer options are passed as int or long: only the low 32 bits are the value. */
    switch (opt) {
    case CURLOPT_URL: free(e->url); e->url = strdup(va_arg(ap, const char *)); break;
    case CURLOPT_USERAGENT: free(e->useragent); e->useragent = strdup(va_arg(ap, const char *)); break;
    case CURLOPT_POSTFIELDS: e->postfields = va_arg(ap, const void *); e->post = 1; break;
    case CURLOPT_POSTFIELDSIZE: e->postsize = (int)va_arg(ap, long); break;
    case CURLOPT_HTTPGET: if ((int)va_arg(ap, long)) e->post = 0; break;
    case CURLOPT_FOLLOWLOCATION: e->follow = (int)va_arg(ap, long) != 0; break;
    case CURLOPT_WRITEFUNCTION: e->write_cb = va_arg(ap, curl_write_callback); break;
    case CURLOPT_WRITEDATA: e->write_data = va_arg(ap, void *); break;
    case CURLOPT_HEADERFUNCTION: e->header_cb = va_arg(ap, curl_write_callback); break;
    case CURLOPT_HEADERDATA: e->header_data = va_arg(ap, void *); break;
    case CURLOPT_HTTPHEADER: e->headers = va_arg(ap, struct curl_slist *); break;
    case CURLOPT_ERRORBUFFER: e->errorbuffer = va_arg(ap, char *); break;
    case CURLOPT_XFERINFOFUNCTION: e->xferinfo = va_arg(ap, curl_xferinfo_callback); break;
    case CURLOPT_PROGRESSFUNCTION: e->progress = va_arg(ap, curl_progress_callback); break;
    case CURLOPT_XFERINFODATA: e->xferinfo_data = va_arg(ap, void *); break;
    case CURLOPT_NOPROGRESS: e->noprogress = (int)va_arg(ap, long) != 0; break;
    case CURLOPT_SSL_VERIFYPEER: e->verify = (int)va_arg(ap, long) != 0; break;
    case CURLOPT_VERBOSE: e->verbose = (int)va_arg(ap, long) != 0; break;
    default: (void)va_arg(ap, void *); break;
    }
    va_end(ap);
    return CURLE_OK;
}

CURLcode curl_easy_getinfo(CURL *c, CURLINFO info, ...) {
    Easy *e = (Easy *)c;
    va_list ap;
    va_start(ap, info);
    if (info == CURLINFO_RESPONSE_CODE) *va_arg(ap, long *) = e->response_code;
    va_end(ap);
    return CURLE_OK;
}

static int deliver(Easy *e, char *p, size_t n) {
    size_t w;
    if (e->write_cb) w = e->write_cb(p, 1, n, e->write_data);
    else w = fwrite(p, 1, n, e->write_data ? (FILE *)e->write_data : stdout);
    return w == n ? 0 : -1;
}

static int report(Easy *e, long long total, long long now) {
    if (e->noprogress) return 0;
    if (e->xferinfo) return e->xferinfo(e->xferinfo_data, total > 0 ? total : 0, now, 0, 0);
    if (e->progress) return e->progress(e->xferinfo_data, total > 0 ? (double)total : 0, (double)now, 0, 0);
    return 0;
}

/* One request and its response. Returns CURLE_OK and sets *location when it is a redirect to follow. */
static CURLcode request(Easy *e, const char *url, int post, char **location) {
    Url u;
    *location = NULL;
    if (parse_url(url, &u) != 0) {
        fail(e, "bad URL %s", url);
        return CURLE_URL_MALFORMAT;
    }
    Conn *c = malloc(sizeof *c);
    if (!c || conn_open(e, c, u.tls, u.host, u.port) != 0) {
        if (c) conn_close(c), free(c);
        return CURLE_COULDNT_CONNECT;
    }
    long body = post ? (e->postsize > 0 ? e->postsize : (e->postfields ? (long)strlen(e->postfields) : 0)) : 0;
    size_t cap = 8192 + strlen(u.path);
    for (struct curl_slist *h = e->headers; h; h = h->next) cap += strlen(h->data) + 2;
    char *req = malloc(cap);
    int at = snprintf(req, cap, "%s %s HTTP/1.1\r\nHost: %s\r\nConnection: close\r\nAccept: */*\r\n", post ? "POST" : "GET",
                      u.path, u.host);
    if (e->useragent) at += snprintf(req + at, cap - (size_t)at, "User-Agent: %s\r\n", e->useragent);
    if (post) at += snprintf(req + at, cap - (size_t)at, "Content-Length: %ld\r\n", body);
    int has_type = 0;
    for (struct curl_slist *h = e->headers; h; h = h->next) {
        if (!strchr(h->data, ':')) continue;
        if (!strncasecmp(h->data, "Content-Type:", 13)) has_type = 1;
        at += snprintf(req + at, cap - (size_t)at, "%s\r\n", h->data);
    }
    if (post && !has_type) at += snprintf(req + at, cap - (size_t)at, "Content-Type: application/x-www-form-urlencoded\r\n");
    at += snprintf(req + at, cap - (size_t)at, "\r\n");
    int bad = conn_write(c, req, (size_t)at) != 0 || (body && conn_write(c, e->postfields, (size_t)body) != 0);
    free(req);
    if (bad) {
        fail(e, "sending the request to %s failed", u.host);
        conn_close(c), free(c);
        return CURLE_COULDNT_CONNECT;
    }

    /* Status line and headers; a 1xx response is followed by the real one. */
    char line[8192];
    long long length = -1;
    int chunked = 0;
    char *loc = NULL;
    for (;;) {
        if (conn_fill(c) < -1 || conn_line(c, line, sizeof line) < 0) {
            char why[128] = "the connection closed";
            if (c->err) mbedtls_strerror(c->err, why, sizeof why);
            fail(e, "no response from %s (%s, -0x%04x)", u.host, why, (unsigned)-c->err);
            conn_close(c), free(c);
            return CURLE_COULDNT_CONNECT;
        }
        int code = 0;
        if (sscanf(line, "HTTP/%*s %d", &code) != 1) {
            fail(e, "not an HTTP response from %s", u.host);
            conn_close(c), free(c);
            return CURLE_COULDNT_CONNECT;
        }
        e->response_code = code;
        e->responded = 1;
        strcat(line, "\r\n");
        if (e->header_cb) e->header_cb(line, 1, strlen(line), e->header_data);
        for (;;) {
            if (conn_fill(c) < -1) break;
            int n = conn_line(c, line, sizeof line - 2);
            if (n < 0) break;
            if (n == 0) {
                if (e->header_cb) e->header_cb("\r\n", 1, 2, e->header_data);
                break;
            }
            if (!strncasecmp(line, "Content-Length:", 15)) length = strtoll(line + 15, NULL, 10);
            else if (!strncasecmp(line, "Transfer-Encoding:", 18) && strcasestr(line + 18, "chunked")) chunked = 1;
            else if (!strncasecmp(line, "Location:", 9)) {
                const char *v = line + 9;
                while (*v == ' ' || *v == '\t') v++;
                free(loc);
                loc = strdup(v);
            }
            strcat(line, "\r\n");
            if (e->header_cb) e->header_cb(line, 1, strlen(line), e->header_data);
        }
        if (code >= 200 || code < 100) break;
        length = -1, chunked = 0;
    }
    if (e->verbose || getenv("HV_CURL_LOG"))
        fprintf(stderr, "curl: %s %s -> %ld (%lld bytes%s)\n", post ? "POST" : "GET", url, e->response_code, length,
                chunked ? ", chunked" : "");

    long code = e->response_code;
    if (e->follow && loc && (code == 301 || code == 302 || code == 303 || code == 307 || code == 308)) {
        *location = resolve(&u, loc);
        free(loc);
        conn_close(c), free(c);
        return CURLE_OK;
    }
    free(loc);

    /* The body. */
    CURLcode rc = CURLE_OK;
    long long got = 0;
    char *buf = malloc(65536);
    if (chunked) {
        for (;;) {
            if (conn_line(c, line, sizeof line) < 0) { rc = CURLE_COULDNT_CONNECT; break; }
            long long left = strtoll(line, NULL, 16);
            if (left <= 0) break;
            while (left > 0) {
                long r = conn_read(c, buf, left < 65536 ? (size_t)left : 65536);
                if (r <= 0) { rc = CURLE_COULDNT_CONNECT; break; }
                if (deliver(e, buf, (size_t)r) != 0) { rc = CURLE_WRITE_ERROR; break; }
                left -= r, got += r;
                if (report(e, -1, got)) { rc = CURLE_WRITE_ERROR; break; }
            }
            if (rc != CURLE_OK) break;
            conn_line(c, line, sizeof line); /* the CRLF after the chunk */
        }
    } else {
        while (length < 0 || got < length) {
            size_t want = 65536;
            if (length >= 0 && length - got < (long long)want) want = (size_t)(length - got);
            long r = conn_read(c, buf, want);
            if (r == 0 && length < 0) break;
            if (r <= 0) { rc = CURLE_COULDNT_CONNECT; break; }
            if (deliver(e, buf, (size_t)r) != 0) { rc = CURLE_WRITE_ERROR; break; }
            got += r;
            if (report(e, length, got)) { rc = CURLE_WRITE_ERROR; break; }
        }
    }
    free(buf);
    if (rc == CURLE_COULDNT_CONNECT) fail(e, "the connection to %s ended after %lld bytes", u.host, got);
    conn_close(c), free(c);
    return rc;
}

CURLcode curl_easy_perform(CURL *c) {
    Easy *e = (Easy *)c;
    if (!e->url) return CURLE_URL_MALFORMAT;
    char *url = strdup(e->url);
    int post = e->post;
    CURLcode rc = CURLE_OK;
    for (int hops = 0; hops < 10; hops++) {
        char *next = NULL;
        /* A connection that fails before any response (Apple's CDN resets some at random) is
           tried again, at most 5 times, then with TLS 1.2: nothing has reached the callbacks yet. */
        for (int attempt = 0;; attempt++) {
            e->responded = 0;
            rc = request(e, url, post, &next);
            if (rc != CURLE_COULDNT_CONNECT || e->responded || attempt >= 4) break;
            e->tls12 = 1;
            if (e->verbose || getenv("HV_CURL_LOG")) fprintf(stderr, "curl: trying %s again\n", url);
            usleep(300000u << attempt);
        }
        free(url);
        url = next;
        if (rc != CURLE_OK || !next) break;
        /* As curl does by default: a 301, 302 or 303 after a POST is a GET. */
        if (e->response_code <= 303) post = 0;
    }
    free(url);
    return rc;
}

struct curl_slist *curl_slist_append(struct curl_slist *list, const char *s) {
    struct curl_slist *n = calloc(1, sizeof *n);
    n->data = strdup(s);
    if (!list) return n;
    struct curl_slist *p = list;
    while (p->next) p = p->next;
    p->next = n;
    return list;
}

void curl_slist_free_all(struct curl_slist *list) {
    while (list) {
        struct curl_slist *n = list->next;
        free(list->data);
        free(list);
        list = n;
    }
}

const char *curl_easy_strerror(CURLcode c) {
    switch (c) {
    case CURLE_OK: return "No error";
    case CURLE_URL_MALFORMAT: return "URL using bad/illegal format";
    case CURLE_COULDNT_CONNECT: return "Could not connect";
    case CURLE_WRITE_ERROR: return "Write error";
    default: return "curl error";
    }
}
