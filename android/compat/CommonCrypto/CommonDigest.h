/* Android: CC_SHA256 (devices/metallib.c, host/main.c), on mbedtls. See compat.c. */
#ifndef HENGE_ANDROID_COMMONDIGEST_H
#define HENGE_ANDROID_COMMONDIGEST_H
#include <stdint.h>
typedef uint32_t CC_LONG;
#define CC_SHA256_DIGEST_LENGTH 32
unsigned char *CC_SHA256(const void *data, CC_LONG len, unsigned char *md);
#endif
