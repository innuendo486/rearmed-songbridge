// linux/compat.c against the standards' own examples: AES-256 (FIPS 197, C.3), MD5 (RFC 1321, A.5), SHA-256 (FIPS
// 180-2's examples, whole and in steps of every length), and mergesort keeping equal elements in their order.
//   linux/test.sh builds and runs it
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <CommonCrypto/CommonCrypto.h>

static int failed;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); failed = 1; } } while (0)

static void hex(const unsigned char *b, size_t n, char *out) {
  for (size_t i = 0; i < n; i++) sprintf(out + 2 * i, "%02x", b[i]);
}

static int md5_is(const char *text, const char *want) {
  unsigned char d[16];
  char h[33];
  CC_MD5(text, (CC_LONG)strlen(text), d);
  hex(d, 16, h);
  return !strcmp(h, want);
}

static int sha_is(const void *data, size_t n, const char *want) {
  unsigned char d[32];
  char h[65];
  CC_SHA256(data, (CC_LONG)n, d);
  hex(d, 32, h);
  if (strcmp(h, want)) return 0;
  for (size_t step = 1; step <= 130 && step <= n + 1; step++) {  // the same in pieces of every length
    CC_SHA256_CTX c;
    CC_SHA256_Init(&c);
    for (size_t at = 0; at < n; at += step) CC_SHA256_Update(&c, (const char *)data + at, (CC_LONG)(n - at < step ? n - at : step));
    CC_SHA256_Final(d, &c);
    hex(d, 32, h);
    if (strcmp(h, want)) return 0;
  }
  return 1;
}

typedef struct {
  int key, order;
} item;
static int by_key(const void *a, const void *b) { return ((const item *)a)->key - ((const item *)b)->key; }

int main(void) {
  // AES-256: FIPS 197, appendix C.3
  unsigned char key[32], plain[16], out[32], back[32];
  for (int i = 0; i < 32; i++) key[i] = (unsigned char)i;
  for (int i = 0; i < 16; i++) plain[i] = (unsigned char)(i * 0x11);
  size_t moved = 0;
  char h[65];
  CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, key, 32, 0, plain, 16, out, 16, &moved) == kCCSuccess && moved == 16);
  hex(out, 16, h);
  CHECK(!strcmp(h, "8ea2b7ca516745bfeafc49904b496089"));
  CHECK(CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionECBMode, key, 32, 0, out, 16, back, 16, &moved) == kCCSuccess);
  CHECK(!memcmp(back, plain, 16));
  memcpy(back, plain, 16);  // in place
  CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, key, 32, 0, back, 16, back, 16, &moved) == kCCSuccess);
  CHECK(!memcmp(back, out, 16));
  // what is refused: a part of a block, too little room, another mode
  CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, key, 32, 0, plain, 15, out, 32, &moved) == kCCParamError);
  CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, key, 32, 0, plain, 16, out, 8, &moved) == kCCBufferTooSmall);
  CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionPKCS7Padding, key, 32, 0, plain, 16, out, 32, &moved) == kCCUnimplemented);

  // MD5: RFC 1321, A.5
  CHECK(md5_is("", "d41d8cd98f00b204e9800998ecf8427e"));
  CHECK(md5_is("a", "0cc175b9c0f1b6a831c399e269772661"));
  CHECK(md5_is("abc", "900150983cd24fb0d6963f7d28e17f72"));
  CHECK(md5_is("message digest", "f96b697d7cb7938d525a2f31aaf161d0"));
  CHECK(md5_is("abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b"));
  CHECK(md5_is("12345678901234567890123456789012345678901234567890123456789012345678901234567890",
               "57edf4a22be3c955ac49da2e2107b67a"));

  // SHA-256: FIPS 180-2's examples, and a million a's
  CHECK(sha_is("", 0, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
  CHECK(sha_is("abc", 3, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
  const char *two = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  CHECK(sha_is(two, strlen(two), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
  char *million = malloc(1000000);
  memset(million, 'a', 1000000);
  unsigned char d[32];
  CC_SHA256(million, 1000000, d);
  hex(d, 32, h);
  CHECK(!strcmp(h, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
  free(million);

  // mergesort: in order by the key, equal keys in the order they came in, at every length up to 300
  for (int n = 0; n <= 300; n++) {
    item *v = malloc((size_t)(n ? n : 1) * sizeof *v);
    unsigned s = 12345u + (unsigned)n;
    for (int i = 0; i < n; i++) s = s * 1103515245u + 12345u, v[i] = (item){(int)(s >> 16) % 7, i};
    CHECK(mergesort(v, (size_t)n, sizeof *v, by_key) == 0);
    for (int i = 1; i < n; i++) CHECK(v[i - 1].key < v[i].key || (v[i - 1].key == v[i].key && v[i - 1].order < v[i].order));
    free(v);
  }

  if (!failed) printf("linux/compat: AES-256, MD5, SHA-256 and mergesort as the standards and macOS have them\n");
  return failed;
}
