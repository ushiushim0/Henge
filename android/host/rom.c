/* Android: the virtual Mac's boot ROM (AVPBooter.vmapple2.bin), fetched from
   Apple as ios/Henge/BootROM.swift does: one ranged request into Apple's macOS
   14.6.1 restore image gets the one LZFSE block that holds the file (it is an
   APFS compressed file there: a resource fork of LZVN pieces), and its SHA-256
   says the right bytes came out. Nothing is decrypted. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "curl/curl.h"
#include "lzfse.h"
#include "lzvn_decode_base.h"
#include "mbedtls/sha256.h"
#include "rom.h"

#define ROM_URL "https://updates.cdn-apple.com/2024SummerFCS/fullrestores/062-52859/932E0A8F-6644-4759-82DA-F8FA8DEA806A/UniversalMac_14.6.1_23G93_Restore.ipsw"
#define BLOCK_OFFSET 5349700747ull
#define BLOCK_LENGTH 859848u
#define BLOCK_UNPACKED 1048576u
#define FORK_OFFSET 876544u
#define FORK_LENGTH 116335u
#define ROM_LENGTH 214904u
static const char rom_sha256[] = "fd4973e42e609751830df6f3dd2d2b2ad2309fe38f0ca0f5aba02dcbefe45f91";

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int genuine(const uint8_t *rom, size_t n) {
    if (n != ROM_LENGTH) return 0;
    uint8_t h[32];
    char hex[65];
    mbedtls_sha256(rom, n, h, 0);
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", h[i]);
    return !strcmp(hex, rom_sha256);
}

int hv_rom_unpack(const uint8_t *block, size_t len, uint8_t *rom) {
    if (len != BLOCK_LENGTH) return -1;
    uint8_t *whole = malloc(BLOCK_UNPACKED);
    void *scratch = malloc(lzfse_decode_scratch_size());
    int ok = 0;
    if (whole && scratch && lzfse_decode_buffer(whole, BLOCK_UNPACKED, block, len, scratch) == BLOCK_UNPACKED) {
        const uint8_t *fork = whole + FORK_OFFSET;
        uint32_t table = le32(fork);
        ok = table >= 8 && table % 4 == 0 && table <= FORK_LENGTH;
        size_t out = 0;
        for (uint32_t piece = 0; ok && piece < table / 4 - 1; piece++) {
            uint32_t start = le32(fork + piece * 4), end = le32(fork + piece * 4 + 4);
            size_t want = ROM_LENGTH - piece * 65536u < 65536u ? ROM_LENGTH - piece * 65536u : 65536u;
            if (start >= end || end > FORK_LENGTH || piece * 65536u >= ROM_LENGTH) { ok = 0; break; }
            if (fork[start] == 0x06) { /* stored as it is */
                if (end - start - 1 != want) { ok = 0; break; }
                memcpy(rom + out, fork + start + 1, want);
            } else {
                lzvn_decoder_state s;
                memset(&s, 0, sizeof s);
                s.src = fork + start, s.src_end = fork + end;
                s.dst = s.dst_begin = rom + out, s.dst_end = rom + out + want;
                lzvn_decode(&s);
                if ((size_t)(s.dst - (rom + out)) != want) { ok = 0; break; }
            }
            out += want;
        }
        ok = ok && out == ROM_LENGTH && genuine(rom, out);
    }
    free(whole);
    free(scratch);
    return ok ? 0 : -1;
}

typedef struct {
    uint8_t *p;
    size_t n, cap;
} Buf;

static size_t collect(char *ptr, size_t size, size_t nmemb, void *user) {
    Buf *b = user;
    size_t k = size * nmemb;
    if (b->n + k > b->cap) return 0;
    memcpy(b->p + b->n, ptr, k);
    b->n += k;
    return k;
}

int hv_rom_fetch(const char *out_path) {
    Buf b = {malloc(BLOCK_LENGTH), 0, BLOCK_LENGTH};
    uint8_t *rom = malloc(ROM_LENGTH);
    char range[64], err[CURL_ERROR_SIZE] = "";
    snprintf(range, sizeof range, "Range: bytes=%llu-%llu", BLOCK_OFFSET, BLOCK_OFFSET + BLOCK_LENGTH - 1);
    int rc = -1;
    for (int attempt = 0; attempt < 3 && rc != 0; attempt++) {
        b.n = 0;
        CURL *c = curl_easy_init();
        struct curl_slist *h = curl_slist_append(NULL, range);
        curl_easy_setopt(c, CURLOPT_URL, ROM_URL);
        curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, collect);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(c, CURLOPT_ERRORBUFFER, err);
        CURLcode r = curl_easy_perform(c);
        long code = 0;
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
        curl_slist_free_all(h);
        curl_easy_cleanup(c);
        if (r != CURLE_OK || code != 206 || b.n != BLOCK_LENGTH) {
            fprintf(stderr, "hengevm: boot ROM: HTTP %ld, %zu bytes (%s)\n", code, b.n, err);
            continue;
        }
        if (hv_rom_unpack(b.p, b.n, rom) != 0) {
            fprintf(stderr, "hengevm: boot ROM: Apple's block did not hold the expected ROM\n");
            break;
        }
        FILE *f = fopen(out_path, "wb");
        if (f && fwrite(rom, 1, ROM_LENGTH, f) == ROM_LENGTH && fclose(f) == 0) rc = 0;
        else perror(out_path);
    }
    free(b.p);
    free(rom);
    return rc;
}

/* Debugging: any LZFSE file (an IM4P payload such as a device tree starts "bvx2") to its bytes. */
int hv_lzfse_decode_file(const char *in_path, const char *out_path) {
    FILE *f = fopen(in_path, "rb");
    if (!f) return perror(in_path), -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *in = malloc((size_t)n);
    if (!in || fread(in, 1, (size_t)n, f) != (size_t)n) return fclose(f), free(in), -1;
    fclose(f);
    size_t cap = (size_t)n * 32 + (1u << 20);
    uint8_t *out = malloc(cap);
    void *scratch = malloc(lzfse_decode_scratch_size());
    size_t got = out && scratch ? lzfse_decode_buffer(out, cap, in, (size_t)n, scratch) : 0;
    int rc = -1;
    if (got && got < cap && (f = fopen(out_path, "wb"))) {
        rc = fwrite(out, 1, got, f) == got && fclose(f) == 0 ? 0 : -1;
        fprintf(stderr, "hengevm: %zu bytes to %zu\n", (size_t)n, got);
    }
    free(in), free(out), free(scratch);
    return rc;
}

int hv_rom_unpack_file(const char *block_path, const char *out_path) {
    FILE *f = fopen(block_path, "rb");
    if (!f) return perror(block_path), -1;
    uint8_t *block = malloc(BLOCK_LENGTH + 1), *rom = malloc(ROM_LENGTH);
    size_t n = fread(block, 1, BLOCK_LENGTH + 1, f);
    fclose(f);
    int rc = hv_rom_unpack(block, n, rom);
    if (rc == 0) {
        f = fopen(out_path, "wb");
        rc = f && fwrite(rom, 1, ROM_LENGTH, f) == ROM_LENGTH && fclose(f) == 0 ? 0 : -1;
    } else {
        fprintf(stderr, "hengevm: %s is not the expected block\n", block_path);
    }
    free(block);
    free(rom);
    return rc;
}
