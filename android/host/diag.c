/* The app's "Check this phone": what this phone offers the engine, in one report a tester can
   send. Nothing here starts a Mac or needs one: the CPU (per core), what is emulated and what the
   guest is told, memory and address space, the mappings the engine relies on (memfd, files on
   storage, hole punching, the JIT region), and hv_emulate checked against the results of real
   hardware (emul_golden.h, from tests/gen_emul_golden.c). */
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include "android_host.h"
#include "emulate.h"
#include "emul_vectors.h"
#include "emul_golden.h"
#include "jit_region.h"

#ifndef FALLOC_FL_KEEP_SIZE
#define FALLOC_FL_KEEP_SIZE 0x01
#endif
#ifndef FALLOC_FL_PUNCH_HOLE
#define FALLOC_FL_PUNCH_HOLE 0x02
#endif

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static int read_line(const char *path, char *buf, size_t n) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int ok = fgets(buf, (int)n, f) != NULL;
    fclose(f);
    if (!ok) return -1;
    buf[strcspn(buf, "\n")] = 0;
    return 0;
}

/* ---- CPU ---- */

static void cpu_section(FILE *f) {
    struct utsname u;
    if (uname(&u) == 0) fprintf(f, "kernel: %s %s %s\n", u.sysname, u.release, u.machine);
    fprintf(f, "features (from the kernel; MISSING ones are emulated or worked around where the engine can):\n");
    hv_android_check_cpu(f);
    unsigned long h1 = getauxval(AT_HWCAP), h2 = getauxval(AT_HWCAP2);
    static const struct {
        const char *name;
        int two;
        unsigned long bit;
    } more[] = {{"uscat (lse2)", 0, 1ul << 25}, {"paca (pauth)", 0, 1ul << 30}, {"dit", 0, 1ul << 24},
                {"ssbs", 0, 1ul << 28},          {"bf16", 1, 1ul << 14},         {"i8mm", 1, 1ul << 13},
                {"bti", 1, 1ul << 17},           {"mte", 1, 1ul << 18},          {"ecv", 1, 1ul << 19},
                {"afp", 1, 1ul << 20},           {"wfxt", 1, 1ul << 31}};
    fprintf(f, "  others:");
    for (size_t k = 0; k < sizeof more / sizeof *more; k++)
        fprintf(f, " %s=%s", more[k].name, ((more[k].two ? h2 : h1) & more[k].bit) ? "yes" : "no");
    fprintf(f, "\n");

    uint32_t lack = hv_host_missing();
    static const char *names[] = {"flagm", "jscvt", "fcma", "frintts", "sha3", "sha512", "fhm", "lrcpc", "lrcpc2"};
    fprintf(f, "done in software here:");
    if (!lack) fprintf(f, " nothing");
    for (int k = 0; k < 9; k++)
        if (lack & 1u << k) fprintf(f, " %s", names[k]);
    fprintf(f, "\nSB: %s; LSE atomics: %s\n", hv_android_has_sb() ? "yes" : "no (DSB+ISB instead)",
            hv_android_has_atomics() ? "yes" : "no (exclusive loops instead)");
    uint64_t pfr0, isar0, isar1, dczid;
    hv_android_id_regs(&pfr0, &isar0, &isar1, &dczid);
    fprintf(f, "the Mac is told: ID_AA64PFR0 %016llx ISAR0 %016llx ISAR1 %016llx DCZID %llx\n", (unsigned long long)pfr0,
            (unsigned long long)isar0, (unsigned long long)isar1, (unsigned long long)dczid);

    /* Each core: what it is and what its caches look like; big.LITTLE phones can differ here. */
    long n = sysconf(_SC_NPROCESSORS_CONF);
    cpu_set_t old;
    int have_old = sched_getaffinity(0, sizeof old, &old) == 0;
    uint64_t ctr0 = 0, dcz0 = 0;
    int differ = 0;
    fprintf(f, "cores (%ld):\n", n);
    for (long c = 0; c < n && c < 64; c++) {
        char path[128], midr[64] = "?", maxf[32] = "?", online[8] = "1";
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%ld/regs/identification/midr_el1", c);
        read_line(path, midr, sizeof midr);
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%ld/cpufreq/cpuinfo_max_freq", c);
        read_line(path, maxf, sizeof maxf);
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%ld/online", c);
        read_line(path, online, sizeof online);
        cpu_set_t one;
        CPU_ZERO(&one);
        CPU_SET((int)c, &one);
        uint64_t ctr = 0, dcz = 0, id = 0;
        int pinned = sched_setaffinity(0, sizeof one, &one) == 0;
        if (pinned) {
            __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
            __asm__ volatile("mrs %0, dczid_el0" : "=r"(dcz));
            if (h1 & HWCAP_CPUID) __asm__ volatile("mrs %0, midr_el1" : "=r"(id));
            if (!ctr0) ctr0 = ctr, dcz0 = dcz;
            else if (ctr != ctr0 || dcz != dcz0) differ = 1;
        }
        fprintf(f, "  cpu%ld: midr %s (mrs %llx), max %s kHz, online %s", c, midr, (unsigned long long)id, maxf, online);
        if (pinned) fprintf(f, ", ctr %llx dczid %llx\n", (unsigned long long)ctr, (unsigned long long)dcz);
        else fprintf(f, ", not reachable (%s)\n", strerror(errno));
    }
    if (have_old) sched_setaffinity(0, sizeof old, &old);
    if (differ) fprintf(f, "  NOTE: the cores do not agree on CTR_EL0/DCZID_EL0\n");
    uint64_t frq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frq));
    fprintf(f, "counter: %llu Hz\n", (unsigned long long)frq);
}

/* ---- Memory ---- */

static void memory_section(FILE *f) {
    FILE *m = fopen("/proc/meminfo", "r");
    if (m) {
        char line[160];
        static const char *keep[] = {"MemTotal", "MemFree", "MemAvailable", "Cached", "SwapTotal", "SwapFree", "Shmem",
                                     "CommitLimit", "Committed_AS"};
        while (fgets(line, sizeof line, m))
            for (size_t k = 0; k < sizeof keep / sizeof *keep; k++)
                if (!strncmp(line, keep[k], strlen(keep[k])) && line[strlen(keep[k])] == ':') fputs(line, f);
        fclose(m);
    }
    char v[64];
    static const char *files[][2] = {{"/proc/sys/vm/max_map_count", "max_map_count"},
                                     {"/proc/sys/vm/swappiness", "swappiness"},
                                     {"/proc/sys/vm/overcommit_memory", "overcommit_memory"},
                                     {"/sys/block/zram0/disksize", "zram0 disksize"},
                                     {"/sys/kernel/mm/transparent_hugepage/enabled", "THP"}};
    for (size_t k = 0; k < sizeof files / sizeof *files; k++)
        if (read_line(files[k][0], v, sizeof v) == 0) fprintf(f, "%s: %s\n", files[k][1], v);
    struct rlimit r;
    if (getrlimit(RLIMIT_AS, &r) == 0) fprintf(f, "RLIMIT_AS: %llx\n", (unsigned long long)r.rlim_cur);
    /* The address space: where the stack is says 39- or 48-bit, and how much one reservation can get. */
    int here;
    uintptr_t sp = (uintptr_t)&here;
    fprintf(f, "virtual addresses: %d-bit (stack at %llx), pages %ld bytes\n", sp >> 39 ? 48 : 39, (unsigned long long)sp,
            sysconf(_SC_PAGESIZE));
    for (int gb = 256; gb >= 4; gb /= 2) {
        void *p = mmap(NULL, (size_t)gb << 30, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (p != MAP_FAILED) {
            munmap(p, (size_t)gb << 30);
            fprintf(f, "largest reservation: %d GB\n", gb);
            break;
        }
        if (gb == 4) fprintf(f, "largest reservation: under 4 GB (%s)\n", strerror(errno));
    }
}

/* ---- Mappings ---- */

/* Two shared mappings of fd: writes through one show in the other; a punched hole reads as zeros. */
static void mapping_test(FILE *f, const char *what, int fd) {
    const size_t len = 64u << 20;
    if (ftruncate(fd, (off_t)len) != 0) {
        fprintf(f, "%s: ftruncate failed (%s)\n", what, strerror(errno));
        return;
    }
    uint8_t *a = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    uint8_t *b = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (a == MAP_FAILED || b == MAP_FAILED) {
        fprintf(f, "%s: mmap failed (%s)\n", what, strerror(errno));
        if (a != MAP_FAILED) munmap(a, len);
        if (b != MAP_FAILED) munmap(b, len);
        return;
    }
    double t0 = now_ms();
    for (size_t k = 0; k < len; k += 4096) a[k] = (uint8_t)(k >> 12 | 1);
    double t1 = now_ms();
    int same = 1;
    for (size_t k = 0; k < len; k += 4096) same &= b[k] == (uint8_t)(k >> 12 | 1);
    int punched = fallocate(fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, 0, 16u << 20) == 0;
    int perr = errno, zero = 1;
    if (punched)
        for (size_t k = 0; k < (16u << 20); k += 4096) zero &= a[k] == 0 && b[k] == 0;
    fprintf(f, "%s: double mapping %s, first touch %.0f MB/s, punch hole %s\n", what, same ? "ok" : "BROKEN",
            64.0 / ((t1 - t0) / 1e3 + 1e-9), punched ? (zero ? "ok" : "BROKEN (not zero)") : strerror(perr));
    munmap(a, len);
    munmap(b, len);
}

static void jit_test(FILE *f) {
    HvJitRegion r;
    memset(&r, 0, sizeof r);
    if (hv_jit_region_open(&r, 1u << 20) != 0) {
        fprintf(f, "JIT region: could not be made (%s)\n", strerror(errno));
        return;
    }
    static const uint32_t code[] = {0x52800540u /* mov w0, #42 */, 0xd65f03c0u /* ret */};
    uint32_t *at = hv_jit_reserve(&r, 2);
    int got = -1;
    if (at) {
        hv_jit_write(&r, at, code, sizeof code);
        hv_jit_finish(&r, at, 2);
        got = ((int (*)(void))(void *)at)();
    }
    fprintf(f, "JIT region: %s, %s\n", r.rw_diff ? "split (memfd RX + RW)" : "one mapping", got == 42 ? "runs code" : "DID NOT RUN");
    hv_jit_region_close(&r);
}

static void mapping_section(FILE *f, const char *dir) {
    int fd = (int)syscall(SYS_memfd_create, "hamachi-diag", 0);
    if (fd >= 0) {
        mapping_test(f, "memfd", fd);
        close(fd);
    } else {
        fprintf(f, "memfd: memfd_create failed (%s)\n", strerror(errno));
    }
    if (dir && *dir) {
        char path[512];
        snprintf(path, sizeof path, "%s/diag-map", dir);
        fd = open(path, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd >= 0) {
            unlink(path);
            mapping_test(f, "file on storage", fd);
            close(fd);
        } else {
            fprintf(f, "file on storage: open failed (%s)\n", strerror(errno));
        }
    }
    jit_test(f);
}

/* ---- hv_emulate against the hardware's results ---- */

static void emulated(uint32_t insn, EmulState *s) {
    static HvCpu cpu;
    memset(cpu.x, 0, sizeof cpu.x);
    cpu.x[1] = s->x1, cpu.x[2] = s->x2, cpu.nzcv = s->nzcv;
    memcpy(cpu.v, s->v, sizeof s->v);
    uint64_t old;
    __asm__ volatile("mrs %0, fpcr" : "=r"(old));
    __asm__ volatile("msr fpcr, %0" ::"r"(s->fpcr));
    __asm__ volatile("msr fpsr, %0" ::"r"(s->fpsr));
    int r = hv_emulate(&cpu, insn);
    __asm__ volatile("mrs %0, fpsr" : "=r"(s->fpsr));
    __asm__ volatile("msr fpcr, %0" ::"r"(old));
    if (r) s->pad = 0xbad;
    s->x1 = cpu.x[1], s->x2 = cpu.x[2], s->nzcv = cpu.nzcv;
    memcpy(s->v, cpu.v, sizeof s->v);
}

static void emulate_section(FILE *f) {
    int n = (int)(sizeof emul_golden / sizeof *emul_golden), bad = 0;
    double t0 = now_ms();
    for (int k = 0; k < n; k++) {
        EmulRng r = emul_seed(emul_golden[k].insn);
        uint64_t h = EMUL_HASH0;
        int refused = 0;
        for (int t = 0; t < EMUL_TRIALS; t++) {
            EmulState s;
            emul_input(&r, t, &s);
            emulated(emul_golden[k].insn, &s);
            refused |= s.pad != 0;
            h = emul_hash(h, &s);
        }
        if (h != emul_golden[k].hash) {
            fprintf(f, "  WRONG: %s (%08x)%s\n", emul_golden[k].name, emul_golden[k].insn, refused ? ", refused" : "");
            bad++;
        }
    }
    fprintf(f, "emulated instructions: %d of %d agree with the hardware (%d inputs each, %.0f ms)\n", n - bad, n, EMUL_TRIALS,
            now_ms() - t0);
}

void hv_diagnose(FILE *f, const char *dir) {
    double t0 = now_ms();
    fprintf(f, "== CPU\n");
    cpu_section(f);
    fprintf(f, "\n== Memory\n");
    memory_section(f);
    fprintf(f, "\n== Mappings\n");
    mapping_section(f, dir);
    fprintf(f, "\n== Instructions done in software\n");
    emulate_section(f);
    fprintf(f, "\n(%.0f ms)\n", now_ms() - t0);
}
