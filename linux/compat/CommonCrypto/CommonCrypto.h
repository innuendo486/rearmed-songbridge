// Apple's <CommonCrypto/CommonCrypto.h> for Linux: what the mod uses of it (linux/compat.c). AES on whole blocks, each
// on its own (ECB, the one form the sources call it in: the streams around it are theirs), MD5 of a name, SHA-256 in
// steps. Anything else is refused with kCCUnimplemented.
#ifndef SB_COMPAT_COMMONCRYPTO_H
#define SB_COMPAT_COMMONCRYPTO_H

#include <stddef.h>
#include <stdint.h>

typedef int32_t CCCryptorStatus;
enum { kCCSuccess = 0, kCCParamError = -4300, kCCBufferTooSmall = -4301, kCCUnimplemented = -4305 };
typedef uint32_t CCOperation;
enum { kCCEncrypt = 0, kCCDecrypt = 1 };
typedef uint32_t CCAlgorithm;
enum { kCCAlgorithmAES128 = 0, kCCAlgorithmAES = 0 };
typedef uint32_t CCOptions;
enum { kCCOptionPKCS7Padding = 1, kCCOptionECBMode = 2 };

CCCryptorStatus CCCrypt(CCOperation op, CCAlgorithm alg, CCOptions options, const void *key, size_t key_length, const void *iv,
                        const void *in, size_t in_length, void *out, size_t out_room, size_t *moved);

typedef uint32_t CC_LONG;
#define CC_MD5_DIGEST_LENGTH 16
#define CC_SHA256_DIGEST_LENGTH 32

// The MD5 of data[0..len) into md (16 bytes), which it returns
unsigned char *CC_MD5(const void *data, CC_LONG len, unsigned char *md);

typedef struct {
  uint32_t h[8];
  uint64_t length;  // bytes so far
  uint8_t part[64];
  uint32_t used;
} CC_SHA256_CTX;
int CC_SHA256_Init(CC_SHA256_CTX *c);
int CC_SHA256_Update(CC_SHA256_CTX *c, const void *data, CC_LONG len);
int CC_SHA256_Final(unsigned char *md, CC_SHA256_CTX *c);
unsigned char *CC_SHA256(const void *data, CC_LONG len, unsigned char *md);

#endif
