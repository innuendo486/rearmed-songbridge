// What the mod takes from macOS that Linux has not got, behind the headers of linux/compat: CommonCrypto's AES, MD5
// and SHA-256, and the C library's mergesort. Written here so that the mod needs no library a system might not have.
// (The SHA-256 is the code rearmed-mods' Linux build has for its own, and the AES was.)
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
// AES (FIPS 197): the mod's uses are an archive's table of contents and a song's notes, many of them a block a call
// (the streams around it are the callers'). With the processor's AES instructions where it has them (AES-NI on x86-64,
// the ARMv8 Cryptography Extension on arm64), else a column at a time from tables; each thread keeps the round keys
// of the last few keys it was given, so that a call of one block does not make them again.
// ------------------------------------------------------------------------------------------------
#if defined(__x86_64__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#include <cpuid.h>
#include <immintrin.h>
#define SB_AESNI 1
#elif defined(__aarch64__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#include <arm_neon.h>
#include <sys/auxv.h>
#define SB_ARMV8 1
#endif

static uint8_t g_sbox[256], g_inverse[256];
// A byte's part of its column after a round, by its row: SubBytes and MixColumns (g_te), InvSubBytes and
// InvMixColumns (g_td). A column is a word with row 0 in its low byte, as the block's bytes are on a little-endian CPU.
static uint32_t g_te[4][256], g_td[4][256];
static const char *g_hardware;  // the processor's instructions the rounds can use, or 0
static int g_use_hardware;
static pthread_once_t g_tables_once = PTHREAD_ONCE_INIT;

static uint8_t rotl8(uint8_t x, int n) { return (uint8_t)(x << n | x >> (8 - n)); }
static uint32_t rotl32(uint32_t x, int n) { return n ? x << n | x >> (32 - n) : x; }
static uint8_t xtime(uint8_t x) { return (uint8_t)(x << 1 ^ (x & 0x80 ? 0x1b : 0)); }
static uint8_t gmul(uint8_t a, uint8_t b) {
  uint8_t r = 0;
  for (; b; b >>= 1, a = xtime(a))
    if (b & 1) r ^= a;
  return r;
}

// The substitution box from its definition (the inverse in the field, then the affine map), the tables from it, and
// what the processor has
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
  for (int i = 0; i < 256; i++) {
    uint8_t s = g_sbox[i], v = g_inverse[i];
    uint32_t e = (uint32_t)xtime(s) | (uint32_t)s << 8 | (uint32_t)s << 16 | (uint32_t)(xtime(s) ^ s) << 24;
    uint32_t d = (uint32_t)gmul(v, 14) | (uint32_t)gmul(v, 9) << 8 | (uint32_t)gmul(v, 13) << 16 | (uint32_t)gmul(v, 11) << 24;
    for (int r = 0; r < 4; r++) g_te[r][i] = rotl32(e, 8 * r), g_td[r][i] = rotl32(d, 8 * r);
  }
#if SB_AESNI
  unsigned a, b, c, d;
  if (__get_cpuid(1, &a, &b, &c, &d) && (c & bit_AES)) g_hardware = "AES-NI";
#elif SB_ARMV8
  if (getauxval(AT_HWCAP) & (1u << 3)) g_hardware = "ARMv8";  // HWCAP_AES
#endif
  g_use_hardware = g_hardware != 0;
}

typedef struct {
  // The round keys, and the inverse cipher's in the order it takes them (FIPS 197's equivalent inverse cipher: all
  // but the first and last through InvMixColumns), as columns; in memory, the bytes the AES instructions take
  uint32_t ek[60], dk[60];
  int rounds;
} aes_key;

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24); }
static uint32_t sub_word(uint32_t w) {
  return (uint32_t)g_sbox[w & 0xff] | (uint32_t)g_sbox[w >> 8 & 0xff] << 8 | (uint32_t)g_sbox[w >> 16 & 0xff] << 16 |
         (uint32_t)g_sbox[w >> 24] << 24;
}

static void aes_set_key(aes_key *k, const uint8_t *key, size_t length) {
  int nk = (int)length / 4, last = 4 * (nk + 6);
  k->rounds = nk + 6;
  for (int i = 0; i < nk; i++) k->ek[i] = le32(key + 4 * i);
  uint8_t rcon = 1;
  for (int i = nk; i < last + 4; i++) {
    uint32_t t = k->ek[i - 1];
    if (i % nk == 0) {
      t = sub_word(rotl32(t, 24)) ^ rcon;  // RotWord: byte 1 into row 0
      rcon = xtime(rcon);
    } else if (nk > 6 && i % nk == 4) {
      t = sub_word(t);
    }
    k->ek[i] = k->ek[i - nk] ^ t;
  }
  for (int r = 0; r <= k->rounds; r++)
    for (int c = 0; c < 4; c++) {
      uint32_t w = k->ek[last - 4 * r + c];
      if (r && r < k->rounds)  // InvMixColumns alone: the table's, its InvSubBytes undone by the S-box first
        w = g_td[0][g_sbox[w & 0xff]] ^ g_td[1][g_sbox[w >> 8 & 0xff]] ^ g_td[2][g_sbox[w >> 16 & 0xff]] ^
            g_td[3][g_sbox[w >> 24]];
      k->dk[4 * r + c] = w;
    }
}

// The rounds a column at a time, a block at a time: up is 1 for ShiftRows (encrypting), 3 for InvShiftRows (the
// column each row's byte comes from), a constant in each of the two copies the compiler makes
static inline __attribute__((always_inline)) void aes_rounds(const uint32_t *rk0, int rounds, const uint32_t t[4][256],
                                                             const uint8_t *box, int up, const uint8_t *in,
                                                             uint8_t *out, size_t n) {
  for (size_t at = 0; at < n; at += 16) {
    const uint32_t *rk = rk0;
    uint32_t s[4], u[4];
    for (int c = 0; c < 4; c++) s[c] = le32(in + at + 4 * c) ^ rk[c];
    for (int round = 1; round < rounds; round++) {
      rk += 4;
      for (int c = 0; c < 4; c++)
        u[c] = t[0][s[c] & 0xff] ^ t[1][s[(c + up) & 3] >> 8 & 0xff] ^ t[2][s[(c + 2 * up) & 3] >> 16 & 0xff] ^
               t[3][s[(c + 3 * up) & 3] >> 24] ^ rk[c];
      for (int c = 0; c < 4; c++) s[c] = u[c];
    }
    rk += 4;
    for (int c = 0; c < 4; c++)
      put_le32(out + at + 4 * c, ((uint32_t)box[s[c] & 0xff] | (uint32_t)box[s[(c + up) & 3] >> 8 & 0xff] << 8 |
                                  (uint32_t)box[s[(c + 2 * up) & 3] >> 16 & 0xff] << 16 |
                                  (uint32_t)box[s[(c + 3 * up) & 3] >> 24] << 24) ^ rk[c]);
  }
}

static void aes_blocks(const aes_key *k, int decrypt, const uint8_t *in, uint8_t *out, size_t n) {
  if (decrypt) aes_rounds(k->dk, k->rounds, (const uint32_t(*)[256])g_td, g_inverse, 3, in, out, n);
  else aes_rounds(k->ek, k->rounds, (const uint32_t(*)[256])g_te, g_sbox, 1, in, out, n);
}

// With the AES instructions: four blocks at once where out does not lie inside in past its start (as a block at a time,
// each block read before it is written), the rest one by one
#if SB_AESNI
#define SB_HW_ROUND(s, key) (decrypt ? _mm_aesdec_si128(s, key) : _mm_aesenc_si128(s, key))
#define SB_HW_LAST(s, key) (decrypt ? _mm_aesdeclast_si128(s, key) : _mm_aesenclast_si128(s, key))
__attribute__((target("aes,sse2"))) static void aes_blocks_hw(const aes_key *k, int decrypt, const uint8_t *in,
                                                               uint8_t *out, size_t n) {
  const uint8_t *keys = (const uint8_t *)(decrypt ? k->dk : k->ek);
  __m128i rk[15];
  int nr = k->rounds;
  for (int r = 0; r <= nr; r++) rk[r] = _mm_loadu_si128((const __m128i *)(keys + 16 * r));
  size_t at = 0;
  if (out <= in || out >= in + n)
    for (; at + 64 <= n; at += 64) {
      __m128i a = _mm_xor_si128(_mm_loadu_si128((const __m128i *)(in + at)), rk[0]);
      __m128i b = _mm_xor_si128(_mm_loadu_si128((const __m128i *)(in + at + 16)), rk[0]);
      __m128i c = _mm_xor_si128(_mm_loadu_si128((const __m128i *)(in + at + 32)), rk[0]);
      __m128i d = _mm_xor_si128(_mm_loadu_si128((const __m128i *)(in + at + 48)), rk[0]);
      for (int r = 1; r < nr; r++)
        a = SB_HW_ROUND(a, rk[r]), b = SB_HW_ROUND(b, rk[r]), c = SB_HW_ROUND(c, rk[r]), d = SB_HW_ROUND(d, rk[r]);
      _mm_storeu_si128((__m128i *)(out + at), SB_HW_LAST(a, rk[nr]));
      _mm_storeu_si128((__m128i *)(out + at + 16), SB_HW_LAST(b, rk[nr]));
      _mm_storeu_si128((__m128i *)(out + at + 32), SB_HW_LAST(c, rk[nr]));
      _mm_storeu_si128((__m128i *)(out + at + 48), SB_HW_LAST(d, rk[nr]));
    }
  for (; at < n; at += 16) {
    __m128i a = _mm_xor_si128(_mm_loadu_si128((const __m128i *)(in + at)), rk[0]);
    for (int r = 1; r < nr; r++) a = SB_HW_ROUND(a, rk[r]);
    _mm_storeu_si128((__m128i *)(out + at), SB_HW_LAST(a, rk[nr]));
  }
}
#elif SB_ARMV8
// AESE and AESD add the round key first, and their MixColumns comes on its own: the last key is added after them
#define SB_HW_ROUND(s, key) (decrypt ? vaesimcq_u8(vaesdq_u8(s, key)) : vaesmcq_u8(vaeseq_u8(s, key)))
#define SB_HW_LAST(s, key) (decrypt ? vaesdq_u8(s, key) : vaeseq_u8(s, key))
#ifdef __clang__
__attribute__((target("aes")))
#else
__attribute__((target("+crypto")))
#endif
static void aes_blocks_hw(const aes_key *k, int decrypt, const uint8_t *in, uint8_t *out, size_t n) {
  const uint8_t *keys = (const uint8_t *)(decrypt ? k->dk : k->ek);
  uint8x16_t rk[15];
  int nr = k->rounds;
  for (int r = 0; r <= nr; r++) rk[r] = vld1q_u8(keys + 16 * r);
  size_t at = 0;
  if (out <= in || out >= in + n)
    for (; at + 64 <= n; at += 64) {
      uint8x16_t a = vld1q_u8(in + at), b = vld1q_u8(in + at + 16), c = vld1q_u8(in + at + 32), d = vld1q_u8(in + at + 48);
      for (int r = 0; r < nr - 1; r++)
        a = SB_HW_ROUND(a, rk[r]), b = SB_HW_ROUND(b, rk[r]), c = SB_HW_ROUND(c, rk[r]), d = SB_HW_ROUND(d, rk[r]);
      vst1q_u8(out + at, veorq_u8(SB_HW_LAST(a, rk[nr - 1]), rk[nr]));
      vst1q_u8(out + at + 16, veorq_u8(SB_HW_LAST(b, rk[nr - 1]), rk[nr]));
      vst1q_u8(out + at + 32, veorq_u8(SB_HW_LAST(c, rk[nr - 1]), rk[nr]));
      vst1q_u8(out + at + 48, veorq_u8(SB_HW_LAST(d, rk[nr - 1]), rk[nr]));
    }
  for (; at < n; at += 16) {
    uint8x16_t a = vld1q_u8(in + at);
    for (int r = 0; r < nr - 1; r++) a = SB_HW_ROUND(a, rk[r]);
    vst1q_u8(out + at, veorq_u8(SB_HW_LAST(a, rk[nr - 1]), rk[nr]));
  }
}
#endif

// The round keys of key, made once for each of the last four keys this thread has given, or 0 for a length AES has not
#define SB_KEYS_KEPT 4
static __thread struct {
  struct {
    uint8_t key[32];
    size_t length;  // 0: none yet
    aes_key k;
  } kept[SB_KEYS_KEPT];
  unsigned last, next;
} t_keys;

static const aes_key *aes_key_for(const uint8_t *key, size_t length) {
  if (length != 16 && length != 24 && length != 32) return 0;
  for (unsigned i = 0, at = t_keys.last; i < SB_KEYS_KEPT; i++, at = (at + 1) % SB_KEYS_KEPT)
    if (t_keys.kept[at].length == length && !memcmp(t_keys.kept[at].key, key, length)) {
      t_keys.last = at;
      return &t_keys.kept[at].k;
    }
  pthread_once(&g_tables_once, make_tables);
  unsigned at = t_keys.next++ % SB_KEYS_KEPT;
  memcpy(t_keys.kept[at].key, key, length);
  t_keys.kept[at].length = length;
  aes_set_key(&t_keys.kept[at].k, key, length);
  t_keys.last = at;
  return &t_keys.kept[at].k;
}

// For linux/test_compat.c, which tries both: the AES instructions used where the processor has them (hardware 1) or
// not (0); the name of those used, or 0 for none
const char *sb_compat_aes(int hardware) {
  pthread_once(&g_tables_once, make_tables);
  g_use_hardware = hardware && g_hardware;
  return g_use_hardware ? g_hardware : 0;
}

// Whole blocks, each on its own (ECB), with no padding: the one form the mod uses this call in.
CCCryptorStatus CCCrypt(CCOperation op, CCAlgorithm alg, CCOptions options, const void *key, size_t key_length, const void *iv,
                        const void *in, size_t in_length, void *out, size_t out_room, size_t *moved) {
  (void)iv;
  if (alg != kCCAlgorithmAES || options != kCCOptionECBMode || op > kCCDecrypt) return kCCUnimplemented;
  const aes_key *k = in_length % 16 ? 0 : aes_key_for(key, key_length);
  if (!k) return kCCParamError;
  if (out_room < in_length) return kCCBufferTooSmall;
#if SB_AESNI || SB_ARMV8
  if (g_use_hardware) aes_blocks_hw(k, op == kCCDecrypt, in, out, in_length);
  else
#endif
    aes_blocks(k, op == kCCDecrypt, in, out, in_length);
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
