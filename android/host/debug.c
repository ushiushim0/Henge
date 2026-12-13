/* Debugging aids the command-line tool (main_android.c) and the app (android/app/jni) share: the
   kernel's command line in guest RAM, words added to it, and CPU 0's state when the machine stops. */
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "android_host.h"
#include "vm.h"

/* The kernel's command line, from XNU's arm64 boot_args (found as hv_vm_boot_display finds it:
   {u16 Revision, u16 Version, u64 virtBase, physBase, memSize, topOfKernelData, Video[6],
   u32 machineType, u64 deviceTreeP, u32 deviceTreeLength, char CommandLine[608] at 0x6c}). */
#define BOOT_LINE 608
/* RAM offset of something that reads as boot_args at a 16 KB page start in the first GB, from `from`, or ~0. */
static uint64_t find_boot_args(uint64_t from) {
    HvVmapple *bd = hv_vm_board();
    if (!bd || !bd->ram) return ~0ull;
    uint64_t limit = bd->ram_size < (1ull << 30) ? bd->ram_size : 1ull << 30;
    for (uint64_t off = from; off + 0x1000 <= limit; off += 0x4000) {
        const volatile uint64_t *q = (const volatile uint64_t *)(bd->ram + off);
        const volatile uint16_t *h = (const volatile uint16_t *)(bd->ram + off);
        if (h[0] < 2 || h[0] > 3 || h[1] < 1 || h[1] > 3) continue;
        if (q[1] >> 40 != 0xfffffe || q[2] < VMAPPLE_MEM || q[2] >= VMAPPLE_MEM + bd->ram_size || q[3] == 0 || q[3] > bd->ram_size) continue;
        return off;
    }
    return ~0ull;
}

void hv_android_print_boot_args(FILE *out) {
    uint64_t off = find_boot_args(0);
    if (off == ~0ull) {
        fprintf(out, "hengevm: no boot_args in the first GB of RAM yet\n");
        return;
    }
    const uint8_t *p = hv_vm_board()->ram + off;
    const char *cl = (const char *)(p + 0x6c);
    fprintf(out, "hengevm: boot_args at %llx: revision %u version %u, command line \"%.*s\"\n",
            (unsigned long long)(VMAPPLE_MEM + off), ((const uint16_t *)p)[0], ((const uint16_t *)p)[1],
            (int)strnlen(cl, BOOT_LINE), cl);
}

/* HV_KERNEL_BOOT_ARGS="serial=3 -v" (debugging): words added to the kernel's command line.
   A production iBoot passes the kernel only the boot-args it allows (a restore boot gets
   "rd=md0 -progress -restore" whatever idevicerestore sets), so the kernel's console never
   reaches the UART. This watches guest RAM for the boot_args iBoot hands the kernel and appends
   the words there, between iBoot writing it and the kernel reading it (iBoot still finishes the
   device tree in between). Nothing signed is touched: boot_args is iBoot's run-time handoff. */
static uint64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)ts.tv_nsec / 1000000ull;
}

static void *boot_args_thread(void *arg) {
    pthread_setname_np(pthread_self(), "hengevm.bootarg");
    const char *extra = arg;
    uint64_t hint = 0;
    uint64_t start_ms = mono_ms(), patched_ms = 0;
    for (;;) {
        if (hv_vm_gpu_frames() > 0) break;
        uint64_t now = mono_ms();
        if (patched_ms && now - patched_ms >= 15000) break;
        if (now - start_ms >= 120000) break;
        uint64_t off = hint ? find_boot_args(hint) : ~0ull;
        if (off != hint) off = find_boot_args(0);
        if (off != ~0ull) {
            hint = off;
            char *cl = (char *)(hv_vm_board()->ram + off + 0x6c);
            size_t n = strnlen(cl, BOOT_LINE);
            if (n < BOOT_LINE && !strstr(cl, extra) && n + 1 + strlen(extra) < BOOT_LINE) {
                char was[BOOT_LINE];
                memcpy(was, cl, n + 1);
                char line[BOOT_LINE];
                snprintf(line, sizeof line, "%s%s%s", was, n ? " " : "", extra);
                memcpy(cl, line, strlen(line) + 1);
                __atomic_thread_fence(__ATOMIC_SEQ_CST);
                if (!patched_ms) patched_ms = now;
                fprintf(stderr, "hengevm: kernel command line \"%s\" -> \"%s\" (boot_args at %llx)\n", was, line,
                        (unsigned long long)(VMAPPLE_MEM + off));
            } else if (!patched_ms && strstr(cl, extra)) {
                patched_ms = now;
            }
        }
        usleep(hint ? 10000 : 2000);
    }
    return NULL;
}

void hv_android_add_boot_args(const char *extra) {
    if (!extra || !*extra) return;
    static char words[BOOT_LINE];
    snprintf(words, sizeof words, "%s", extra);
    pthread_t t;
    if (pthread_create(&t, NULL, boot_args_thread, words) == 0) pthread_detach(t);
}

/* CPU 0 where the machine stopped. */
void hv_android_report_cpu0(FILE *out) {
    HvCpu *c = hv_vm_cpu(0);
    fprintf(out, "  pc %016llx el%u sp %016llx insn %08x\n", (unsigned long long)c->pc, c->el, (unsigned long long)c->sp,
            c->exit_insn);
    fprintf(out, "  esr %08llx far %016llx elr %016llx vbar %016llx sctlr %08llx\n", (unsigned long long)c->esr_el1,
            (unsigned long long)c->far_el1, (unsigned long long)c->elr_el1, (unsigned long long)c->vbar_el1,
            (unsigned long long)c->sctlr_el1);
    for (int i = 0; i < 31; i += 4)
        fprintf(out, "  x%-2d %016llx %016llx %016llx %016llx\n", i, (unsigned long long)c->x[i], (unsigned long long)c->x[i + 1],
                (unsigned long long)c->x[i + 2], (unsigned long long)(i + 3 < 31 ? c->x[i + 3] : 0));
}
