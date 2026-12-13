/* The memory balloon driven by the phone's free memory (HV_BALLOON_AUTO).

   A guest given 4 GB fills it all with its file cache, and Android sees every page of it as the app's: it
   compresses them into zram and, short of memory, its low-memory killer ends the whole machine (Fold7
   2026-12-13: killed in the foreground during a video, the phone's MemAvailable ~1 GB). Here, when the phone
   runs short, the guest is asked through its balloon (devices/virtio_balloon.c) to hand pages back, which
   macOS takes from its cache first; the pages it hands over are punched out of the RAM file and are the
   phone's again. With room to spare the guest is given them back, a step at a time.

   HV_BALLOON_LOW / HV_BALLOON_HIGH: the phone's MemAvailable (MB) under which the balloon grows and over
   which it shrinks. HV_BALLOON_KEEP: MB the guest keeps whatever happens. */
#include "balloon_auto.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MB (1ull << 20)

static HvVirtioBalloon *balloon;
static uint64_t ram_bytes;

static uint64_t env_mb(const char *name, uint64_t dflt) {
    const char *v = getenv(name);
    return (v && *v ? (uint64_t)atoll(v) : dflt) * MB;
}

/* The phone's MemAvailable in bytes, or 0 if it cannot be read. */
static uint64_t mem_available(void) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return 0;
    char line[128];
    uint64_t kb = 0;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, "MemAvailable:", 13)) {
            kb = strtoull(line + 13, NULL, 10);
            break;
        }
    fclose(f);
    return kb << 10;
}

static void *balloon_thread(void *arg) {
    (void)arg;
    pthread_setname_np(pthread_self(), "hengevm.balloon");
    const uint64_t low = env_mb("HV_BALLOON_LOW", 1536), high = env_mb("HV_BALLOON_HIGH", 2560);
    const uint64_t keep = env_mb("HV_BALLOON_KEEP", 2048), step = 256 * MB;
    const uint64_t most = ram_bytes > keep ? ram_bytes - keep : 0;
    uint64_t target = 0;
    fprintf(stderr, "hayate: balloon: automatic (grows under %llu MB free, shrinks over %llu MB; at most %llu MB)\n",
            (unsigned long long)(low / MB), (unsigned long long)(high / MB), (unsigned long long)(most / MB));
    for (;;) {
        struct timespec ts = {2, 0};
        nanosleep(&ts, NULL);
        uint64_t avail = mem_available();
        if (!avail) continue;
        uint64_t actual = hv_virtio_balloon_actual(balloon);
        uint64_t want = target;
        /* Grow only once the guest has caught up with the last ask: it may take a while to find the pages. */
        if (avail < low && target < most && actual + 64 * MB >= target) want = target + step < most ? target + step : most;
        else if (avail > high && target) want = target > step ? target - step : 0;
        if (want == target) continue;
        target = want;
        fprintf(stderr, "hayate: balloon: phone %llu MB free, the guest has handed over %llu MB: asking for %llu MB\n",
                (unsigned long long)(avail / MB), (unsigned long long)(actual / MB), (unsigned long long)(target / MB));
        hv_virtio_balloon_set_target(balloon, target);
    }
    return NULL;
}

void hv_balloon_auto_start(HvVirtioBalloon *b, uint64_t guest_ram) {
    static int started;
    if (!b || started) return;
    started = 1;
    balloon = b;
    ram_bytes = guest_ram;
    pthread_t t;
    if (pthread_create(&t, NULL, balloon_thread, NULL) == 0) pthread_detach(t);
}
