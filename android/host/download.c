/* Android: a download that survives a dropped connection (the macOS restore
   image is 16 GB or more): what is already in the file stays, and the rest is
   asked for with a Range request, again and again until it is all there. */
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "curl/curl.h"
#include "download.h"

typedef struct {
    FILE *f;
    long long start, have, total; /* bytes in the file before and now; the whole size, or -1 */
    long code;                    /* the status of the response being read */
    int restart;                  /* the server ignored the range: start the file over */
    double last_print;
} Dl;

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

static size_t on_header(char *p, size_t size, size_t n, void *user) {
    Dl *d = user;
    size_t len = size * n;
    char line[512];
    snprintf(line, sizeof line, "%.*s", (int)(len < sizeof line - 1 ? len : sizeof line - 1), p);
    long long a, b, t;
    long code;
    if (!strncasecmp(line, "HTTP/", 5) && sscanf(line, "HTTP/%*s %ld", &code) == 1) d->code = code;
    else if (!strncasecmp(line, "Content-Range:", 14) && sscanf(line + 14, " bytes %lld-%lld/%lld", &a, &b, &t) == 3) d->total = t;
    else if (!strncasecmp(line, "Content-Length:", 15) && d->have == 0) d->total = strtoll(line + 15, NULL, 10);
    return len;
}

static size_t on_data(char *p, size_t size, size_t n, void *user) {
    Dl *d = user;
    size_t len = size * n;
    if (d->start && d->code == 200) { /* the whole file again, not the rest of it */
        d->restart = 1;
        return 0;
    }
    if (fwrite(p, 1, len, d->f) != len) return 0;
    d->have += (long long)len;
    double t = now();
    if (t - d->last_print >= 5) {
        d->last_print = t;
        if (d->total > 0)
            fprintf(stderr, "hengevm: download: %.1f of %.1f GB (%.0f%%)\n", d->have / 1e9, d->total / 1e9, 100.0 * d->have / d->total);
        else
            fprintf(stderr, "hengevm: download: %.1f GB\n", d->have / 1e9);
    }
    return len;
}

int hv_download(const char *url, const char *path) {
    for (int attempt = 0; attempt < 1000; attempt++) {
        struct stat st;
        Dl d = {0};
        d.total = -1;
        d.start = d.have = stat(path, &st) == 0 ? (long long)st.st_size : 0;
        d.f = fopen(path, "ab");
        if (!d.f) {
            perror(path);
            return -1;
        }
        char range[64], err[CURL_ERROR_SIZE] = "";
        snprintf(range, sizeof range, "Range: bytes=%lld-", d.have);
        CURL *c = curl_easy_init();
        struct curl_slist *h = d.have ? curl_slist_append(NULL, range) : NULL;
        curl_easy_setopt(c, CURLOPT_URL, url);
        if (h) curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, on_header);
        curl_easy_setopt(c, CURLOPT_HEADERDATA, &d);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, on_data);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &d);
        curl_easy_setopt(c, CURLOPT_ERRORBUFFER, err);
        CURLcode r = curl_easy_perform(c);
        long code = 0;
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        curl_slist_free_all(h);
        curl_easy_cleanup(c);
        fclose(d.f);
        if (code == 416) { /* nothing left to send: the file is whole */
            fprintf(stderr, "hengevm: download: %s is complete (%lld bytes)\n", path, d.have);
            return 0;
        }
        if (d.restart) {
            /* The server sent the whole file from the start, not what was missing: start over. */
            fprintf(stderr, "hengevm: download: the server does not resume; starting over\n");
            truncate(path, 0);
            continue;
        }
        if (r == CURLE_OK && (code == 200 || code == 206) && (d.total < 0 || d.have >= d.total)) {
            fprintf(stderr, "hengevm: download: %s complete (%lld bytes)\n", path, d.have);
            return 0;
        }
        if (code >= 400 && code != 416 && code < 500) {
            fprintf(stderr, "hengevm: download: HTTP %ld\n", code);
            return -1;
        }
        fprintf(stderr, "hengevm: download interrupted at %.2f GB (HTTP %ld, %s); resuming\n", d.have / 1e9, code,
                err[0] ? err : curl_easy_strerror(r));
        sleep(3);
    }
    return -1;
}
