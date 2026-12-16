/* Inputs for checking core/emulate.c, the same on every phone: tests/gen_emul_golden.c runs each
   instruction on a CPU that has it and records a hash of the results (emul_golden.h); diag.c runs
   hv_emulate on the same inputs on a phone without it and compares. Each case starts from its own
   seed, so adding cases does not change the others' inputs. */
#ifndef HAMACHI_EMUL_VECTORS_H
#define HAMACHI_EMUL_VECTORS_H

#include <stdint.h>
#include <string.h>

#define EMUL_TRIALS 64

/* What a stub loads and stores: x1, x2, NZCV, FPSR, FPCR, v0..v3 (tests/test_emulate.c's State). */
typedef struct {
    uint64_t x1, x2, nzcv, fpsr, fpcr, pad;
    uint64_t v[4][2];
} EmulState;

typedef struct {
    uint64_t s;
} EmulRng;

static inline uint64_t emul_rnd(EmulRng *r) {
    r->s ^= r->s << 13, r->s ^= r->s >> 7, r->s ^= r->s << 17;
    return r->s;
}

/* A 64-bit lane: random bits, or doubles, floats or halves picked from the awkward ones. */
static inline uint64_t emul_lane(EmulRng *r) {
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
    switch (emul_rnd(r) % 5) {
    case 0: return emul_rnd(r);
    case 1: return d[emul_rnd(r) % (sizeof d / sizeof *d)];
    case 2: {
        uint64_t lo = f[emul_rnd(r) % (sizeof f / sizeof *f)];
        return lo | (uint64_t)f[emul_rnd(r) % (sizeof f / sizeof *f)] << 32;
    }
    case 3: {
        uint64_t x = 0;
        for (int k = 0; k < 4; k++) x |= (uint64_t)h[emul_rnd(r) % (sizeof h / sizeof *h)] << (16 * k);
        return x;
    }
    default: { /* a modest integer, as a double scaled by a power of two: built from bits, not the FPU */
        int64_t n = (int64_t)(emul_rnd(r) % 20000000001ull) - 10000000000ll;
        unsigned sh = (unsigned)(emul_rnd(r) % 8);
        if (n == 0) return 0;
        uint64_t sign = n < 0 ? 1ull << 63 : 0, m = (uint64_t)(n < 0 ? -n : n);
        int top = 63 - __builtin_clzll(m);
        uint64_t frac = (m << (63 - top)) << 1 >> 12; /* exact: the integer has at most 35 bits */
        return sign | (uint64_t)(1023 + top - (int)sh) << 52 | frac;
    }
    }
}

static const uint64_t emul_fpcrs[] = {0, 1u << 22, 2u << 22, 3u << 22, 1u << 24, 1u << 25, 1u << 24 | 1u << 25 | 1u << 19};

/* Trial t's input for case k. */
static inline void emul_input(EmulRng *r, int t, EmulState *in) {
    memset(in, 0, sizeof *in);
    in->x1 = emul_rnd(r);
    in->x2 = emul_rnd(r) % 3 ? emul_lane(r) : emul_rnd(r) & 0x1ff;
    in->nzcv = (emul_rnd(r) & 15) << 28;
    in->fpcr = emul_fpcrs[t % (sizeof emul_fpcrs / sizeof *emul_fpcrs)];
    for (int k = 0; k < 4; k++) {
        in->v[k][0] = emul_lane(r);
        in->v[k][1] = emul_lane(r);
    }
}

static inline EmulRng emul_seed(uint32_t insn) {
    EmulRng r = {0x9e3779b97f4a7c15ull ^ ((uint64_t)insn * 0xff51afd7ed558ccdull)};
    if (!r.s) r.s = 1;
    return r;
}

/* Folds one result into h (FNV-1a over its bytes, pad left out: it only marks a refusal). */
static inline uint64_t emul_hash(uint64_t h, const EmulState *s) {
    const uint64_t w[] = {s->x1, s->x2, s->nzcv, s->fpsr, s->v[0][0], s->v[0][1], s->v[1][0],
                          s->v[1][1], s->v[2][0], s->v[2][1], s->v[3][0], s->v[3][1]};
    const unsigned char *p = (const unsigned char *)w;
    for (size_t k = 0; k < sizeof w; k++) h = (h ^ p[k]) * 0x100000001b3ull;
    return h;
}

#define EMUL_HASH0 0xcbf29ce484222325ull

#endif
