/* Android: HV_PVG_CAPTURE=DIR keeps what macOS sends the virtual GPU, the material for a Vulkan
   replayer (the Metal one, devices/pvg_metal.m, needs Apple's frameworks). It runs with no replayer:
   devices/pvg_lite.c still completes every command itself, so the guest goes on as with the stub.

   DIR/stream.bin  records in the order the device takes commands, each {u32 kind, u32 channel,
                   u32 task, u32 length} and then length bytes:
                     1  a command as it sat in the ring (its header, barriers and arguments)
                     2  one command buffer of an exec: {u64 task offset}, then its bytes
                     3  an object entry seen for the first time: {u32 ref, u32 entry[3]}
                     4  a task's object list registered (op 0x44): its raw arguments
                   It stops growing at HV_PVG_CAPTURE_MB megabytes (default 256).
   DIR/objects/    each object's data once per content: t<type>-<hash>.bin, or .metallib for a
                   function (type 6), whose entry points at {u64 offset, u32 length, ...} of its library
   DIR/index.tsv   task, ref, type, size, offset, file: one line per object entry first seen

   The object list of a task is read in full after each of its execs, so objects the commands do
   not name directly (the functions a pipeline refers to) are kept too. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "android_host.h"
#include "pvg_lite.h"

#define SET_BITS 20 /* entries in each seen-set: a million */

static int state = -1; /* -1 not looked at yet, 0 off, 1 on */
static char dir[512];
static FILE *stream, *index_file;
static uint64_t written, cap;
static uint64_t *seen_entries, *seen_contents;
static uint64_t objects_saved, bytes_saved, execs;

static uint64_t fnv(const void *data, size_t n, uint64_t h) {
    const uint8_t *b = data;
    for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}
#define FNV0 0xcbf29ce484222325ull

/* Adds key to an open-addressed set; 1 if it was not there. A full set says "seen". */
static int set_add(uint64_t *set, uint64_t key) {
    key |= 1;
    uint64_t mask = (1ull << SET_BITS) - 1, i = (key * 0x9e3779b97f4a7c15ull) >> (64 - SET_BITS);
    for (uint64_t probe = 0; probe < 64; probe++, i = (i + 1) & mask) {
        if (set[i] == key) return 0;
        if (!set[i]) {
            set[i] = key;
            return 1;
        }
    }
    return 0;
}

static void start(void) {
    const char *d = getenv("HV_PVG_CAPTURE");
    state = 0;
    if (!d || !*d || strlen(d) > sizeof dir - 64) return;
    snprintf(dir, sizeof dir, "%s", d);
    char path[600];
    mkdir(dir, 0755);
    snprintf(path, sizeof path, "%s/objects", dir);
    mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/stream.bin", dir);
    stream = fopen(path, "wb");
    snprintf(path, sizeof path, "%s/index.tsv", dir);
    index_file = fopen(path, "w");
    seen_entries = calloc(1ull << SET_BITS, 8);
    seen_contents = calloc(1ull << SET_BITS, 8);
    if (!stream || !index_file || !seen_entries || !seen_contents) {
        fprintf(stderr, "hengevm: pvg-capture: cannot record to %s: %s\n", dir, strerror(errno));
        return;
    }
    const char *mb = getenv("HV_PVG_CAPTURE_MB");
    cap = (uint64_t)(mb && atoi(mb) > 0 ? atoi(mb) : 256) << 20;
    fprintf(index_file, "task\tref\ttype\tsize\toffset\tfile\n");
    fprintf(stderr, "hengevm: pvg-capture: recording what the guest sends the GPU to %s (stream up to %llu MB)\n", dir,
            (unsigned long long)(cap >> 20));
    state = 1;
}

int hv_pvg_capture_enabled(void) {
    if (state < 0) start();
    return state == 1;
}

static void put(uint32_t kind, uint32_t ch, uint32_t task, const void *a, uint32_t an, const void *b, uint32_t bn) {
    if (written >= cap) return;
    uint32_t h[4] = {kind, ch, task, an + bn};
    fwrite(h, sizeof h, 1, stream);
    if (an) fwrite(a, an, 1, stream);
    if (bn) fwrite(b, bn, 1, stream);
    written += sizeof h + an + bn;
    if (written >= cap) {
        fprintf(stderr, "hengevm: pvg-capture: stream reached its %llu MB; objects are still kept\n",
                (unsigned long long)(cap >> 20));
        fflush(stream);
    }
}

static void save_object(HvPvgLite *p, uint32_t task, uint32_t ref, const uint32_t e[3]) {
    uint32_t type = e[0] & 0xff, size = e[0] >> 8;
    uint64_t at = (uint64_t)e[2] << 32 | e[1];
    if (!type) return;
    uint64_t key = fnv(e, 12, fnv(&ref, 4, fnv(&task, 4, FNV0)));
    if (!set_add(seen_entries, key)) return;
    uint32_t rec[4] = {ref, e[0], e[1], e[2]};
    put(3, 0, task, rec, sizeof rec, NULL, 0);
    uint8_t *data = NULL;
    uint32_t n = 0;
    const char *ext = "bin";
    if (type == 6) { /* a function: {u64 offset, u32 length, u32 tag, u32 size} of its library */
        struct __attribute__((packed)) { uint64_t off; uint32_t len, tag, size; } h;
        if (!hv_pvg_lite_task_read(p, task, at, &h, sizeof h) && h.len && h.len <= (64u << 20) && (data = malloc(h.len))) {
            if (hv_pvg_lite_task_read(p, task, h.off, data, h.len)) free(data), data = NULL;
            else n = h.len, ext = "metallib";
        }
    } else if (size && size <= (16u << 20) && (data = malloc(size))) {
        if (hv_pvg_lite_task_read(p, task, at, data, size)) free(data), data = NULL;
        else n = size;
    }
    char file[64] = "-";
    if (data) {
        uint64_t hash = fnv(data, n, FNV0);
        snprintf(file, sizeof file, "t%u-%016llx.%s", type, (unsigned long long)hash, ext);
        if (set_add(seen_contents, hash ^ type)) {
            char path[700];
            snprintf(path, sizeof path, "%s/objects/%s", dir, file);
            FILE *f = fopen(path, "wb");
            if (f) {
                fwrite(data, n, 1, f);
                fclose(f);
                objects_saved++, bytes_saved += n;
            }
        }
        free(data);
    }
    fprintf(index_file, "%u\t%u\t%u\t%u\t%llx\t%s\n", task, ref, type, size, (unsigned long long)at, file);
}

/* The whole object list of a task: its length, from op 0x44, read as bytes when it is a multiple of
   an entry and as a count otherwise (which one it is was not known when this was written). */
static void scan_objects(HvPvgLite *p, uint32_t task) {
    uint64_t list = hv_pvg_lite_task_objects(p, task);
    uint32_t len = hv_pvg_lite_task_objects_len(p, task);
    if (!list || !len) return;
    uint32_t count = len % 12 == 0 ? len / 12 : len;
    if (count > 65536) count = 65536;
    static uint32_t *buf;
    static uint32_t buf_count;
    if (count > buf_count) {
        free(buf);
        buf = malloc(count * 12ull);
        buf_count = buf ? count : 0;
        if (!buf) return;
    }
    /* A page at a time, so one unmapped page loses only its own entries. */
    for (uint32_t first = 0; first < count;) {
        uint64_t off = list + first * 12ull;
        uint32_t room = (uint32_t)((0x4000 - (off & 0x3fff)) / 12);
        uint32_t k = room ? room : 1;
        if (k > count - first) k = count - first;
        if (!hv_pvg_lite_task_read(p, task, off, buf + first * 3, k * 12))
            for (uint32_t i = first; i < first + k; i++)
                if (i) save_object(p, task, i, buf + i * 3);
        first += k;
    }
}

void hv_pvg_capture_command(HvPvgLite *p, uint32_t ch, const uint32_t *cmd, uint32_t len) {
    if (!hv_pvg_capture_enabled() || len < 12) return;
    uint32_t op = cmd[0] & 0xffff, skip = (cmd[0] >> 16) * 8;
    const uint32_t *args = (const uint32_t *)((const uint8_t *)cmd + 12 + skip);
    uint32_t n = len > 12 + skip ? len - 12 - skip : 0;
    put(1, ch, 0, cmd, len, NULL, 0);
    if (op == 0x44 && n >= 28) put(4, ch, args[0], args, 28, NULL, 0);
    if ((op == 0x43 || op == 0x45) && n >= 12) {
        uint32_t task = args[0], nres = args[1], nbuf = args[2];
        if (12 + nres * 8ull + nbuf * 16ull > n) return;
        const uint8_t *bufs = (const uint8_t *)(args + 3 + nres * 2);
        for (uint32_t b = 0; b < nbuf; b++) {
            uint64_t off, blen;
            memcpy(&off, bufs + b * 16, 8);
            memcpy(&blen, bufs + b * 16 + 8, 8);
            if (blen < 8 || blen > (64u << 20) || written >= cap) continue;
            uint8_t *data = malloc(blen);
            if (data && !hv_pvg_lite_task_read(p, task, off, data, (uint32_t)blen)) put(2, ch, task, &off, 8, data, (uint32_t)blen);
            free(data);
        }
        scan_objects(p, task);
        if (++execs % 50 == 0) { /* the run usually ends by being killed: keep the files current */
            fflush(stream);
            fflush(index_file);
        }
        if (execs % 1000 == 0) {
            fprintf(stderr, "hengevm: pvg-capture: %llu execs, %llu objects (%llu KB), stream %llu MB\n", (unsigned long long)execs,
                    (unsigned long long)objects_saved, (unsigned long long)(bytes_saved >> 10), (unsigned long long)(written >> 20));
        }
    }
}

void hv_pvg_capture_flush(void) {
    if (state != 1) return;
    fflush(stream);
    fflush(index_file);
}
