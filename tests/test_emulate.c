/* core/emulate.c against the hardware: each instruction it does, run natively
   (on a CPU that has it) and through hv_emulate on the same registers, FPCR and
   flags, with ordinary and awkward values (NaNs, infinities, subnormals, signed
   zeros, the edges of the integer ranges). Registers, NZCV and FPSR must agree. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "emulate.h"

/* What a stub loads and stores: x1, x2, NZCV, FPSR, FPCR, v0..v3. */
typedef struct {
    uint64_t x1, x2, nzcv, fpsr, fpcr, pad;
    uint64_t v[4][2];
} State;

#ifdef __APPLE__
#define SYM "_"
#define FUNC(k) ""
#else
#define SYM ""
#define FUNC(k) ".type stub_" #k ",%function\n"
#endif
#define STUB(k, enc)                                                                                            \
    void stub_##k(State *s);                                                                                    \
    __asm__(".text\n.p2align 2\n.globl " SYM "stub_" #k "\n" FUNC(k) SYM "stub_" #k ":\n"                         \
            "mrs x9, fpcr\n ldr x10, [x0, #32]\n msr fpcr, x10\n ldr x10, [x0, #24]\n msr fpsr, x10\n"           \
            "ldr x10, [x0, #16]\n msr nzcv, x10\n ldp x1, x2, [x0]\n ldp q0, q1, [x0, #48]\n ldp q2, q3, [x0, #80]\n" \
            ".inst " #enc "\n"                                                                                  \
            "stp x1, x2, [x0]\n mrs x10, nzcv\n str x10, [x0, #16]\n mrs x10, fpsr\n str x10, [x0, #24]\n"         \
            "stp q0, q1, [x0, #48]\n stp q2, q3, [x0, #80]\n msr fpcr, x9\n ret\n");

typedef struct {
    uint32_t insn, feature;
    const char *name;
    void (*run)(State *);
} Case;

#include "emulate_cases.h"

static HvCpu cpu;

static void emulated(uint32_t insn, State *s) {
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

static uint64_t rng = 0x9e3779b97f4a7c15ull;
static uint64_t rnd(void) {
    rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
    return rng;
}

/* A 64-bit lane: random bits, or doubles, floats or halves picked from the awkward ones. */
static uint64_t lane(void) {
    static const uint64_t d[] = {0, 0x8000000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull,
                                 0x7ff8000000000001ull, 0x7ff0000000000001ull, 0x0000000000000001ull, 0x800fffffffffffffull,
                                 0x3ff0000000000000ull, 0xbff8000000000000ull, 0x41dfffffffc00000ull, 0xc1e0000000000000ull,
                                 0xc1e0000000100000ull, 0x41e0000000000000ull, 0x43e0000000000000ull, 0xc3e0000000000000ull,
                                 0x4330000000000001ull, 0x3fe0000000000000ull, 0xbfe0000000000000ull, 0x4004000000000000ull,
                                 0x41f0000000000000ull, 0xc202a05f20000000ull, 0x7fefffffffffffffull, 0x3fefffffffffffffull};
    static const uint32_t f[] = {0, 0x80000000u, 0x7f800000u, 0xff800000u, 0x7fc00001u, 0x7f800001u, 0x00000001u,
                                 0x807fffffu, 0x3f800000u, 0xbfc00000u, 0x4effffffu, 0xcf000000u, 0xcf000001u, 0x4f000000u,
                                 0x5f000000u, 0xdf000000u, 0x3f000000u, 0xbf000000u, 0x40200000u, 0x4b000001u, 0x7f7fffffu};
    static const uint16_t h[] = {0, 0x8000, 0x7c00, 0xfc00, 0x7e01, 0x7c01, 0x0001, 0x83ff,
                                 0x3c00, 0xbe00, 0x7bff, 0x3800, 0x4500, 0xc248, 0x0400, 0x3555};
    switch (rnd() % 5) {
    case 0: return rnd();
    case 1: return d[rnd() % (sizeof d / sizeof *d)];
    case 2: return f[rnd() % (sizeof f / sizeof *f)] | (uint64_t)f[rnd() % (sizeof f / sizeof *f)] << 32;
    case 3: {
        uint64_t x = 0;
        for (int k = 0; k < 4; k++) x |= (uint64_t)h[rnd() % (sizeof h / sizeof *h)] << (16 * k);
        return x;
    }
    default: { /* a modest double, sometimes integral */
        double v = (double)(int64_t)(rnd() % 20000000001ull - 10000000000ll) / (double)(1 << (rnd() % 8));
        uint64_t b;
        memcpy(&b, &v, 8);
        return b;
    }
    }
}

int main(void) {
    uint32_t lack = hv_host_missing();
    static const uint64_t fpcrs[] = {0, 1u << 22, 2u << 22, 3u << 22, 1u << 24, 1u << 25, 1u << 24 | 1u << 25 | 1u << 19};
    int failures = 0, ran = 0, skipped = 0;
    for (size_t k = 0; k < sizeof cases / sizeof *cases; k++) {
        const Case *c = &cases[k];
        if (hv_emul_feature(c->insn) != c->feature) {
            printf("FAIL %s %08x: decoded as feature %x, not %x\n", c->name, c->insn, hv_emul_feature(c->insn), c->feature);
            failures++;
            continue;
        }
        if (lack & c->feature) {
            skipped++;
            continue;
        }
        int bad = 0;
        for (int t = 0; t < 3000 && bad < 3; t++) {
            State in = {0}, a, b;
            in.x1 = rnd(), in.x2 = rnd() % 3 ? lane() : rnd() & 0x1ff, in.nzcv = (rnd() & 15) << 28;
            in.fpcr = fpcrs[t % (sizeof fpcrs / sizeof *fpcrs)];
            for (int r = 0; r < 4; r++) in.v[r][0] = lane(), in.v[r][1] = lane();
            a = in, b = in;
            c->run(&a);
            emulated(c->insn, &b);
            if (memcmp(&a, &b, sizeof a)) {
                printf("FAIL %s %08x fpcr %llx\n  in   x2 %016llx nzcv %llx v1 %016llx%016llx v2 %016llx%016llx v0 %016llx%016llx v3 %016llx%016llx\n",
                       c->name, c->insn, (unsigned long long)in.fpcr, (unsigned long long)in.x2, (unsigned long long)in.nzcv,
                       (unsigned long long)in.v[1][1], (unsigned long long)in.v[1][0], (unsigned long long)in.v[2][1],
                       (unsigned long long)in.v[2][0], (unsigned long long)in.v[0][1], (unsigned long long)in.v[0][0],
                       (unsigned long long)in.v[3][1], (unsigned long long)in.v[3][0]);
                const State *s2[2] = {&a, &b};
                for (int w = 0; w < 2; w++)
                    printf("  %s x1 %016llx nzcv %llx fpsr %llx v0 %016llx%016llx%s\n", w ? "emul" : "cpu ",
                           (unsigned long long)s2[w]->x1, (unsigned long long)s2[w]->nzcv, (unsigned long long)s2[w]->fpsr,
                           (unsigned long long)s2[w]->v[0][1], (unsigned long long)s2[w]->v[0][0], s2[w]->pad ? " (refused)" : "");
                bad++;
            }
        }
        failures += bad != 0;
        ran++;
    }
    printf("test_emulate: %d instructions, %d failures, %d skipped (this CPU lacks them)\n", ran, failures, skipped);
    return failures != 0;
}
