#include "virtio_snd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CTLQ 0
#define EVENTQ 1
#define TXQ 2
#define RXQ 3

/* request codes */
#define R_JACK_INFO 1
#define R_JACK_REMAP 2
#define R_PCM_INFO 0x0100
#define R_PCM_SET_PARAMS 0x0101
#define R_PCM_PREPARE 0x0102
#define R_PCM_RELEASE 0x0103
#define R_PCM_START 0x0104
#define R_PCM_STOP 0x0105
#define R_CHMAP_INFO 0x0200
/* status codes */
#define S_OK 0x8000
#define S_BAD_MSG 0x8001
#define S_NOT_SUPP 0x8002

#define CHMAP_FL 3
#define CHMAP_FR 4

#define NUM_JACKS 2
#define NUM_STREAMS 2
#define NUM_CHMAPS 2

static int logging(void) {
    static int on = -1;
    if (on < 0) on = getenv("HV_SND_LOG") != NULL;
    return on;
}

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static unsigned format_bytes(unsigned f) {
    return f == HV_VSND_FMT_S16 ? 2 : 4;
}

static uint32_t readable(const HvVirtqElem *e) {
    uint32_t n = 0;
    for (int i = 0; i < e->nseg; i++)
        if (!e->seg[i].write) n += e->seg[i].len;
    return n;
}

static uint32_t writable(const HvVirtqElem *e) {
    uint32_t n = 0;
    for (int i = 0; i < e->nseg; i++)
        if (e->seg[i].write) n += e->seg[i].len;
    return n;
}

static void put32(uint8_t *p, uint32_t v) {
    memcpy(p, &v, 4);
}

static void write_zeros(HvVirtio *v, const HvVirtqElem *e, uint32_t off, uint32_t len) {
    static const uint8_t z[4096];
    while (len > 0) {
        uint32_t n = len < sizeof z ? len : (uint32_t)sizeof z;
        hv_virtq_write(v, e, off, z, n);
        off += n;
        len -= n;
    }
}

static void flush_rx_pending(HvVirtioSnd *d) {
    HvVirtio *v = &d->vio;
    int any = 0;
    while (d->rx_phead != d->rx_ptail) {
        HvVirtqElem *e = &d->rx_pending[d->rx_phead % HV_VSND_PENDING];
        uint32_t wlen = writable(e);
        uint32_t pcm_len = wlen > 8 ? wlen - 8 : 0;
        if (pcm_len > 0) write_zeros(v, e, 0, pcm_len);
        uint8_t st[8] = {0};
        put32(st, S_OK);
        if (wlen >= 8) hv_virtq_write(v, e, pcm_len, st, 8);
        hv_virtq_push(v, RXQ, e, wlen);
        d->rx_phead++;
        any = 1;
    }
    if (any) hv_virtio_interrupt(v);
}

/* ---- control queue ---- */

static uint32_t control(HvVirtioSnd *d, const HvVirtqElem *e) {
    HvVirtio *v = &d->vio;
    uint8_t req[32] = {0}, resp[4 + NUM_STREAMS * 32];
    uint32_t got = hv_virtq_read(v, e, 0, req, sizeof req);
    uint32_t code, status = S_OK, rlen = 4;
    memcpy(&code, req, 4);
    memset(resp, 0, sizeof resp);
    uint32_t start, count, size, stream;
    memcpy(&start, req + 4, 4);
    memcpy(&count, req + 8, 4);
    memcpy(&size, req + 12, 4);
    stream = start; /* virtio_snd_pcm_hdr: stream_id at the same place */
    if (got < 4) code = 0;
    switch (code) {
    case R_PCM_INFO:
        if (count == 0 || start + count > NUM_STREAMS || size < 28 || size > 32) {
            status = S_BAD_MSG;
            break;
        }
        for (uint32_t i = 0; i < count; i++) {
            uint8_t *out = resp + 4 + i * size;
            uint32_t id = start + i;
            uint64_t formats = 1ull << HV_VSND_FMT_S16 | 1ull << HV_VSND_FMT_S32 | 1ull << HV_VSND_FMT_FLOAT;
            uint64_t rates = 1ull << HV_VSND_RATE_44100 | 1ull << HV_VSND_RATE_48000;
            memcpy(out + 8, &formats, 8);
            memcpy(out + 16, &rates, 8);
            out[24] = (uint8_t)(id == 0 ? 0 : 1); /* 0 = output, 1 = input */
            out[25] = 1;                          /* channels min */
            out[26] = 2;                          /* channels max */
        }
        rlen = 4 + count * size;
        break;
    case R_CHMAP_INFO:
        if (count == 0 || start + count > NUM_CHMAPS || size < 8 || size > 32) {
            status = S_BAD_MSG;
            break;
        }
        for (uint32_t i = 0; i < count; i++) {
            uint8_t *out = resp + 4 + i * size;
            uint32_t id = start + i;
            out[4] = (uint8_t)(id == 0 ? 0 : 1); /* 0 = output, 1 = input */
            out[5] = 2;
            out[6] = CHMAP_FL;
            out[7] = CHMAP_FR;
        }
        rlen = 4 + count * size;
        break;
    case R_JACK_INFO: /* jack 0: line-out, jack 1: mic-in, both connected */
        if (count == 0 || start + count > NUM_JACKS || size < 20 || size > 32) {
            status = S_BAD_MSG;
            break;
        }
        for (uint32_t i = 0; i < count; i++) {
            uint8_t *out = resp + 4 + i * size;
            uint32_t id = start + i;
            if (id == 0) {
                put32(out + 8, 0x01014010);  /* HDA pin default: line out, rear, green */
                put32(out + 12, 0x10);       /* pin capabilities: output */
            } else {
                put32(out + 8, 0x01a19020);  /* HDA pin default: mic in, rear, pink */
                put32(out + 12, 0x20);       /* pin capabilities: input */
            }
            out[16] = 1;                     /* connected */
        }
        rlen = 4 + count * size;
        break;
    case R_JACK_REMAP:
        break;
    case R_PCM_SET_PARAMS: {
        uint32_t buffer_bytes, period_bytes;
        memcpy(&buffer_bytes, req + 8, 4);
        memcpy(&period_bytes, req + 12, 4);
        unsigned ch = req[20], fmt = req[21], rate = req[22];
        if (stream >= NUM_STREAMS || ch < 1 || ch > 2 ||
            (fmt != HV_VSND_FMT_S16 && fmt != HV_VSND_FMT_S32 && fmt != HV_VSND_FMT_FLOAT) ||
            (rate != HV_VSND_RATE_44100 && rate != HV_VSND_RATE_48000)) {
            status = S_NOT_SUPP;
            break;
        }
        if (stream == 0) {
            if (d->running) { status = S_NOT_SUPP; break; }
            d->channels = ch;
            d->format = fmt;
            d->rate = rate;
            d->rate_hz = rate == HV_VSND_RATE_44100 ? 44100 : 48000;
            d->frame_bytes = ch * format_bytes(fmt);
            d->buffer_bytes = buffer_bytes;
            d->period_bytes = period_bytes;
        } else {
            if (d->rx_running) { status = S_NOT_SUPP; break; }
            d->rx_channels = ch;
            d->rx_format = fmt;
            d->rx_rate = rate;
            d->rx_rate_hz = rate == HV_VSND_RATE_44100 ? 44100 : 48000;
            d->rx_frame_bytes = ch * format_bytes(fmt);
            d->rx_buffer_bytes = buffer_bytes;
            d->rx_period_bytes = period_bytes;
        }
        break;
    }
    case R_PCM_PREPARE:
        if (stream == 0) {
            if (!d->frame_bytes) status = S_BAD_MSG;
            else d->prepared = 1;
        } else if (stream == 1) {
            if (!d->rx_frame_bytes) status = S_BAD_MSG;
            else d->rx_prepared = 1;
        } else {
            status = S_BAD_MSG;
        }
        break;
    case R_PCM_START:
        if (stream == 0) {
            if (!d->prepared) { status = S_BAD_MSG; break; }
            if (!d->running) {
                d->running = 1;
                d->clock_start_ns = now_ns();
                d->clock_start_consumed = atomic_load(&d->consumed);
                d->backend_active = 0;
                if (d->backend.start &&
                    d->backend.start(d->backend.opaque, d->channels, d->format, d->rate_hz) == 0) {
                    d->backend_active = 1;
                }
            }
        } else if (stream == 1) {
            if (!d->rx_prepared) { status = S_BAD_MSG; break; }
            if (!d->rx_running) {
                d->rx_running = 1;
                uint64_t cur = atomic_load(&d->rx_written);
                atomic_store(&d->rx_consumed, cur);
                d->rx_clock_start_ns = now_ns();
                d->rx_clock_start_bytes = cur;
                d->rx_backend_active = 0;
                if (d->backend.rx_start &&
                    d->backend.rx_start(d->backend.opaque, d->rx_channels, d->rx_format, d->rx_rate_hz) == 0) {
                    d->rx_backend_active = 1;
                }
            }
        } else {
            status = S_BAD_MSG;
        }
        break;
    case R_PCM_STOP:
        if (stream == 0) {
            if (d->running && d->backend_active && d->backend.stop) d->backend.stop(d->backend.opaque);
            d->backend_active = 0;
            d->running = 0;
        } else if (stream == 1) {
            if (d->rx_running && d->rx_backend_active && d->backend.rx_stop) d->backend.rx_stop(d->backend.opaque);
            d->rx_backend_active = 0;
            d->rx_running = 0;
        } else {
            status = S_BAD_MSG;
        }
        break;
    case R_PCM_RELEASE:
        if (stream == 0) {
            if (d->running && d->backend_active && d->backend.stop) d->backend.stop(d->backend.opaque);
            d->backend_active = 0;
            d->running = 0;
            d->prepared = 0;
            /* Every buffer still held goes back now (the spec requires it). */
            for (; d->pcopy != d->ptail; d->pcopy++) d->pending_end[d->pcopy % HV_VSND_PENDING] = atomic_load(&d->written);
            atomic_store(&d->consumed, atomic_load(&d->written));
        } else if (stream == 1) {
            if (d->rx_running && d->rx_backend_active && d->backend.rx_stop) d->backend.rx_stop(d->backend.opaque);
            d->rx_backend_active = 0;
            d->rx_running = 0;
            d->rx_prepared = 0;
            atomic_store(&d->rx_consumed, atomic_load(&d->rx_written));
            flush_rx_pending(d);
        } else {
            status = S_BAD_MSG;
        }
        break;
    default:
        status = S_NOT_SUPP;
        break;
    }
    if (logging())
        fprintf(stderr, "virtio-snd: request %#x [%u %u %u] -> %#x (out ch %u fmt %u rate %u, in ch %u fmt %u rate %u)\n",
                code, start, count, size, status,
                d->channels, d->format, d->rate_hz, d->rx_channels, d->rx_format, d->rx_rate_hz);
    put32(resp, status);
    return hv_virtq_write(v, e, 0, resp, rlen);
}

/* ---- transmit (playback, stream 0) ---- */

static void fill_ring(HvVirtioSnd *d) {
    HvVirtio *v = &d->vio;
    while (d->pcopy != d->ptail) {
        HvVirtqElem *e = &d->pending[d->pcopy % HV_VSND_PENDING];
        uint32_t len = readable(e);
        len = len > 4 ? len - 4 : 0;
        uint64_t w = atomic_load(&d->written);
        if (len > HV_VSND_RING) len = HV_VSND_RING;
        if (w + len - atomic_load(&d->consumed) > HV_VSND_RING) return; /* full: later */
        uint32_t off = 0;
        while (off < len) {
            uint32_t at = (uint32_t)((w + off) % HV_VSND_RING), n = len - off;
            if (n > HV_VSND_RING - at) n = HV_VSND_RING - at;
            hv_virtq_read(v, e, 4 + off, d->ring + at, n);
            off += n;
        }
        atomic_store_explicit(&d->written, w + len, memory_order_release);
        d->pending_end[d->pcopy % HV_VSND_PENDING] = w + len;
        d->pcopy++;
        d->xfers++;
    }
}

static void take_tx(HvVirtioSnd *d) {
    HvVirtio *v = &d->vio;
    if (!(v->status & 4) || !v->q[TXQ].enabled) return;
    while (d->ptail - d->phead < HV_VSND_PENDING) {
        if (hv_virtq_pop(v, TXQ, &d->pending[d->ptail % HV_VSND_PENDING]) <= 0) break;
        d->ptail++;
    }
    fill_ring(d);
}

/* ---- receive (capture / microphone, stream 1) ---- */

static void take_rx(HvVirtioSnd *d) {
    HvVirtio *v = &d->vio;
    if (!(v->status & 4) || !v->q[RXQ].enabled) return;
    while (d->rx_ptail - d->rx_phead < HV_VSND_PENDING) {
        if (hv_virtq_pop(v, RXQ, &d->rx_pending[d->rx_ptail % HV_VSND_PENDING]) <= 0) break;
        d->rx_ptail++;
    }
}

void hv_virtio_snd_poll(HvVirtioSnd *d) {
    if (!d) return;
    HvVirtio *v = &d->vio;
    /* Output stream without active backend: drain by wall clock. */
    if (d->running && !d->backend_active && d->frame_bytes) {
        uint64_t now = now_ns();
        uint64_t target = d->clock_start_consumed +
                          (now - d->clock_start_ns) * d->rate_hz / 1000000000ull * d->frame_bytes;
        uint64_t w = atomic_load(&d->written);
        if (target > w) {
            target = w;
            d->clock_start_ns = now;
            d->clock_start_consumed = w;
        }
        if (target > atomic_load(&d->consumed)) atomic_store(&d->consumed, target);
    }
    take_tx(d);
    uint64_t c = atomic_load_explicit(&d->consumed, memory_order_acquire);
    int any = 0;
    while (d->phead != d->pcopy && d->pending_end[d->phead % HV_VSND_PENDING] <= c) {
        HvVirtqElem *e = &d->pending[d->phead % HV_VSND_PENDING];
        uint8_t st[8] = {0};
        put32(st, S_OK);
        uint64_t queued = atomic_load(&d->written) - c;
        put32(st + 4, (uint32_t)queued); /* latency_bytes */
        hv_virtq_write(v, e, 0, st, 8);
        hv_virtq_push(v, TXQ, e, 8);
        d->phead++;
        any = 1;
    }

    /* Capture stream: fill pending RX buffers from rx_ring (or silent wall clock). */
    take_rx(d);
    if (d->rx_running && d->rx_frame_bytes) {
        if (!d->rx_backend_active) {
            uint64_t now = now_ns();
            uint64_t target = d->rx_clock_start_bytes +
                              (now - d->rx_clock_start_ns) * d->rx_rate_hz / 1000000000ull * d->rx_frame_bytes;
            uint64_t rc = atomic_load(&d->rx_consumed);
            if (target > rc + HV_VSND_RING) target = rc + HV_VSND_RING;
            if (target > atomic_load(&d->rx_written)) atomic_store(&d->rx_written, target);
        }
        while (d->rx_phead != d->rx_ptail) {
            HvVirtqElem *e = &d->rx_pending[d->rx_phead % HV_VSND_PENDING];
            uint32_t wlen = writable(e);
            uint32_t pcm_len = wlen > 8 ? wlen - 8 : 0;
            uint64_t rc = atomic_load_explicit(&d->rx_consumed, memory_order_relaxed);
            uint64_t rw = atomic_load_explicit(&d->rx_written, memory_order_acquire);
            if (rw - rc < pcm_len) break;
            if (d->rx_backend_active && pcm_len > 0) {
                uint32_t off = 0;
                while (off < pcm_len) {
                    uint32_t at = (uint32_t)((rc + off) % HV_VSND_RING), n = pcm_len - off;
                    if (n > HV_VSND_RING - at) n = HV_VSND_RING - at;
                    hv_virtq_write(v, e, off, d->rx_ring + at, n);
                    off += n;
                }
            } else if (pcm_len > 0) {
                write_zeros(v, e, 0, pcm_len);
            }
            atomic_store_explicit(&d->rx_consumed, rc + pcm_len, memory_order_release);
            uint8_t st[8] = {0};
            put32(st, S_OK);
            put32(st + 4, (uint32_t)(rw - (rc + pcm_len)));
            if (wlen >= 8) hv_virtq_write(v, e, pcm_len, st, 8);
            hv_virtq_push(v, RXQ, e, wlen);
            d->rx_phead++;
            d->rx_xfers++;
            any = 1;
        }
    }

    if (any) {
        hv_virtio_interrupt(v);
        take_tx(d);
        take_rx(d);
    }
}

uint32_t hv_virtio_snd_pull(HvVirtioSnd *d, void *buf, uint32_t len) {
    uint64_t c = atomic_load_explicit(&d->consumed, memory_order_relaxed);
    uint64_t w = atomic_load_explicit(&d->written, memory_order_acquire);
    uint32_t n = w - c < len ? (uint32_t)(w - c) : len;
    uint32_t off = 0;
    while (off < n) {
        uint32_t at = (uint32_t)((c + off) % HV_VSND_RING), k = n - off;
        if (k > HV_VSND_RING - at) k = HV_VSND_RING - at;
        memcpy((uint8_t *)buf + off, d->ring + at, k);
        off += k;
    }
    if (n < len) {
        memset((uint8_t *)buf + n, 0, len - n);
        if (d->running) d->underruns++;
    }
    /* compare-exchange: a release on the CPU thread may have moved it on */
    atomic_compare_exchange_strong(&d->consumed, &c, c + n);
    if (n) hv_machine_wake(d->vio.m);
    return n;
}

uint32_t hv_virtio_snd_push_rx(HvVirtioSnd *d, const void *buf, uint32_t len) {
    if (!d || !d->rx_ring || !len) return 0;
    uint64_t w = atomic_load_explicit(&d->rx_written, memory_order_relaxed);
    uint64_t c = atomic_load_explicit(&d->rx_consumed, memory_order_acquire);
    uint64_t free_space = w - c < HV_VSND_RING ? HV_VSND_RING - (w - c) : 0;
    uint32_t n = len < free_space ? len : (uint32_t)free_space;
    if (n < len) d->rx_overruns++;
    uint32_t off = 0;
    while (off < n) {
        uint32_t at = (uint32_t)((w + off) % HV_VSND_RING), k = n - off;
        if (k > HV_VSND_RING - at) k = HV_VSND_RING - at;
        memcpy(d->rx_ring + at, (const uint8_t *)buf + off, k);
        off += k;
    }
    if (n) {
        atomic_store_explicit(&d->rx_written, w + n, memory_order_release);
        hv_machine_wake(d->vio.m);
    }
    return n;
}

static void notify(HvVirtio *v, int q) {
    HvVirtioSnd *d = v->dev;
    HvVirtqElem e;
    if (q == CTLQ) {
        int any = 0;
        while (hv_virtq_pop(v, q, &e) > 0) {
            hv_virtq_push(v, q, &e, control(d, &e));
            any = 1;
        }
        if (any) hv_virtio_interrupt(v);
        hv_virtio_snd_poll(d); /* a release may have freed buffers */
    } else if (q == TXQ) {
        take_tx(d);
    } else if (q == RXQ) {
        take_rx(d);
        hv_virtio_snd_poll(d);
    } /* event queue: kept for events we never send */
}

HvVirtioSnd *hv_virtio_snd_create(HvMachine *m, HvPcie *bus) {
    HvVirtioSnd *d = calloc(1, sizeof *d);
    HvVirtio *v = &d->vio;
    hv_virtio_init(v, m, 25, 0x040100, 4, 0); /* sound device, multimedia audio */
    v->dev = d;
    v->notify = notify;
    uint32_t jacks = NUM_JACKS, streams = NUM_STREAMS, chmaps = NUM_CHMAPS;
    memcpy(v->config, &jacks, 4);
    memcpy(v->config + 4, &streams, 4);
    memcpy(v->config + 8, &chmaps, 4);
    v->config_len = 12;
    d->ring = calloc(1, HV_VSND_RING);
    d->rx_ring = calloc(1, HV_VSND_RING);
    hv_pcie_attach(bus, &v->pci);
    return d;
}
