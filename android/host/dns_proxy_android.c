/* The guest's DNS through Android's own resolver: host/dns_proxy.c's job (see there) with the NDK's
   android_res_nsend in place of DNSServiceQueryRecord. libslirp would send the guest's queries to
   10.0.2.3 on to the name server in /etc/resolv.conf, which Android does not have; Android's
   resolver knows the active network's servers, Private DNS and a VPN's DNS. Each query goes to it
   as the guest wrote it, and its answer comes back verbatim (truncated, with TC set, where it
   would not fit the guest's UDP size), from 10.0.2.3:53. One query, one short-lived thread. A query
   this does not take goes to libslirp as before. */
#include "dns_proxy.h"
#include "machine.h"

#include <android/multinetwork.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_QUERY 512
#define MAX_ANSWER 4096
#define MAX_INFLIGHT 64
#define TIMEOUT_MS 5000

typedef struct {
    HvDnsSend send;
    uint8_t frame[14 + 60 + 8 + MAX_QUERY]; /* the guest's query, for its addresses */
    uint32_t len, ip_off, udp_off, dns_off, dns_len, qend; /* qend: the end of the question */
    uint16_t udp_max;
} Query;

static atomic_int inflight;
static atomic_ullong answered, handed_back, timed_out;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static void wr16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8), p[1] = (uint8_t)v; }

static uint16_t ip_checksum(const uint8_t *p, uint32_t n) {
    uint32_t s = 0;
    for (uint32_t i = 0; i + 1 < n; i += 2) s += (uint32_t)(p[i] << 8 | p[i + 1]);
    if (n & 1) s += (uint32_t)p[n - 1] << 8;
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return (uint16_t)~s;
}

/* The end of the name at `off` (labels or a pointer), or 0. */
static uint32_t skip_name(const uint8_t *m, uint32_t len, uint32_t off) {
    while (off < len) {
        uint8_t l = m[off];
        if (l == 0) return off + 1;
        if ((l & 0xc0) == 0xc0) return off + 2 <= len ? off + 2 : 0;
        if (l & 0xc0) return 0;
        off += 1u + l;
    }
    return 0;
}

/* The answer frame from 10.0.2.3:53 to the guest's port, with `dns` (n bytes) as its payload. */
static void reply(Query *q, const uint8_t *dns, uint32_t n) {
    uint8_t *f = calloc(1, 14 + 20 + 8 + n);
    if (!f) return;
    const uint8_t *in = q->frame, *qip = in + q->ip_off, *qudp = in + q->udp_off;
    memcpy(f, in + 6, 6); /* to the guest's MAC */
    memcpy(f + 6, in, 6); /* from the one it sent to */
    f[12] = 0x08, f[13] = 0x00;
    uint8_t *ip = f + 14, *udp = ip + 20;
    memcpy(udp + 8, dns, n);
    uint32_t udplen = 8 + n, iplen = 20 + udplen;
    ip[0] = 0x45;
    wr16(ip + 2, iplen);
    ip[8] = 64;
    ip[9] = 17;
    memcpy(ip + 12, qip + 16, 4); /* from 10.0.2.3 */
    memcpy(ip + 16, qip + 12, 4); /* to the guest */
    wr16(ip + 10, ip_checksum(ip, 20));
    wr16(udp, 53);
    memcpy(udp + 2, qudp, 2);
    wr16(udp + 4, udplen);
    wr16(udp + 6, 0); /* no UDP checksum: allowed over IPv4 */
    q->send(f, 14 + iplen, 1);
    free(f);
}

/* SERVFAIL for the question as asked. */
static void fail(Query *q) {
    uint8_t dns[MAX_QUERY];
    uint32_t n = q->qend - q->dns_off;
    memcpy(dns, q->frame + q->dns_off, n);
    dns[2] = (uint8_t)(0x80 | (dns[2] & 0x79));
    dns[3] = 0x80 | 2;
    wr16(dns + 6, 0), wr16(dns + 8, 0), wr16(dns + 10, 0);
    reply(q, dns, n);
}

static void *lookup(void *arg) {
    Query *q = arg;
    const uint8_t *msg = q->frame + q->dns_off;
    int fd = android_res_nsend(NETWORK_UNSPECIFIED, msg, q->dns_len, 0);
    if (fd < 0) {
        atomic_fetch_add(&handed_back, 1);
        q->send(q->frame, q->len, 0); /* libslirp, as before */
    } else {
        struct pollfd p = {.fd = fd, .events = POLLIN};
        if (poll(&p, 1, TIMEOUT_MS) <= 0) {
            android_res_cancel(fd);
            atomic_fetch_add(&timed_out, 1);
            fail(q);
        } else {
            uint8_t *answer = malloc(MAX_ANSWER);
            int rcode = 0;
            int n = answer ? android_res_nresult(fd, &rcode, answer, MAX_ANSWER) : -1;
            if (n < 12) {
                fail(q);
            } else {
                if ((uint32_t)n > q->udp_max) { /* too big for the guest's UDP: header and question, truncated */
                    uint32_t qlen = q->qend - q->dns_off;
                    memcpy(answer, msg, qlen);
                    answer[2] = (uint8_t)(0x80 | (msg[2] & 0x79) | 0x02);
                    answer[3] = (uint8_t)(0x80 | (rcode & 15));
                    wr16(answer + 6, 0), wr16(answer + 8, 0), wr16(answer + 10, 0);
                    n = (int)qlen;
                }
                reply(q, answer, (uint32_t)n);
                atomic_fetch_add(&answered, 1);
            }
            free(answer);
        }
    }
    free(q);
    atomic_fetch_sub(&inflight, 1);
    return NULL;
}

int hv_dns_proxy_on(void) {
    return hv_knob[HV_K_DNSPROXY] != 0; /* HV_DNS_PROXY, on unless 0 (machine.c) */
}

int hv_dns_proxy_take(const uint8_t *p, uint32_t len, HvDnsSend send) {
    if (!hv_dns_proxy_on() || len < 14 + 20 + 8 + 12 || p[12] != 0x08 || p[13] != 0x00) return 0;
    const uint8_t *ip = p + 14;
    uint32_t ihl = (uint32_t)(ip[0] & 15) * 4;
    if ((ip[0] >> 4) != 4 || ihl < 20 || ip[9] != 17) return 0;
    if (ip[16] != 10 || ip[17] != 0 || ip[18] != 2 || ip[19] != 3) return 0; /* to 10.0.2.3 */
    if ((rd16(ip + 6) & 0x3fff) != 0) return 0;                            /* fragments: libslirp's */
    uint32_t iplen = rd16(ip + 2);
    if (iplen > len - 14 || iplen < ihl + 8 + 12) return 0;
    const uint8_t *udp = ip + ihl;
    if (rd16(udp + 2) != 53) return 0;
    uint32_t udplen = rd16(udp + 4);
    if (udplen < 8 + 12 || udplen > iplen - ihl || udplen - 8 > MAX_QUERY) return 0;
    const uint8_t *dns = udp + 8;
    uint32_t dlen = udplen - 8;
    /* A standard query with one question (and perhaps an OPT record). */
    if ((dns[2] & 0xf8) != 0 || rd16(dns + 4) != 1 || rd16(dns + 6) || rd16(dns + 8) || rd16(dns + 10) > 1) return 0;
    uint32_t qend = skip_name(dns, dlen, 12);
    if (!qend || qend + 4 > dlen) return 0;
    qend += 4;
    uint16_t udp_max = 512;
    if (rd16(dns + 10) == 1 && qend + 11 <= dlen && dns[qend] == 0 && rd16(dns + qend + 1) == 41) {
        uint32_t size = rd16(dns + qend + 3);
        udp_max = (uint16_t)(size < 512 ? 512 : size > 1472 ? 1472 : size); /* one unfragmented frame */
    }
    if (atomic_fetch_add(&inflight, 1) >= MAX_INFLIGHT) {
        atomic_fetch_sub(&inflight, 1);
        return 0;
    }
    Query *q = calloc(1, sizeof *q);
    if (!q) {
        atomic_fetch_sub(&inflight, 1);
        return 0;
    }
    memcpy(q->frame, p, 14 + iplen);
    q->len = 14 + iplen;
    q->ip_off = 14, q->udp_off = 14 + ihl, q->dns_off = 14 + ihl + 8, q->dns_len = dlen;
    q->qend = q->dns_off + qend;
    q->udp_max = udp_max;
    q->send = send;
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 128 * 1024);
    int ok = pthread_create(&t, &at, lookup, q) == 0;
    pthread_attr_destroy(&at);
    if (!ok) {
        atomic_fetch_sub(&inflight, 1);
        free(q);
        return 0;
    }
    return 1;
}

void hv_dns_proxy_stats(uint64_t *n_answered, uint64_t *n_handed_back, uint64_t *n_timed_out) {
    *n_answered = atomic_load(&answered);
    *n_handed_back = atomic_load(&handed_back);
    *n_timed_out = atomic_load(&timed_out);
}
