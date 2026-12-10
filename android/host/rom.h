/* Android: the boot ROM from Apple's restore image (see rom.c). */
#ifndef HENGE_ANDROID_ROM_H
#define HENGE_ANDROID_ROM_H
#include <stddef.h>
#include <stdint.h>
/* The one compressed block (859848 bytes) to the ROM (214904 bytes), checked. 0 or -1. */
int hv_rom_unpack(const uint8_t *block, size_t len, uint8_t *rom);
/* Fetch the block from Apple over HTTPS and write the checked ROM to out_path. 0 or -1. */
int hv_rom_fetch(const char *out_path);
/* The same from a block already downloaded (curl -r on a PC). */
int hv_rom_unpack_file(const char *block_path, const char *out_path);
/* Debugging: an LZFSE file to its bytes. 0 or -1. */
int hv_lzfse_decode_file(const char *in_path, const char *out_path);
#endif
