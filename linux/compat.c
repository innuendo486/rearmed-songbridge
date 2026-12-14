// What the mod takes from macOS that Linux has not got, behind the headers of linux/compat: CommonCrypto's AES, MD5
// and SHA-256, and the C library's mergesort. Written here so that the mod needs no library a system might not have.
// (The AES and SHA-256 are the code rearmed-mods' Linux build has for its own.)
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <CommonCrypto/CommonCrypto.h>

// ------------------------------------------------------------------------------------------------
// MD5 (RFC 1321): an archive's table of contents names each file by the MD5 of its name
// ------------------------------------------------------------------------------------------------
static const uint32_t MD5_K[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
};
static const uint8_t MD5_S[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};

static void md5_block(uint32_t h[4], const uint8_t *p) {
  uint32_t m[16];
  for (int i = 0; i < 16; i++)
    m[i] = p[4 * i] | (uint32_t)p[4 * i + 1] << 8 | (uint32_t)p[4 * i + 2] << 16 | (uint32_t)p[4 * i + 3] << 24;
  uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
  for (int i = 0; i < 64; i++) {
    uint32_t f;
    int g;
    if (i < 16) {
      f = (b & c) | (~b & d);
      g = i;
    } else if (i < 32) {
      f = (d & b) | (~d & c);
      g = (5 * i + 1) & 15;
    } else if (i < 48) {
      f = b ^ c ^ d;
      g = (3 * i + 5) & 15;
    } else {
      f = c ^ (b | ~d);
      g = (7 * i) & 15;
    }
    f += a + MD5_K[i] + m[g];
    const int s = MD5_S[(i >> 4) * 4 + (i & 3)];
    a = d;
    d = c;
    c = b;
    b += f << s | f >> (32 - s);
  }
  h[0] += a;
  h[1] += b;
  h[2] += c;
  h[3] += d;
}

unsigned char *CC_MD5(const void *data, CC_LONG len, unsigned char *md) {
  uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  const uint8_t *p = data;
  size_t n = len, i = 0;
  for (; i + 64 <= n; i += 64) md5_block(h, p + i);
  uint8_t tail[128] = {0};
  const size_t r = n - i, t = r + 9 <= 64 ? 64 : 128;
  if (r) memcpy(tail, p + i, r);
  tail[r] = 0x80;
  const uint64_t bits = (uint64_t)n * 8;
  for (int k = 0; k < 8; k++) tail[t - 8 + k] = (uint8_t)(bits >> (8 * k));
  md5_block(h, tail);
  if (t == 128) md5_block(h, tail + 64);
  for (int k = 0; k < 16; k++) md[k] = (uint8_t)(h[k / 4] >> (8 * (k % 4)));
  return md;
}

// ------------------------------------------------------------------------------------------------
// SHA-256 (FIPS 180-4), in steps: a lyric line's number is made of the hash of its parts
// ------------------------------------------------------------------------------------------------
static uint32_t rotr(uint32_t x, int n) { return x >> n | x << (32 - n); }

static void sha256_block(uint32_t h[8], const uint8_t *p) {
  static const uint32_t k[64] = {
      0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
      0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
      0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
      0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
      0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
      0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
  uint32_t w[64], v[8];
  for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ w[i - 15] >> 3, s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ w[i - 2] >> 10;
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  memcpy(v, h, sizeof v);
  for (int i = 0; i < 64; i++) {
    uint32_t t1 = v[7] + (rotr(v[4], 6) ^ rotr(v[4], 11) ^ rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
    uint32_t t2 = (rotr(v[0], 2) ^ rotr(v[0], 13) ^ rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
    memmove(v + 1, v, 7 * sizeof *v);
    v[4] += t1, v[0] = t1 + t2;
  }
  for (int i = 0; i < 8; i++) h[i] += v[i];
}

int CC_SHA256_Init(CC_SHA256_CTX *c) {
  static const uint32_t h0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  memset(c, 0, sizeof *c);
  memcpy(c->h, h0, sizeof h0);
  return 1;
}

int CC_SHA256_Update(CC_SHA256_CTX *c, const void *data, CC_LONG len) {
  const uint8_t *p = data;
  size_t n = len;
  c->length += n;
  if (c->used) {
    size_t take = 64 - c->used < n ? 64 - c->used : n;
    memcpy(c->part + c->used, p, take);
    c->used += (uint32_t)take, p += take, n -= take;
    if (c->used < 64) return 1;
    sha256_block(c->h, c->part);
    c->used = 0;
  }
  for (; n >= 64; p += 64, n -= 64) sha256_block(c->h, p);
  memcpy(c->part, p, n);
  c->used = (uint32_t)n;
  return 1;
}

int CC_SHA256_Final(unsigned char *md, CC_SHA256_CTX *c) {
  uint8_t last[128] = {0};
  size_t n = c->used, blocks = n < 56 ? 1 : 2;
  memcpy(last, c->part, n);
  last[n] = 0x80;
  uint64_t bits = c->length * 8;
  for (int i = 0; i < 8; i++) last[blocks * 64 - 1 - (size_t)i] = (uint8_t)(bits >> (8 * i));
  for (size_t b = 0; b < blocks; b++) sha256_block(c->h, last + 64 * b);
  for (int i = 0; i < 8; i++)
    md[4 * i] = (uint8_t)(c->h[i] >> 24), md[4 * i + 1] = (uint8_t)(c->h[i] >> 16), md[4 * i + 2] = (uint8_t)(c->h[i] >> 8),
    md[4 * i + 3] = (uint8_t)c->h[i];
  memset(c, 0, sizeof *c);
  return 1;
}

unsigned char *CC_SHA256(const void *data, CC_LONG len, unsigned char *md) {
  CC_SHA256_CTX c;
  CC_SHA256_Init(&c);
  CC_SHA256_Update(&c, data, len);
  CC_SHA256_Final(md, &c);
  return md;
}

// ------------------------------------------------------------------------------------------------
// AES (FIPS 197), a byte at a time: the mod's uses are an archive's table of contents and a song's notes
// ------------------------------------------------------------------------------------------------
static uint8_t g_sbox[256], g_inverse[256];
static pthread_once_t g_tables_once = PTHREAD_ONCE_INIT;

static uint8_t rotl8(uint8_t x, int n) { return (uint8_t)(x << n | x >> (8 - n)); }
static uint8_t xtime(uint8_t x) { return (uint8_t)(x << 1 ^ (x & 0x80 ? 0x1b : 0)); }
static uint8_t gmul(uint8_t a, uint8_t b) {
  uint8_t r = 0;
  for (; b; b >>= 1, a = xtime(a))
    if (b & 1) r ^= a;
  return r;
}

// The substitution box from its definition: the inverse in the field, then the affine map
static void make_tables(void) {
  uint8_t p = 1, q = 1;
  do {
    p = (uint8_t)(p ^ xtime(p));  // p times 3
    q ^= (uint8_t)(q << 1), q ^= (uint8_t)(q << 2), q ^= (uint8_t)(q << 4);  // q divided by 3
    if (q & 0x80) q ^= 0x09;
    g_sbox[p] = (uint8_t)(q ^ rotl8(q, 1) ^ rotl8(q, 2) ^ rotl8(q, 3) ^ rotl8(q, 4) ^ 0x63);
  } while (p != 1);
  g_sbox[0] = 0x63;
  for (int i = 0; i < 256; i++) g_inverse[g_sbox[i]] = (uint8_t)i;
}

typedef struct {
  uint8_t round_key[240];
  int rounds;
} aes_key;

static int aes_set_key(aes_key *k, const uint8_t *key, size_t length) {
  if (length != 16 && length != 24 && length != 32) return -1;
  pthread_once(&g_tables_once, make_tables);
  int nk = (int)length / 4;
  k->rounds = nk + 6;
  memcpy(k->round_key, key, length);
  uint8_t rcon = 1;
  for (int i = nk; i < 4 * (k->rounds + 1); i++) {
    uint8_t t[4];
    memcpy(t, k->round_key + 4 * (i - 1), 4);
    if (i % nk == 0) {
      uint8_t first = t[0];
      t[0] = g_sbox[t[1]] ^ rcon, t[1] = g_sbox[t[2]], t[2] = g_sbox[t[3]], t[3] = g_sbox[first];
      rcon = xtime(rcon);
    } else if (nk > 6 && i % nk == 4) {
      for (int b = 0; b < 4; b++) t[b] = g_sbox[t[b]];
    }
    for (int b = 0; b < 4; b++) k->round_key[4 * i + b] = k->round_key[4 * (i - nk) + b] ^ t[b];
  }
  return 0;
}

// The state is 4 columns of 4 bytes, in the order of the block's bytes: byte 4c + r is row r of column c
static void aes_encrypt(const aes_key *k, const uint8_t in[16], uint8_t out[16]) {
  uint8_t s[16], t[16];
  for (int i = 0; i < 16; i++) s[i] = in[i] ^ k->round_key[i];
  for (int round = 1; round <= k->rounds; round++) {
    for (int c = 0; c < 4; c++)
      for (int r = 0; r < 4; r++) t[4 * c + r] = g_sbox[s[4 * ((c + r) & 3) + r]];
    for (int c = 0; c < 4; c++) {
      const uint8_t *a = t + 4 * c;
      uint8_t *o = s + 4 * c;
      if (round == k->rounds) {
        memcpy(o, a, 4);
        continue;
      }
      o[0] = xtime(a[0]) ^ xtime(a[1]) ^ a[1] ^ a[2] ^ a[3];
      o[1] = a[0] ^ xtime(a[1]) ^ xtime(a[2]) ^ a[2] ^ a[3];
      o[2] = a[0] ^ a[1] ^ xtime(a[2]) ^ xtime(a[3]) ^ a[3];
      o[3] = xtime(a[0]) ^ a[0] ^ a[1] ^ a[2] ^ xtime(a[3]);
    }
    for (int i = 0; i < 16; i++) s[i] ^= k->round_key[16 * round + i];
  }
  memcpy(out, s, 16);
}

static void aes_decrypt(const aes_key *k, const uint8_t in[16], uint8_t out[16]) {
  uint8_t s[16], t[16];
  for (int i = 0; i < 16; i++) s[i] = in[i] ^ k->round_key[16 * k->rounds + i];
  for (int round = k->rounds - 1; round >= 0; round--) {
    for (int c = 0; c < 4; c++)
      for (int r = 0; r < 4; r++) t[4 * c + r] = g_inverse[s[4 * ((c - r) & 3) + r]];
    for (int i = 0; i < 16; i++) t[i] ^= k->round_key[16 * round + i];
    for (int c = 0; c < 4; c++) {
      const uint8_t *a = t + 4 * c;
      uint8_t *o = s + 4 * c;
      if (!round) {
        memcpy(o, a, 4);
        continue;
      }
      o[0] = gmul(a[0], 14) ^ gmul(a[1], 11) ^ gmul(a[2], 13) ^ gmul(a[3], 9);
      o[1] = gmul(a[0], 9) ^ gmul(a[1], 14) ^ gmul(a[2], 11) ^ gmul(a[3], 13);
      o[2] = gmul(a[0], 13) ^ gmul(a[1], 9) ^ gmul(a[2], 14) ^ gmul(a[3], 11);
      o[3] = gmul(a[0], 11) ^ gmul(a[1], 13) ^ gmul(a[2], 9) ^ gmul(a[3], 14);
    }
  }
  memcpy(out, s, 16);
}

// Whole blocks, each on its own (ECB), with no padding: the one form the mod uses this call in.
CCCryptorStatus CCCrypt(CCOperation op, CCAlgorithm alg, CCOptions options, const void *key, size_t key_length, const void *iv,
                        const void *in, size_t in_length, void *out, size_t out_room, size_t *moved) {
  (void)iv;
  aes_key k;
  if (alg != kCCAlgorithmAES || options != kCCOptionECBMode || op > kCCDecrypt) return kCCUnimplemented;
  if (in_length % 16 || aes_set_key(&k, key, key_length)) return kCCParamError;
  if (out_room < in_length) return kCCBufferTooSmall;
  for (size_t at = 0; at < in_length; at += 16) {
    uint8_t block[16];  // in and out may be one buffer
    memcpy(block, (const uint8_t *)in + at, 16);
    if (op == kCCEncrypt) aes_encrypt(&k, block, (uint8_t *)out + at);
    else aes_decrypt(&k, block, (uint8_t *)out + at);
  }
  if (moved) *moved = in_length;
  return kCCSuccess;
}

// ------------------------------------------------------------------------------------------------
// mergesort: a sort that keeps equal elements in their order (a chart's notes at one time), from the bottom up
// ------------------------------------------------------------------------------------------------
int mergesort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *)) {
  if (n < 2 || !size) return 0;
  if (n > SIZE_MAX / size) {
    errno = EINVAL;
    return -1;
  }
  uint8_t *a = base, *b = malloc(n * size), *spare = b;
  if (!b) {
    errno = ENOMEM;
    return -1;
  }
  for (size_t width = 1; width < n; width *= 2) {
    for (size_t lo = 0; lo < n; lo += 2 * width) {
      size_t mid = lo + width < n ? lo + width : n, hi = lo + 2 * width < n ? lo + 2 * width : n, i = lo, j = mid, k = lo;
      while (i < mid && j < hi) {
        // the right one first only when it is the smaller: equal elements keep their order
        if (cmp(a + j * size, a + i * size) < 0) memcpy(b + k++ * size, a + j++ * size, size);
        else memcpy(b + k++ * size, a + i++ * size, size);
      }
      memcpy(b + k * size, a + i * size, (mid - i) * size), k += mid - i;
      memcpy(b + k * size, a + j * size, (hi - j) * size);
    }
    uint8_t *t = a;
    a = b, b = t;
    if (width > SIZE_MAX / 2) break;
  }
  if (a != base) memcpy(base, a, n * size);
  free(spare);
  return 0;
}
