/* Android: the part of Apple's CommonCrypto the engine uses (devices/aes.c: one-shot
   AES, ECB or CBC, no padding), on mbedtls (third_party/mbedtls). See compat.c. */
#ifndef HENGE_ANDROID_COMMONCRYPTOR_H
#define HENGE_ANDROID_COMMONCRYPTOR_H
#include <stddef.h>
#include <stdint.h>

typedef int32_t CCCryptorStatus;
typedef uint32_t CCOperation, CCAlgorithm, CCOptions;
enum { kCCSuccess = 0, kCCParamError = -4300, kCCUnimplemented = -4305 };
enum { kCCEncrypt = 0, kCCDecrypt = 1 };
enum { kCCAlgorithmAES = 0, kCCAlgorithmAES128 = 0 };
enum { kCCOptionPKCS7Padding = 1, kCCOptionECBMode = 2 };
enum { kCCBlockSizeAES128 = 16, kCCKeySizeAES128 = 16, kCCKeySizeAES192 = 24, kCCKeySizeAES256 = 32 };

CCCryptorStatus CCCrypt(CCOperation op, CCAlgorithm alg, CCOptions options, const void *key, size_t keyLength,
                        const void *iv, const void *dataIn, size_t dataInLength, void *dataOut, size_t dataOutAvailable,
                        size_t *dataOutMoved);
#endif
