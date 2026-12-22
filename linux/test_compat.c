// linux/compat.c against the standards' own examples: AES (FIPS 197, C.1 to C.3; SP 800-38A, F.1), with the
// processor's AES instructions and without, and against the byte-at-a-time AES it had before on random keys and
// blocks, in threads; MD5 (RFC 1321, A.5), SHA-256 (FIPS 180-2's examples, whole and in steps of every length), and
// mergesort keeping equal elements in their order.
//   linux/test.sh builds and runs it
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <CommonCrypto/CommonCrypto.h>

static int failed;
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); failed = 1; } } while (0)

static void hex(const unsigned char *b, size_t n, char *out) {
  for (size_t i = 0; i < n; i++) sprintf(out + 2 * i, "%02x", b[i]);
}

static void unhex(const char *h, unsigned char *out) {
  for (size_t i = 0; h[2 * i]; i++) sscanf(h + 2 * i, "%2hhx", out + i);
}

// linux/compat.c: the AES instructions used where the processor has them (1) or not (0); the name of those used
const char *sb_compat_aes(int hardware);

// ------------------------------------------------------------------------------------------------
// linux/compat.c's AES before it used the processor's instructions and tables, a byte at a time, which the new one is
// compared with
// ------------------------------------------------------------------------------------------------
static uint8_t old_g_sbox[256], old_g_inverse[256];
static pthread_once_t old_g_tables_once = PTHREAD_ONCE_INIT;

static uint8_t old_rotl8(uint8_t x, int n) { return (uint8_t)(x << n | x >> (8 - n)); }
static uint8_t old_xtime(uint8_t x) { return (uint8_t)(x << 1 ^ (x & 0x80 ? 0x1b : 0)); }
static uint8_t old_gmul(uint8_t a, uint8_t b) {
  uint8_t r = 0;
  for (; b; b >>= 1, a = old_xtime(a))
    if (b & 1) r ^= a;
  return r;
}

// The substitution box from its definition: the inverse in the field, then the affine map
static void old_make_tables(void) {
  uint8_t p = 1, q = 1;
  do {
    p = (uint8_t)(p ^ old_xtime(p));  // p times 3
    q ^= (uint8_t)(q << 1), q ^= (uint8_t)(q << 2), q ^= (uint8_t)(q << 4);  // q divided by 3
    if (q & 0x80) q ^= 0x09;
    old_g_sbox[p] = (uint8_t)(q ^ old_rotl8(q, 1) ^ old_rotl8(q, 2) ^ old_rotl8(q, 3) ^ old_rotl8(q, 4) ^ 0x63);
  } while (p != 1);
  old_g_sbox[0] = 0x63;
  for (int i = 0; i < 256; i++) old_g_inverse[old_g_sbox[i]] = (uint8_t)i;
}

typedef struct {
  uint8_t round_key[240];
  int rounds;
} old_aes_key;

static int old_aes_set_key(old_aes_key *k, const uint8_t *key, size_t length) {
  if (length != 16 && length != 24 && length != 32) return -1;
  pthread_once(&old_g_tables_once, old_make_tables);
  int nk = (int)length / 4;
  k->rounds = nk + 6;
  memcpy(k->round_key, key, length);
  uint8_t rcon = 1;
  for (int i = nk; i < 4 * (k->rounds + 1); i++) {
    uint8_t t[4];
    memcpy(t, k->round_key + 4 * (i - 1), 4);
    if (i % nk == 0) {
      uint8_t first = t[0];
      t[0] = old_g_sbox[t[1]] ^ rcon, t[1] = old_g_sbox[t[2]], t[2] = old_g_sbox[t[3]], t[3] = old_g_sbox[first];
      rcon = old_xtime(rcon);
    } else if (nk > 6 && i % nk == 4) {
      for (int b = 0; b < 4; b++) t[b] = old_g_sbox[t[b]];
    }
    for (int b = 0; b < 4; b++) k->round_key[4 * i + b] = k->round_key[4 * (i - nk) + b] ^ t[b];
  }
  return 0;
}

// The state is 4 columns of 4 bytes, in the order of the block's bytes: byte 4c + r is row r of column c
static void old_aes_encrypt(const old_aes_key *k, const uint8_t in[16], uint8_t out[16]) {
  uint8_t s[16], t[16];
  for (int i = 0; i < 16; i++) s[i] = in[i] ^ k->round_key[i];
  for (int round = 1; round <= k->rounds; round++) {
    for (int c = 0; c < 4; c++)
      for (int r = 0; r < 4; r++) t[4 * c + r] = old_g_sbox[s[4 * ((c + r) & 3) + r]];
    for (int c = 0; c < 4; c++) {
      const uint8_t *a = t + 4 * c;
      uint8_t *o = s + 4 * c;
      if (round == k->rounds) {
        memcpy(o, a, 4);
        continue;
      }
      o[0] = old_xtime(a[0]) ^ old_xtime(a[1]) ^ a[1] ^ a[2] ^ a[3];
      o[1] = a[0] ^ old_xtime(a[1]) ^ old_xtime(a[2]) ^ a[2] ^ a[3];
      o[2] = a[0] ^ a[1] ^ old_xtime(a[2]) ^ old_xtime(a[3]) ^ a[3];
      o[3] = old_xtime(a[0]) ^ a[0] ^ a[1] ^ a[2] ^ old_xtime(a[3]);
    }
    for (int i = 0; i < 16; i++) s[i] ^= k->round_key[16 * round + i];
  }
  memcpy(out, s, 16);
}

static void old_aes_decrypt(const old_aes_key *k, const uint8_t in[16], uint8_t out[16]) {
  uint8_t s[16], t[16];
  for (int i = 0; i < 16; i++) s[i] = in[i] ^ k->round_key[16 * k->rounds + i];
  for (int round = k->rounds - 1; round >= 0; round--) {
    for (int c = 0; c < 4; c++)
      for (int r = 0; r < 4; r++) t[4 * c + r] = old_g_inverse[s[4 * ((c - r) & 3) + r]];
    for (int i = 0; i < 16; i++) t[i] ^= k->round_key[16 * round + i];
    for (int c = 0; c < 4; c++) {
      const uint8_t *a = t + 4 * c;
      uint8_t *o = s + 4 * c;
      if (!round) {
        memcpy(o, a, 4);
        continue;
      }
      o[0] = old_gmul(a[0], 14) ^ old_gmul(a[1], 11) ^ old_gmul(a[2], 13) ^ old_gmul(a[3], 9);
      o[1] = old_gmul(a[0], 9) ^ old_gmul(a[1], 14) ^ old_gmul(a[2], 11) ^ old_gmul(a[3], 13);
      o[2] = old_gmul(a[0], 13) ^ old_gmul(a[1], 9) ^ old_gmul(a[2], 14) ^ old_gmul(a[3], 11);
      o[3] = old_gmul(a[0], 11) ^ old_gmul(a[1], 13) ^ old_gmul(a[2], 9) ^ old_gmul(a[3], 14);
    }
  }
  memcpy(out, s, 16);
}

// Whole blocks, each on its own (ECB), with no padding: the one form the mod uses this call in.
CCCryptorStatus old_CCCrypt(CCOperation op, CCAlgorithm alg, CCOptions options, const void *key, size_t key_length, const void *iv,
                        const void *in, size_t in_length, void *out, size_t out_room, size_t *moved) {
  (void)iv;
  old_aes_key k;
  if (alg != kCCAlgorithmAES || options != kCCOptionECBMode || op > kCCDecrypt) return kCCUnimplemented;
  if (in_length % 16 || old_aes_set_key(&k, key, key_length)) return kCCParamError;
  if (out_room < in_length) return kCCBufferTooSmall;
  for (size_t at = 0; at < in_length; at += 16) {
    uint8_t block[16];  // in and out may be one buffer
    memcpy(block, (const uint8_t *)in + at, 16);
    if (op == kCCEncrypt) old_aes_encrypt(&k, block, (uint8_t *)out + at);
    else old_aes_decrypt(&k, block, (uint8_t *)out + at);
  }
  if (moved) *moved = in_length;
  return kCCSuccess;
}

static uint64_t g_seed = 0x9e3779b97f4a7c15u;
static uint64_t next_random(uint64_t *s) {  // xorshift64*
  *s ^= *s >> 12, *s ^= *s << 25, *s ^= *s >> 27;
  return *s * 0x2545f4914f6cdd1du;
}

// The examples of FIPS 197 (appendix C) and SP 800-38A (F.1, ECB): each way, in place too
static void aes_examples(void) {
  static const struct {
    const char *key, *plain, *cipher;
  } ex[] = {
      {"000102030405060708090a0b0c0d0e0f", "00112233445566778899aabbccddeeff", "69c4e0d86a7b0430d8cdb78070b4c55a"},
      {"000102030405060708090a0b0c0d0e0f1011121314151617", "00112233445566778899aabbccddeeff",
       "dda97ca4864cdfe06eaf70a0ec0d7191"},
      {"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", "00112233445566778899aabbccddeeff",
       "8ea2b7ca516745bfeafc49904b496089"},
      {"2b7e151628aed2a6abf7158809cf4f3c",
       "6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e5130c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710",
       "3ad77bb40d7a3660a89ecaf32466ef97f5d3d58503b9699de785895a96fdbaaf43b1cd7f598ece23881b00e3ed0306887b0c785e27e8ad3f8223207104725dd4"},
      {"8e73b0f7da0e6452c810f32b809079e562f8ead2522c6b7b",
       "6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e5130c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710",
       "bd334f1d6e45f25ff712a214571fa5cc974104846d0ad3ad7734ecb3ecee4eefef7afd2270e2e60adce0ba2face6444e9a4b41ba738d6c72fb16691603c18e0e"},
      {"603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4",
       "6bc1bee22e409f96e93d7e117393172aae2d8a571e03ac9c9eb76fac45af8e5130c81c46a35ce411e5fbc1191a0a52eff69f2445df4f9b17ad2b417be66c3710",
       "f3eed1bdb5d2a03c064b5a7e3db181f8591ccb10d410ed26dc5ba74a31362870b6ed21b99ca6f4f9f153e7b1beafed1d23304b7a39f9f3ff067d8d8f9e24ecc7"},
  };
  for (size_t e = 0; e < sizeof ex / sizeof *ex; e++) {
    unsigned char key[32], plain[64], cipher[64], out[64];
    char h[129];
    size_t kn = strlen(ex[e].key) / 2, n = strlen(ex[e].plain) / 2, moved = 0;
    unhex(ex[e].key, key), unhex(ex[e].plain, plain), unhex(ex[e].cipher, cipher);
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, key, kn, 0, plain, n, out, n, &moved) == kCCSuccess && moved == n);
    hex(out, n, h);
    CHECK(!strcmp(h, ex[e].cipher));
    CHECK(CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionECBMode, key, kn, 0, cipher, n, out, n, &moved) == kCCSuccess && moved == n);
    CHECK(!memcmp(out, plain, n));
    memcpy(out, plain, n);  // in place
    CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, key, kn, 0, out, n, out, n, 0) == kCCSuccess);
    CHECK(!memcmp(out, cipher, n));
    CHECK(CCCrypt(kCCDecrypt, kCCAlgorithmAES, kCCOptionECBMode, key, kn, 0, out, n, out, n, 0) == kCCSuccess);
    CHECK(!memcmp(out, plain, n));
  }
}

// Random keys (a few used again and again, past the number a thread keeps, and keys that are the start of another),
// random blocks each way, separate, in place, and with out a block before in or after it (inside it: as a block at a
// time), as the old AES does them; and what both refuse
static void *aes_against_old(void *arg) {
  uint64_t seed = (uint64_t)(uintptr_t)arg;
  static const size_t lengths[] = {16, 24, 32};
  unsigned char keys[6][32];
  for (int i = 0; i < 6; i++)
    for (int b = 0; b < 32; b++) keys[i][b] = (unsigned char)next_random(&seed);
  memcpy(keys[5], keys[4], 24);
  enum { most = 70 * 16 };
  unsigned char *a = malloc(most + 32), *b = malloc(most + 32);
  for (int round = 0; round < 4000; round++) {
    unsigned char fresh[32];
    const unsigned char *key = fresh;
    uint64_t r = next_random(&seed);
    size_t kn = lengths[r % 3], n = 16 * (r >> 8 & 63);
    if (r >> 16 & 1) key = keys[(r >> 20) % 6];
    else
      for (int i = 0; i < 32; i++) fresh[i] = (unsigned char)next_random(&seed);
    if (r >> 24 & 3) n = 16 * (r >> 26 & 7);  // short runs most, as the mod's
    CCOperation op = (CCOperation)(r >> 30 & 1);
    int where = (int)(r >> 32 & 3);  // 0 separate, 1 in place, 2 out a block before in, 3 out a block after in
    for (size_t i = 0; i < most + 32; i++) a[i] = (unsigned char)next_random(&seed);
    memcpy(b, a, most + 32);
    size_t in_at = 16, out_at = where == 1 ? 16 : where == 2 ? 0 : 32;
    size_t moved_a = 1, moved_b = 2;
    CCCryptorStatus sa, sb;
    if (where) {
      sa = CCCrypt(op, kCCAlgorithmAES, kCCOptionECBMode, key, kn, 0, a + in_at, n, a + out_at, n, &moved_a);
      sb = old_CCCrypt(op, kCCAlgorithmAES, kCCOptionECBMode, key, kn, 0, b + in_at, n, b + out_at, n, &moved_b);
    } else {
      unsigned char out_a[most], out_b[most];
      sa = CCCrypt(op, kCCAlgorithmAES, kCCOptionECBMode, key, kn, 0, a, n, out_a, n, &moved_a);
      sb = old_CCCrypt(op, kCCAlgorithmAES, kCCOptionECBMode, key, kn, 0, b, n, out_b, n, &moved_b);
      memcpy(a, out_a, n), memcpy(b, out_b, n);
    }
    CHECK(sa == kCCSuccess && sb == kCCSuccess && moved_a == n && moved_b == n);
    CHECK(!memcmp(a, b, most + 32));
  }
  // what both refuse: keys of other lengths, a part of a block, too little room, another algorithm, mode or operation
  unsigned char in[32] = {0}, out[32];
  for (size_t kn = 0; kn <= 33; kn++)
    for (size_t n = 0; n <= 32; n += 8)
      for (size_t room = n - (n ? 8 : 0); room <= n; room += 8) {
        size_t moved_a = 7, moved_b = 7;
        CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, keys[0], kn, 0, in, n, out, room, &moved_a) ==
              old_CCCrypt(kCCEncrypt, kCCAlgorithmAES, kCCOptionECBMode, keys[0], kn, 0, in, n, out, room, &moved_b));
        CHECK(moved_a == moved_b);
      }
  CHECK(CCCrypt(kCCEncrypt, 1, kCCOptionECBMode, keys[0], 16, 0, in, 16, out, 16, 0) == kCCUnimplemented);
  CHECK(CCCrypt(kCCEncrypt, kCCAlgorithmAES, 0, keys[0], 16, 0, in, 16, out, 16, 0) == kCCUnimplemented);
  CHECK(CCCrypt(2, kCCAlgorithmAES, kCCOptionECBMode, keys[0], 16, 0, in, 16, out, 16, 0) == kCCUnimplemented);
  free(a), free(b);
  return 0;
}

// The examples and the comparison with the AES instructions (where the processor has them) and without, the
// comparison in 4 threads at once too
static void aes_tests(void) {
  for (int hardware = 1; hardware >= 0; hardware--) {
    const char *with = sb_compat_aes(hardware);
    if (hardware && !with) {
      printf("linux/compat: this processor has no AES instructions the code uses: AES tried without\n");
      continue;
    }
    aes_examples();
    aes_against_old((void *)(uintptr_t)(g_seed + (uint64_t)hardware));
    pthread_t t[4];
    for (int i = 0; i < 4; i++) pthread_create(&t[i], 0, aes_against_old, (void *)(uintptr_t)(g_seed * (uint64_t)(i + 2)));
    for (int i = 0; i < 4; i++) pthread_join(t[i], 0);
    printf("linux/compat: AES %s%s\n", with ? "with " : "", with ? with : "without the processor's instructions");
  }
  sb_compat_aes(1);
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
  aes_tests();
  char h[65];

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

  if (!failed) printf("linux/compat: AES, MD5, SHA-256 and mergesort as the standards and macOS have them\n");
  return failed;
}
