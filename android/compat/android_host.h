/* Android host layer: what android/compat and android/host add to the engine. */
#ifndef HENGE_ANDROID_HOST_H
#define HENGE_ANDROID_HOST_H
#include <stdint.h>
#include <stdio.h>

/* Compares the guest's advertised CPU features (core/sysreg.c) with this CPU's
   (AT_HWCAP/AT_HWCAP2). Writes a line per feature to report (or nothing if NULL);
   returns how many are missing. */
int hv_android_check_cpu(FILE *report);
void hv_android_id_regs(uint64_t *pfr0, uint64_t *isar0, uint64_t *isar1, uint64_t *dczid);
int hv_android_has_atomics(void);
int hv_android_has_sb(void);
void hv_android_hwcaps(unsigned long *h1, unsigned long *h2);

/* compat/mach/mach_time.h */
extern uint64_t hv_android_cnt_mult, hv_android_cnt_freq;

/* host/pvg_capture.c: HV_PVG_CAPTURE=DIR records what the guest sends the virtual GPU.
   devices/pvg_lite.c hands it each command it completes itself (no replayer). */
struct HvPvgLite;
int hv_pvg_capture_enabled(void);
void hv_pvg_capture_command(struct HvPvgLite *p, uint32_t ch, const uint32_t *cmd, uint32_t len);
void hv_pvg_capture_flush(void);
/* devices/vmapple.c (Android): guest RAM, for the GPU replayer to map pages of it again. The fd is -1
   unless HV_RAM_FILE named a file or "memfd". */
extern int hv_android_ram_fd;
extern uint8_t *hv_android_ram_base;
extern uint64_t hv_android_ram_size;
/* devices/pvg_lite.c (Android): the length op 0x44 gave a task's object list. */
uint32_t hv_pvg_lite_task_objects_len(struct HvPvgLite *p, uint32_t task);

/* android/host/debug.c: the kernel's command line in guest RAM; words added to it as iBoot hands it
   over (as HV_KERNEL_BOOT_ARGS, e.g. "serial=3 -v"); CPU 0's state, for when the machine stops. */
void hv_android_print_boot_args(FILE *out);
void hv_android_add_boot_args(const char *extra);
void hv_android_report_cpu0(FILE *out);

/* android/host/machine.c: a new machine's files in dir (a sparse disk of disk_gb, a blank auxiliary
   storage, machine.json with a random ECID); 0, or -1 and why in err. */
int hv_android_make_aux(const char *path);
int hv_android_make_machine(const char *dir, uint64_t disk_gb, uint64_t *ecid, char *err, size_t errlen);

#endif
