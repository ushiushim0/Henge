/* Android: what the Apple headers in android/compat stand for, and the checks a
   process makes once before the engine runs. Linked into every Android binary. */
#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include <malloc.h>
#include <stdio.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>

#include "CommonCrypto/CommonCryptor.h"
#include "CommonCrypto/CommonDigest.h"
#include "mach/mach_time.h"
#include "mbedtls/aes.h"
#include "mbedtls/sha256.h"
#include "android_host.h"

#ifndef HWCAP2_FRINT
#define HWCAP2_FRINT (1 << 8)
#endif

/* ---- The clock (mach/mach_time.h) ---- */

uint64_t hv_android_cnt_mult = 1ull << 32;
uint64_t hv_android_cnt_freq = 24000000;

/* Before main, and before any constructor that might read the clock (priority 101 runs first). */
__attribute__((constructor(101))) static void hv_android_init(void) {
    uint64_t f;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    if (f == 0) f = 19200000; /* firmware left it unset: what Qualcomm's timer runs at */
    hv_android_cnt_freq = f;
    hv_android_cnt_mult = (uint64_t)(((unsigned __int128)24000000 << 32) / f);
    /* Heap pointers carry a tag in their top byte on Android (TBI); the engine
       packs host pointers into words of its own, so it takes untagged ones. */
#ifdef M_BIONIC_SET_HEAP_TAGGING_LEVEL
    mallopt(M_BIONIC_SET_HEAP_TAGGING_LEVEL, M_HEAP_TAGGING_LEVEL_NONE);
#endif
}

/* ---- The CPU: what the guest is told it has (core/sysreg.c's ID registers)
   must exist here, as translated code runs the guest's instructions as they are. */

typedef struct {
    const char *name;
    int hwcap2;
    unsigned long bit;
} Feature;

static const Feature features[] = {
    {"fp/asimd", 0, HWCAP_FP | HWCAP_ASIMD},
    {"fp16 (FPHP, ASIMDHP)", 0, HWCAP_FPHP | HWCAP_ASIMDHP},
    {"aes+pmull", 0, HWCAP_AES | HWCAP_PMULL},
    {"sha1", 0, HWCAP_SHA1},
    {"sha2", 0, HWCAP_SHA2},
    {"sha512", 0, HWCAP_SHA512},
    {"sha3", 0, HWCAP_SHA3},
    {"crc32", 0, HWCAP_CRC32},
    {"lse atomics", 0, HWCAP_ATOMICS},
    {"rdm", 0, HWCAP_ASIMDRDM},
    {"dotprod", 0, HWCAP_ASIMDDP},
    {"fhm", 0, HWCAP_ASIMDFHM},
    {"flagm", 0, HWCAP_FLAGM},
    {"dpb (dc cvap)", 0, HWCAP_DCPOP},
    {"jscvt", 0, HWCAP_JSCVT},
    {"fcma", 0, HWCAP_FCMA},
    {"lrcpc", 0, HWCAP_LRCPC},
    {"lrcpc2 (ilrcpc)", 0, HWCAP_ILRCPC},
    {"frintts", 1, HWCAP2_FRINT},
    {"sb", 0, HWCAP_SB},
};

int hv_android_check_cpu(FILE *report) {
    unsigned long h1 = getauxval(AT_HWCAP), h2 = getauxval(AT_HWCAP2);
    int missing = 0;
    for (size_t i = 0; i < sizeof features / sizeof *features; i++) {
        unsigned long have = features[i].hwcap2 ? h2 : h1;
        int ok = (have & features[i].bit) == features[i].bit;
        if (!ok) missing++;
        if (report) fprintf(report, "  %-22s %s\n", features[i].name, ok ? "yes" : "MISSING");
    }
    if (report) {
        uint64_t midr = 0, dczid, ctr;
        __asm__ volatile("mrs %0, dczid_el0" : "=r"(dczid));
        __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
        if (h1 & HWCAP_CPUID) __asm__ volatile("mrs %0, midr_el1" : "=r"(midr)); /* trapped and emulated by Linux */
        fprintf(report, "  counter %llu Hz (x%.4f to 24 MHz), dczid %llx, ctr %llx, midr %llx, hwcap %lx hwcap2 %lx\n",
                (unsigned long long)hv_android_cnt_freq, (double)hv_android_cnt_mult / 4294967296.0,
                (unsigned long long)dczid, (unsigned long long)ctr, (unsigned long long)midr, h1, h2);
    }
    return missing;
}

/* ---- Darwin's compare-and-wait (core/machine.c, HV_SYNC_WAIT), on a futex ---- */

#define UL_COMPARE_AND_WAIT 1u
#define ULF_WAKE_ALL 0x100u
#define ULF_NO_ERRNO 0x1000000u

int __ulock_wait(uint32_t operation, void *addr, uint64_t value, uint32_t timeout_us);
int __ulock_wake(uint32_t operation, void *addr, uint64_t wake_value);

int __ulock_wait(uint32_t operation, void *addr, uint64_t value, uint32_t timeout_us) {
    struct timespec ts = {(time_t)(timeout_us / 1000000), (long)(timeout_us % 1000000) * 1000};
    long r = syscall(SYS_futex, addr, FUTEX_WAIT_PRIVATE, (uint32_t)value, timeout_us ? &ts : NULL, NULL, 0);
    if (r == 0) return 0;
    return operation & ULF_NO_ERRNO ? -errno : -1;
}

int __ulock_wake(uint32_t operation, void *addr, uint64_t wake_value) {
    (void)wake_value;
    long r = syscall(SYS_futex, addr, FUTEX_WAKE_PRIVATE, (operation & ULF_WAKE_ALL) ? INT_MAX : 1, NULL, NULL, 0);
    if (r >= 0) return 0;
    return operation & ULF_NO_ERRNO ? -errno : -1;
}

/* ---- CommonCrypto ---- */

CCCryptorStatus CCCrypt(CCOperation op, CCAlgorithm alg, CCOptions options, const void *key, size_t keyLength,
                        const void *iv, const void *dataIn, size_t dataInLength, void *dataOut, size_t dataOutAvailable,
                        size_t *dataOutMoved) {
    if (dataOutMoved) *dataOutMoved = 0;
    if (alg != kCCAlgorithmAES || (options & kCCOptionPKCS7Padding)) return kCCUnimplemented;
    if ((keyLength != 16 && keyLength != 24 && keyLength != 32) || dataInLength % 16 || dataOutAvailable < dataInLength)
        return kCCParamError;
    mbedtls_aes_context ctx;
    mbedtls_aes_init(&ctx);
    int rc = op == kCCEncrypt ? mbedtls_aes_setkey_enc(&ctx, key, (unsigned)keyLength * 8)
                              : mbedtls_aes_setkey_dec(&ctx, key, (unsigned)keyLength * 8);
    int mode = op == kCCEncrypt ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT;
    if (rc == 0) {
        if (options & kCCOptionECBMode) {
            for (size_t at = 0; at < dataInLength && rc == 0; at += 16)
                rc = mbedtls_aes_crypt_ecb(&ctx, mode, (const unsigned char *)dataIn + at, (unsigned char *)dataOut + at);
        } else {
            unsigned char chain[16] = {0};
            if (iv) memcpy(chain, iv, 16);
            rc = mbedtls_aes_crypt_cbc(&ctx, mode, dataInLength, chain, dataIn, dataOut);
        }
    }
    mbedtls_aes_free(&ctx);
    if (rc != 0) return kCCParamError;
    if (dataOutMoved) *dataOutMoved = dataInLength;
    return kCCSuccess;
}

unsigned char *CC_SHA256(const void *data, CC_LONG len, unsigned char *md) {
    return mbedtls_sha256(data, len, md, 0) == 0 ? md : NULL;
}
