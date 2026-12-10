/* A new virtual Mac's files, as the iOS app makes them (Installer.swift): a sparse disk, a blank
   auxiliary storage, and a random ECID, which the boot chain is personalized for. The command-line
   tool (--make-machine) and the app (Native.makeMachine) share it. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

#include "android_host.h"

/* VZMacAuxiliaryStorage's new file: a 24-byte header, the rest zero (32 MB + 16 KB). As ios/Henge/Native/henge-vm.c. */
int hv_android_make_aux(const char *path) {
    static const unsigned char header[24] = {0xa5, 0xd5, 0xb3, 0xfe, 0x97, 0xad, 0x1d, 0x27, 1, 0, 0, 0, 0, 0, 0, 0,
                                             1, 0, 0, 0, 0, 0, 0, 0};
    int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return -1;
    int ok = write(fd, header, sizeof header) == (ssize_t)sizeof header && ftruncate(fd, 33570816) == 0;
    close(fd);
    return ok ? 0 : -1;
}

int hv_android_make_machine(const char *dir, uint64_t disk_gb, uint64_t *ecid_out, char *err, size_t errlen) {
    char path[1024];
    if (mkdir(dir, 0755) != 0 && errno != EEXIST) return snprintf(err, errlen, "%s: %s", dir, strerror(errno)), -1;
    snprintf(path, sizeof path, "%s/disk.img", dir);
    int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return snprintf(err, errlen, "%s: %s", path, strerror(errno)), -1;
    if (ftruncate(fd, (off_t)(disk_gb << 30)) != 0) {
        snprintf(err, errlen, "%s: %s", path, strerror(errno));
        close(fd);
        return -1;
    }
    close(fd);
    snprintf(path, sizeof path, "%s/auxiliary.bin", dir);
    if (hv_android_make_aux(path) != 0) return snprintf(err, errlen, "%s: %s", path, strerror(errno)), -1;
    uint64_t r = 0;
    if (getrandom(&r, sizeof r, 0) != sizeof r) return snprintf(err, errlen, "no random numbers: %s", strerror(errno)), -1;
    uint64_t ecid = (1ull << 40) + r % ((1ull << 62) - (1ull << 40));
    snprintf(path, sizeof path, "%s/machine.json", dir);
    FILE *f = fopen(path, "w");
    if (!f) return snprintf(err, errlen, "%s: %s", path, strerror(errno)), -1;
    fprintf(f, "{\"ecid\": %llu, \"seed\": 0}\n", (unsigned long long)ecid);
    fclose(f);
    fprintf(stderr, "hengevm: new machine in %s: %llu GB disk, ECID %llu\n", dir, (unsigned long long)disk_gb,
            (unsigned long long)ecid);
    if (ecid_out) *ecid_out = ecid;
    return 0;
}
