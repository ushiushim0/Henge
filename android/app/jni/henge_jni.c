/* The Android app's way into the engine (libhenge.so): start an installed virtual Mac, give it the
   app's window for its display, and feed it the user's input. dev.henge.android.Native calls these;
   the engine's own API is host/vm.h, as the iOS app (Swift) and the Mac command-line tool use it. */
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <pthread.h>

#include <android/native_window_jni.h>

#include "android_host.h"
#include "install.h"
#include "rom.h"
#include "pl061.h"
#include "vm.h"

static ANativeWindow *window;
/* window, and the engine's hold on it: setSurface changes them, the boot screen draws to it. */
static pthread_mutex_t window_lock = PTHREAD_MUTEX_INITIALIZER;
static int started;
static volatile int stopped; /* 1 + the reason it stopped */
static volatile int reset_asked; /* it stopped because the guest asked for a reset */
static struct timespec started_at;
static char files_dir[1024];

static double seconds_since_start(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - started_at.tv_sec) + (now.tv_nsec - started_at.tv_nsec) / 1e9;
}

/* What iBoot left on its framebuffer (its own panic or error screens show there), as a PPM. */
static void save_boot_display(void) {
    HvBootDisplay bd;
    if (!files_dir[0] || hv_vm_boot_display(&bd) != 0) return;
    char path[1100];
    snprintf(path, sizeof path, "%s/boot-display.ppm", files_dir);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%u %u\n255\n", bd.width, bd.height);
    uint8_t *row = malloc((size_t)bd.width * 3);
    for (uint32_t y = 0; row && y < bd.height; y++) {
        const uint8_t *p = bd.pixels + (size_t)y * bd.stride;
        for (uint32_t x = 0; x < bd.width; x++) row[3 * x] = p[4 * x + 2], row[3 * x + 1] = p[4 * x + 1], row[3 * x + 2] = p[4 * x];
        fwrite(row, 1, (size_t)bd.width * 3, f);
    }
    free(row);
    fclose(f);
    fprintf(stderr, "hengevm: boot display %ux%u written to %s\n", bd.width, bd.height, path);
}

static void on_machine_exit(int reason) {
    HvMachine *m = hv_vm_machine();
    fprintf(stderr, "\nhengevm: the machine stopped (%s) after %.1f s, %llu blocks, %d translated\n", hv_vm_reason_name(reason),
            seconds_since_start(), (unsigned long long)hv_vm_cpu(0)->icount, m->nblocks);
    hv_android_report_cpu0(stderr);
    hv_android_print_boot_args(stderr);
    save_boot_display();
    hv_vm_flush_disks();
    reset_asked = hv_vm_cpu(0)->halted == 2; /* PSCI SYSTEM_RESET, not SYSTEM_OFF */
    if (reset_asked) fprintf(stderr, "hengevm: the guest reset the machine: the app starts it again\n");
    stopped = 1 + reason;
}

/* The boot screen: what the Mac's firmware and kernel draw (the Apple logo and the progress bar, in the
   framebuffer iBoot hands the kernel), on the app's window until macOS's own drawing (the virtual GPU)
   begins; the replayer then takes the window over. Scaled to fit 1920x1080, centered. */
static void draw_boot_screen(ANativeWindow *win, const HvBootDisplay *bd) {
    const int W = 1920, H = 1080;
    if (ANativeWindow_setBuffersGeometry(win, W, H, WINDOW_FORMAT_RGBA_8888) != 0) return;
    ANativeWindow_Buffer buf;
    if (ANativeWindow_lock(win, &buf, NULL) != 0) return;
    double sx = (double)W / bd->width, sy = (double)H / bd->height, s = sx < sy ? sx : sy;
    int dw = (int)(bd->width * s), dh = (int)(bd->height * s), x0 = (W - dw) / 2, y0 = (H - dh) / 2;
    for (int y = 0; y < buf.height && y < H; y++) {
        uint32_t *row = (uint32_t *)buf.bits + (size_t)y * buf.stride;
        for (int x = 0; x < buf.width && x < W; x++) {
            uint32_t px = 0xff000000u;
            if (x >= x0 && x < x0 + dw && y >= y0 && y < y0 + dh) {
                uint32_t gx = (uint32_t)((x - x0) / s), gy = (uint32_t)((y - y0) / s);
                const uint8_t *g = bd->pixels + (size_t)gy * bd->stride + (size_t)gx * 4; /* BGRA */
                px = 0xff000000u | (uint32_t)g[0] << 16 | (uint32_t)g[1] << 8 | g[2];  /* RGBA bytes */
            }
            row[x] = px;
        }
    }
    ANativeWindow_unlockAndPost(win);
}

static void *boot_screen_thread(void *unused) {
    (void)unused;
    while (!stopped && hv_vm_gpu_frames() == 0) {
        usleep(100000);
        HvBootDisplay bd;
        if (hv_vm_boot_display(&bd) != 0 || hv_vm_gpu_frames() != 0) continue;
        pthread_mutex_lock(&window_lock);
        if (window) draw_boot_screen(window, &bd);
        pthread_mutex_unlock(&window_lock);
    }
    return NULL;
}

static const char *str(JNIEnv *env, jstring s, char *out, size_t n) {
    if (!s) return NULL;
    const char *c = (*env)->GetStringUTFChars(env, s, NULL);
    snprintf(out, n, "%s", c);
    (*env)->ReleaseStringUTFChars(env, s, c);
    return out;
}

/* Starts the machine; null, or why it could not. stderr goes to `log` from here on, and what iBoot
   showed when the machine stops to boot-display.ppm beside it. `boot_args`: words added to the kernel's
   command line ("serial=3" puts the kernel's log on the UART, so in `log`). */
JNIEXPORT jstring JNICALL Java_dev_henge_android_Native_start(JNIEnv *env, jclass cls, jstring jrom, jstring jdisk, jstring jaux, jlong ecid,
                                                             jint ram_mb, jint cpus, jstring jcache, jstring jlog, jstring jboot_args,
                                                             jboolean net, jobjectArray jenv) {
    (void)cls;
    if (started) return NULL;
    char rom[1024], disk[1024], aux[1024], cache[1024], log[1024], boot_args[512] = "", err[256];
    str(env, jrom, rom, sizeof rom), str(env, jdisk, disk, sizeof disk), str(env, jaux, aux, sizeof aux);
    str(env, jcache, cache, sizeof cache), str(env, jlog, log, sizeof log), str(env, jboot_args, boot_args, sizeof boot_args);
    snprintf(files_dir, sizeof files_dir, "%s", log);
    char *slash = strrchr(files_dir, '/');
    if (slash) *slash = 0;
    else files_dir[0] = 0;
    int fd = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        dup2(fd, 1); /* the guest's UART (pl011) writes to stdout */
        dup2(fd, 2);
        close(fd);
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    /* Guest RAM as a memfd, which the GPU replayer maps again (devices/vmapple.c); the shader cache
       and scratch files in the app's cache. */
    setenv("HV_RAM_FILE", "memfd", 1);
    setenv("HV_RAM_NO_PREFAULT", "1", 1);
    setenv("HV_PVG_VK_CACHE", cache, 1);
    setenv("TMPDIR", cache, 1);
    /* The Mac's settings for the engine and the replayer, "NAME=value" each (HV_CURSOR_SCALE, ...). */
    for (jsize i = 0, n = jenv ? (*env)->GetArrayLength(env, jenv) : 0; i < n; i++) {
        jstring js = (jstring)(*env)->GetObjectArrayElement(env, jenv, i);
        char kv[512];
        if (str(env, js, kv, sizeof kv)) {
            char *eq = strchr(kv, '=');
            if (eq) {
                *eq = 0;
                setenv(kv, eq + 1, 1);
            }
        }
        (*env)->DeleteLocalRef(env, js);
    }
    if (hv_android_check_cpu(NULL)) {
        fprintf(stderr, "hengevm: this CPU lacks features the guest is told about:\n");
        hv_android_check_cpu(stderr);
    }
    HvVmConfig vc = {.rom = rom, .disk = disk, .aux = aux, .aux_offset = 16384, .ecid = (uint64_t)ecid,
                     .ram_mb = (uint64_t)ram_mb, .ncpus = cpus, .log = 1, .no_net = !net, .no_sound = 1};
    if (hv_vm_create(&vc, err, sizeof err) != 0) {
        fprintf(stderr, "hengevm: %s\n", err);
        return (*env)->NewStringUTF(env, err);
    }
    hv_vm_machine()->chain = 1; /* as the command-line tool runs it: translated blocks branch to each other */
    fprintf(stderr, "hengevm: %d CPUs, %d MB RAM, disk %s, kernel command line + \"%s\"\n", cpus, ram_mb, disk, boot_args);
    clock_gettime(CLOCK_MONOTONIC, &started_at);
    started = 1;
    hv_vm_start(1, on_machine_exit);
    hv_android_add_boot_args(boot_args);
    pthread_t t;
    if (pthread_create(&t, NULL, boot_screen_thread, NULL) == 0) pthread_detach(t);
    return NULL;
}

/* A new machine's files in dir: null, or why not. Its ECID is in its machine.json. */
JNIEXPORT jstring JNICALL Java_dev_henge_android_Native_makeMachine(JNIEnv *env, jclass cls, jstring jdir, jint disk_gb) {
    (void)cls;
    char dir[1024], err[512];
    str(env, jdir, dir, sizeof dir);
    uint64_t ecid;
    if (hv_android_make_machine(dir, (uint64_t)disk_gb, &ecid, err, sizeof err) != 0) return (*env)->NewStringUTF(env, err);
    return NULL;
}

/* The boot ROM (AVPBooter.vmapple2.bin) from Apple, a few MB out of a restore image (rom.c): true when
   it is there and checked. */
JNIEXPORT jboolean JNICALL Java_dev_henge_android_Native_fetchRom(JNIEnv *env, jclass cls, jstring jpath) {
    (void)cls;
    char path[1024];
    str(env, jpath, path, sizeof path);
    return hv_rom_fetch(path) == 0;
}

static volatile int install_step = -1;
static volatile double install_progress;

static void on_install_progress(int step, double p, void *user) {
    (void)user;
    install_step = step;
    install_progress = p;
    static int last = -1, lastpct = -1;
    int pct = (int)(p * 100);
    if (step != last || pct / 5 != lastpct / 5) {
        fprintf(stderr, "hengevm: install step %d %d%%\n", step, pct);
        last = step, lastpct = pct;
    }
}

/* Installs macOS from ipsw on a new machine (made by makeMachine): its ROM boots in DFU mode and the
   restore runs over its USB port, as Virtualization.framework's installer does. Null, or why it could
   not start; then installStep and installProgress follow it. This process runs no other machine. */
JNIEXPORT jstring JNICALL Java_dev_henge_android_Native_install(JNIEnv *env, jclass cls, jstring jrom, jstring jdisk, jstring jaux,
                                                               jlong ecid, jstring jipsw, jstring jwork, jint ram_mb, jint cpus,
                                                               jstring jlog) {
    (void)cls;
    if (started) return (*env)->NewStringUTF(env, "A machine has already run in this process.");
    char rom[1024], disk[1024], aux[1024], ipsw[1024], work[1024], log[1024], err[256];
    str(env, jrom, rom, sizeof rom), str(env, jdisk, disk, sizeof disk), str(env, jaux, aux, sizeof aux);
    str(env, jipsw, ipsw, sizeof ipsw), str(env, jwork, work, sizeof work), str(env, jlog, log, sizeof log);
    int fd = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        dup2(fd, 1);
        dup2(fd, 2);
        close(fd);
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    setenv("HV_RAM_FILE", "memfd", 1);
    setenv("HV_RAM_NO_PREFAULT", "1", 1);
    setenv("HV_WRITE_CACHE", "0", 1); /* the ~15 GB the restore writes: straight on (host/disk.c) */
    setenv("TMPDIR", work, 1);        /* the restore tools' scratch files */
    if (!getenv("HV_RESTORE_BOOT_ARGS")) setenv("HV_RESTORE_BOOT_ARGS", "serial=3 -v", 1); /* the restore kernel's log, in the log */
    mkdir(work, 0755);
    HvVmConfig vc = {.rom = rom, .disk = disk, .aux = aux, .aux_offset = 16384, .ecid = (uint64_t)ecid, .ram_mb = (uint64_t)ram_mb,
                     .ncpus = cpus, .log = 1, .installer = 1, .no_net = 1, .no_sound = 1};
    fprintf(stderr, "hengevm: installing %s with %d CPUs, %d MB RAM\n", ipsw, cpus, ram_mb);
    if (hv_vm_create(&vc, err, sizeof err) != 0) {
        fprintf(stderr, "hengevm: %s\n", err);
        return (*env)->NewStringUTF(env, err);
    }
    hv_vm_machine()->chain = 1;
    install_step = 0;
    install_progress = 0;
    if (hv_install_start(hv_vm_board()->vusb, ipsw, work, (uint64_t)ecid, on_install_progress, NULL) != 0)
        return (*env)->NewStringUTF(env, "The installer could not start.");
    clock_gettime(CLOCK_MONOTONIC, &started_at);
    started = 1;
    hv_vm_start(1, on_machine_exit);
    return NULL;
}

/* The install's step (HV_INSTALL_DONE when it finished, HV_INSTALL_FAILED when it failed, -1 before
   it started) and that step's progress, 0 to 1. */
JNIEXPORT jint JNICALL Java_dev_henge_android_Native_installStep(JNIEnv *env, jclass cls) {
    (void)env, (void)cls;
    return install_step;
}

JNIEXPORT jdouble JNICALL Java_dev_henge_android_Native_installProgress(JNIEnv *env, jclass cls) {
    (void)env, (void)cls;
    return install_progress;
}

JNIEXPORT jint JNICALL Java_dev_henge_android_Native_installDone(JNIEnv *env, jclass cls) {
    (void)env, (void)cls;
    return HV_INSTALL_DONE;
}

JNIEXPORT jint JNICALL Java_dev_henge_android_Native_installFailed(JNIEnv *env, jclass cls) {
    (void)env, (void)cls;
    return HV_INSTALL_FAILED;
}

/* For the app's status line: 0 not started, 1 starting (nothing drawn yet), 2 drawing, 3 stopped,
   4 stopped after the guest reported a panic, 5 the guest asked for a reset (the app starts the
   machine again, in a new process). */
JNIEXPORT jint JNICALL Java_dev_henge_android_Native_state(JNIEnv *env, jclass cls) {
    (void)env, (void)cls;
    if (!started) return 0;
    if (stopped) return reset_asked ? 5 : hv_vm_board() && hv_vm_board()->panic_events ? 4 : 3;
    return hv_vm_gpu_frames() ? 2 : 1;
}

/* Why the machine stopped, in a few words, or null while it runs. */
JNIEXPORT jstring JNICALL Java_dev_henge_android_Native_stopReason(JNIEnv *env, jclass cls) {
    (void)cls;
    if (!stopped) return NULL;
    char why[160];
    HvVmapple *b = hv_vm_board();
    snprintf(why, sizeof why, "%s after %.0f s%s", hv_vm_reason_name(stopped - 1), seconds_since_start(),
             b && b->panic_events ? ", the guest reported a panic" : "");
    return (*env)->NewStringUTF(env, why);
}

/* The app's surface for the display, or null when it goes away. Once this returns, the engine no
   longer draws to the window it had, so that one is released here. */
JNIEXPORT void JNICALL Java_dev_henge_android_Native_setSurface(JNIEnv *env, jclass cls, jobject surface) {
    (void)cls;
    ANativeWindow *next = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
    pthread_mutex_lock(&window_lock);
    hv_vm_set_display_layer(next);
    if (window) ANativeWindow_release(window);
    window = next;
    pthread_mutex_unlock(&window_lock);
}

JNIEXPORT void JNICALL Java_dev_henge_android_Native_key(JNIEnv *env, jclass cls, jint code, jboolean down) {
    (void)env, (void)cls;
    hv_vm_key((uint16_t)code, down);
}

JNIEXPORT void JNICALL Java_dev_henge_android_Native_mouseMove(JNIEnv *env, jclass cls, jint dx, jint dy) {
    (void)env, (void)cls;
    hv_vm_mouse_move(dx, dy);
}

JNIEXPORT void JNICALL Java_dev_henge_android_Native_mouseButton(JNIEnv *env, jclass cls, jint button, jboolean down) {
    (void)env, (void)cls;
    hv_vm_mouse_button(button, down);
}

JNIEXPORT void JNICALL Java_dev_henge_android_Native_wheel(JNIEnv *env, jclass cls, jint dy, jint dx) {
    (void)env, (void)cls;
    if (dy) hv_vm_mouse_wheel(dy);
    if (dx) hv_vm_mouse_hwheel(dx);
}

JNIEXPORT jboolean JNICALL Java_dev_henge_android_Native_running(JNIEnv *env, jclass cls) {
    (void)env, (void)cls;
    return started;
}

static void *power_release(void *unused) {
    (void)unused;
    usleep(200000);
    HvVmapple *b = hv_vm_board();
    if (b && b->gpio) hv_pl061_set_input(b->gpio, HV_PL061_POWER_PIN, 0);
    return NULL;
}

/* The power button (vmapple's GPIO pin 6, where macOS listens), held 200 ms: macOS asks whether to shut
   down, restart or sleep, as a Mac's own button does. */
JNIEXPORT void JNICALL Java_dev_henge_android_Native_powerButton(JNIEnv *env, jclass cls) {
    (void)env, (void)cls;
    HvVmapple *b = hv_vm_board();
    if (!started || stopped || !b || !b->gpio) return;
    hv_pl061_set_input(b->gpio, HV_PL061_POWER_PIN, 1);
    pthread_t t;
    if (pthread_create(&t, NULL, power_release, NULL) == 0) pthread_detach(t);
}

/* Stops the machine at once; on_machine_exit flushes the disks. */
JNIEXPORT void JNICALL Java_dev_henge_android_Native_stop(JNIEnv *env, jclass cls) {
    (void)env, (void)cls;
    if (started && !stopped) hv_vm_stop();
}

JNIEXPORT jlong JNICALL Java_dev_henge_android_Native_gpuFrames(JNIEnv *env, jclass cls) {
    (void)env, (void)cls;
    return started ? (jlong)hv_vm_gpu_frames() : 0;
}
