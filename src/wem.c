// See wem.h. What differs between the two forms of a Vorbis stream:
//
//   Ogg Vorbis                                          the game's .wem
//   pages with lacing and a granule position            a RIFF file: "fmt " (66 bytes) and "data"
//   identification and comment headers                  fields of "fmt "
//   setup header: every codebook written out,           setup packet: each codebook as its 10-bit number in the
//     16-bit types and placeholders                       game's library, the types cut to what varies
//   audio packet: type bit, mode number, for a long     audio packet: mode number, the rest (the window flags follow
//     block the two window flags, the rest                from the neighbours' block sizes); but when the two block
//                                                         sizes are one, the packet as it is (vgmstream reads such
//                                                         files' packets so, the game's own among them)
//   a packet's length in the page's lacing              a 16-bit length before each packet
//   seeking by the pages' granule positions             a seek table before the setup packet
//
// "data" is: seek table | setup packet | audio packets. "fmt " after the 24 bytes of a wave format (tag 0xffff):
//   +0x18 u32 frames            the stream's length as played
//   +0x1c u32 loop start        where the audio packets start, from the seek table's end
//   +0x20 u32 loop end          where they end, from the seek table's end
//   +0x24 u16 0, +0x26 u16      frames decoded past the length (the same at +0x32)
//   +0x28 u32 seek table size   +0x2c u32 the first audio packet's place in "data"
//   +0x30 u16 the largest packet
//   +0x34 u32, +0x38 u32        room for the decoder's set-up (32- and 64-bit game): an upper bound
//   +0x3c u32                   a key for the set-up: streams with one key share one, so it is the setup's checksum
//   +0x40 u8, u8                the two block sizes' exponents
// A seek table entry is two 16-bit steps, frames and bytes, to a packet the decoder can start at: the frames decoded
// through that packet, and the packet's place from the seek table's end.
#include "wem.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define SEEK_FRAMES 16384u  // an entry about this often, as the game's own files have
#define SETUP_ROOM 0x10000u  // the game's own files ask for 16 KiB

// --- bits, least significant first, as Vorbis packs them ---------------------------------------------------------
typedef struct {
  const uint8_t *d;
  uint64_t n, p;  // bits there, bits read
  int bad;        // read past the end
} rd;

static uint32_t get(rd *r, unsigned n) {
  if (n > r->n - r->p) {
    r->bad = 1, r->p = r->n;
    return 0;
  }
  uint32_t v = 0;
  for (unsigned i = 0; i < n; i++, r->p++) v |= (uint32_t)((r->d[r->p >> 3] >> (r->p & 7)) & 1) << i;
  return v;
}

typedef struct {
  uint8_t *d;
  uint64_t n;  // bits written
  size_t cap;
  int bad;  // out of memory
} wr;

static void put(wr *w, uint32_t v, unsigned n) {
  if (w->bad) return;
  if ((w->n + n + 7) / 8 > w->cap) {
    size_t cap = w->cap ? w->cap * 2 : 256;
    uint8_t *d = realloc(w->d, cap);
    if (!d) {
      w->bad = 1;
      return;
    }
    memset(d + w->cap, 0, cap - w->cap);
    w->d = d, w->cap = cap;
  }
  for (unsigned i = 0; i < n; i++, w->n++)
    if ((v >> i) & 1) w->d[w->n >> 3] |= (uint8_t)(1u << (w->n & 7));
}
// n bits from r to w, and their value (n up to 32)
static uint32_t pass(rd *r, wr *w, unsigned n) {
  uint32_t v = get(r, n);
  put(w, v, n);
  return v;
}

static unsigned ilog(uint32_t v) {
  unsigned n = 0;
  for (; v; v >>= 1) n++;
  return n;
}

static int fail(char *err, size_t errlen, const char *fmt, ...) {
  if (errlen) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, errlen, fmt, ap);
    va_end(ap);
  }
  return 0;
}

// --- the setup header --------------------------------------------------------------------------------------------
// The values a lookup of type 1 has: the largest v with v^dim <= entries
static uint32_t quantvals(uint32_t entries, uint32_t dim) {
  uint32_t v = 0;
  if (!dim) return 0;
  for (;; v++) {
    uint64_t acc = 1;
    for (uint32_t i = 0; i < dim && acc <= entries; i++) acc *= (uint64_t)v + 1;
    if (acc > entries) return v;
  }
}

// The codebook at r (as an Ogg setup header has it) in the library's form, to w: 1, or 0 when it has no such form
// or r ends. width: the bits of an entry's length in that form, 0 for a codebook that has none (its lengths are
// ordered); the library's writer chose it, so the caller tries each that fits. *min_width gets the least that fits.
static int book_packed(rd *r, wr *w, unsigned width, unsigned *min_width) {
  if (get(r, 24) != 0x564342) return 0;
  uint32_t dim = get(r, 16), entries = get(r, 24);
  int fits = dim < 16 && entries < 16384;
  put(w, dim, 4), put(w, entries, 14);
  *min_width = 0;
  if (pass(r, w, 1)) {  // ordered
    pass(r, w, 5);
    for (uint32_t cur = 0; cur < entries && !r->bad;) cur += pass(r, w, ilog(entries - cur));
  } else {
    uint32_t sparse = get(r, 1), longest = 0;
    rd at = *r;  // the lengths are read twice: for the longest, then to write them
    for (uint32_t i = 0; i < entries && !r->bad; i++)
      if (!sparse || get(r, 1)) {
        uint32_t l = get(r, 5);
        if (l > longest) longest = l;
      }
    *min_width = ilog(longest) ? ilog(longest) : 1;
    if (width < *min_width || width > 7) fits = 0;
    put(w, width, 3), put(w, sparse, 1);
    *r = at;
    for (uint32_t i = 0; i < entries && !r->bad; i++)
      if (!sparse || pass(r, w, 1)) put(w, get(r, 5), width);
  }
  uint32_t lookup = get(r, 4);
  put(w, lookup, 1);
  if (lookup == 1) {
    pass(r, w, 32), pass(r, w, 32);
    unsigned bits = pass(r, w, 4) + 1;
    pass(r, w, 1);
    for (uint32_t i = quantvals(entries, dim); i && !r->bad; i--) pass(r, w, bits);
  } else if (lookup == 2) {
    get(r, 32), get(r, 32);
    unsigned bits = get(r, 4) + 1;
    get(r, 1);
    for (uint64_t i = (uint64_t)entries * dim; i && !r->bad; i--) get(r, bits);
    fits = 0;
  } else if (lookup) {
    return 0;
  }
  return fits && !r->bad && !w->bad;
}

// The library's number of the codebook whose first nbits bits are d's, or -1
static int book_find(const sb_books *lib, const uint8_t *d, uint64_t nbits) {
  size_t whole = (size_t)(nbits / 8);
  unsigned rest = (unsigned)(nbits % 8);
  for (uint32_t i = 0; i < lib->n; i++) {
    if (lib->avail[i] < whole + (rest != 0) || memcmp(lib->book[i], d, whole)) continue;
    if (!rest || !((lib->book[i][whole] ^ d[whole]) & ((1u << rest) - 1))) return (int)i;
  }
  return -1;
}

// --- codebooks by what they decode to ----------------------------------------------------------------------------
// A codebook's codewords only say which entry: a number, and for a VQ codebook the values that number stands for. An
// encoder whose codebooks the library lacks as they are written (an older libvorbis', ffmpeg's own) still decodes to
// entries and values the library's codebooks have, with other codewords. So such a codebook is swapped for a library
// codebook with those entries (and the same values for each), and every codeword of the audio is written again: the
// same entry numbers, the library codebook's codewords. Nothing is decoded to sound and the sound is the same, bit
// for bit; only the packets' sizes change.
typedef struct {
  uint32_t dim, entries, used;  // used: the entries with a codeword
  uint8_t *len;                 // each entry's codeword length, 0 for none
  uint32_t lookup, seq, nmult;  // the lookup type (0: no values), the values' sequence flag and count
  double min, delta;
  uint32_t *mult;
  uint32_t *code;  // each entry's codeword, its first bit read the highest
  int32_t *tree;   // the codewords as a tree: two children a node, > 0 a node, < 0 ~entry, 0 none
} vbook;

static void vb_free(vbook *b) {
  free(b->len), free(b->mult), free(b->code), free(b->tree);
  memset(b, 0, sizeof *b);
}

static double vfloat(uint32_t v) {
  double m = v & 0x1fffff;
  return ldexp(v >> 31 ? -m : m, (int)((v >> 21) & 0x3ff) - 788);
}

// A codebook in the setup header's form (lib 0, from its sync pattern) or in the library's (lib 1): 1, or 0 when it is
// damaged or larger than any the library has
static int vb_read(rd *r, vbook *b, int lib) {
  memset(b, 0, sizeof *b);
  if (!lib && get(r, 24) != 0x564342) return 0;
  b->dim = get(r, lib ? 4 : 16), b->entries = get(r, lib ? 14 : 24);
  if (r->bad || !b->dim || !b->entries || b->entries >= 16384 || !(b->len = calloc(b->entries, 1))) return 0;
  if (get(r, 1)) {  // ordered
    uint32_t l = get(r, 5) + 1;
    for (uint32_t cur = 0; cur < b->entries && !r->bad; l++) {
      uint32_t k = get(r, ilog(b->entries - cur));
      if (k > b->entries - cur || l > 32) return 0;
      memset(b->len + cur, (int)l, k), cur += k;
    }
  } else {
    unsigned width = lib ? get(r, 3) : 5;
    uint32_t sparse = get(r, 1);
    for (uint32_t i = 0; i < b->entries && !r->bad; i++)
      if (!sparse || get(r, 1)) {
        uint32_t l = get(r, width) + 1;
        if (l > 32) return 0;
        b->len[i] = (uint8_t)l;
      }
  }
  b->lookup = get(r, lib ? 1 : 4);
  if (b->lookup > 2) return 0;
  if (b->lookup) {
    b->min = vfloat(get(r, 32)), b->delta = vfloat(get(r, 32));
    unsigned bits = get(r, 4) + 1;
    b->seq = get(r, 1);
    uint64_t n = b->lookup == 1 ? quantvals(b->entries, b->dim) : (uint64_t)b->entries * b->dim;
    if (r->bad || n * bits > r->n - r->p || !(b->mult = malloc(n * 4))) return 0;
    b->nmult = (uint32_t)n;
    for (uint32_t i = 0; i < n; i++) b->mult[i] = get(r, bits);
  }
  for (uint32_t i = 0; i < b->entries; i++) b->used += b->len[i] != 0;
  return !r->bad;
}

// The codewords, as Vorbis gives them to the lengths (libvorbis' _make_words), and the tree they are read by: 1, or 0
// when the lengths are no complete code (one codeword of length 1 counts as one)
static int vb_words(vbook *b);
static int vb_codes(vbook *b) {
  if (b->tree) return 1;
  if (vb_words(b)) return 1;
  free(b->code), free(b->tree);
  b->code = 0, b->tree = 0;
  return 0;
}
static int vb_words(vbook *b) {
  uint32_t marker[33] = {0}, nodes = 1;
  if (!(b->code = calloc(b->entries, 4)) || !(b->tree = calloc((size_t)2 * (b->used + 1), 4))) return 0;
  for (uint32_t i = 0; i < b->entries; i++) {
    unsigned l = b->len[i];
    if (!l) continue;
    uint32_t entry = marker[l];
    if (l < 32 && entry >> l) return 0;
    b->code[i] = entry;
    for (unsigned j = l; j > 0; j--) {
      if (marker[j] & 1) {
        marker[j] = j == 1 ? marker[1] + 1 : marker[j - 1] << 1;
        break;
      }
      marker[j]++;
    }
    for (unsigned j = l + 1; j < 33 && marker[j] >> 1 == entry; j++) entry = marker[j], marker[j] = marker[j - 1] << 1;
  }
  if (!(b->used == 1 && marker[2] == 2))
    for (unsigned i = 1; i < 33; i++)
      if (marker[i] & (0xffffffffu >> (32 - i))) return 0;
  for (uint32_t e = 0; e < b->entries; e++)
    for (uint32_t n = 0, i = b->len[e]; i--;) {
      int32_t *at = &b->tree[2 * n + ((b->code[e] >> i) & 1)];
      if (!i) *at = ~(int32_t)e;
      else if (*at > 0) n = (uint32_t)*at;
      else if (*at < 0 || nodes > b->used) return 0;
      else *at = (int32_t)nodes, n = nodes++;
    }
  return 1;
}

// The entry whose codeword r has next, or -1 (r ends, or a codeword the book lacks)
static int32_t vb_decode(rd *r, const vbook *b) {
  if (!b->used) return -1;
  for (uint32_t n = 0;;) {
    if (r->p >= r->n) return r->bad = 1, -1;
    int32_t c = b->tree[2 * n + get(r, 1)];
    if (c <= 0) return c ? ~c : -1;
    n = (uint32_t)c;
  }
}

static void vb_encode(wr *w, const vbook *b, uint32_t e) {
  for (unsigned i = b->len[e]; i--;) put(w, (b->code[e] >> i) & 1, 1);
}

// The values' multipliers of entry e, k of dim
static uint32_t vb_mult(const vbook *b, uint32_t e, uint32_t k) {
  if (b->lookup == 2) return b->mult[(uint64_t)e * b->dim + k];
  uint64_t div = 1;
  for (uint32_t i = 0; i < k; i++) div *= b->nmult;
  return b->mult[(e / div) % b->nmult];
}

// --- the setup header's parts after the codebooks ----------------------------------------------------------------
typedef struct {
  uint32_t parts, cls[32], dim[16], subs[16], master[16], mult;
  int32_t sub[16][8];  // -1: none
} vfloor;
typedef struct {
  uint32_t type, begin, end, grouping, classes, classbook, partvals;  // partvals: classes^dim of the classbook
  uint8_t stages[64];
  int32_t book[64][8];  // -1: none
} vresidue;
typedef struct {
  uint32_t submaps, steps, mag[256], ang[256], mux[2], floor[16], residue[16];
} vmapping;
typedef struct {
  uint32_t books, floors, residues, mappings, recode;  // recode: the audio's codewords are written again
  vbook src[256];
  const vbook *dst[256];  // the library's codebook the audio is written with (src's own when they are the same)
  vfloor floor[64];
  vresidue residue[64];
  vmapping mapping[64];
  uint32_t mode_map[64];
  vbook *lib;  // the library's codebooks, read when they are needed
} vsetup;

static void vs_free(vsetup *s, const sb_books *lib) {
  if (!s) return;
  for (uint32_t i = 0; i < s->books; i++) vb_free(&s->src[i]);
  if (s->lib)
    for (uint32_t i = 0; i < lib->n; i++) vb_free(&s->lib[i]);
  free(s->lib), free(s);
}

// The three kinds of part after the codebooks, the same in both forms but for what the caller takes out before
static void floor1(rd *r, wr *w, vfloor *f) {
  uint32_t top = 0;
  f->parts = pass(r, w, 5);
  for (uint32_t i = 0; i < f->parts; i++) {
    f->cls[i] = pass(r, w, 4);
    if (f->cls[i] + 1 > top) top = f->cls[i] + 1;
  }
  for (uint32_t c = 0; c < top; c++) {
    f->dim[c] = pass(r, w, 3) + 1;
    f->subs[c] = pass(r, w, 2);
    f->master[c] = f->subs[c] ? pass(r, w, 8) : 0;
    for (uint32_t k = 0; k < 1u << f->subs[c]; k++) f->sub[c][k] = (int32_t)pass(r, w, 8) - 1;
  }
  f->mult = pass(r, w, 2) + 1;
  unsigned range = pass(r, w, 4);
  for (uint32_t i = 0; i < f->parts; i++)
    for (uint32_t k = 0; k < f->dim[f->cls[i]]; k++) pass(r, w, range);
}

static void residue(rd *r, wr *w, vresidue *s) {
  s->begin = pass(r, w, 24), s->end = pass(r, w, 24), s->grouping = pass(r, w, 24) + 1;
  s->classes = pass(r, w, 6) + 1, s->classbook = pass(r, w, 8);
  for (uint32_t i = 0; i < s->classes; i++) {
    uint32_t c = pass(r, w, 3);
    if (pass(r, w, 1)) c |= pass(r, w, 5) << 3;
    s->stages[i] = (uint8_t)c;
  }
  for (uint32_t i = 0; i < s->classes; i++)
    for (uint32_t k = 0; k < 8; k++) s->book[i][k] = s->stages[i] >> k & 1 ? (int32_t)pass(r, w, 8) : -1;
}

static void mapping(rd *r, wr *w, unsigned channels, vmapping *m) {
  m->submaps = pass(r, w, 1) ? pass(r, w, 4) + 1 : 1;
  m->steps = 0;
  if (pass(r, w, 1)) {
    unsigned bits = ilog(channels - 1);
    for (uint32_t steps = pass(r, w, 8) + 1; steps; steps--, m->steps++)
      m->mag[m->steps] = pass(r, w, bits), m->ang[m->steps] = pass(r, w, bits);
  }
  pass(r, w, 2);
  m->mux[0] = m->mux[1] = 0;
  if (m->submaps > 1)
    for (unsigned c = 0; c < channels; c++) m->mux[c] = pass(r, w, 4);
  for (uint32_t i = 0; i < m->submaps; i++) pass(r, w, 8), m->floor[i] = pass(r, w, 8), m->residue[i] = pass(r, w, 8);
}

// Whether the parts refer only to what there is, as a decoder asks before it plays anything
static int vs_sound(vsetup *s, unsigned channels) {
  for (uint32_t i = 0; i < s->floors; i++) {
    const vfloor *f = &s->floor[i];
    for (uint32_t p = 0; p < f->parts; p++) {
      uint32_t c = f->cls[p];
      if (f->subs[c] && f->master[c] >= s->books) return 0;
      for (uint32_t k = 0; k < 1u << f->subs[c]; k++)
        if (f->sub[c][k] >= (int32_t)s->books) return 0;
    }
  }
  for (uint32_t i = 0; i < s->residues; i++) {
    vresidue *v = &s->residue[i];
    if (v->classbook >= s->books) return 0;
    const vbook *cb = &s->src[v->classbook];
    uint64_t pv = 1;
    for (uint32_t k = 0; k < cb->dim && pv <= cb->entries; k++) pv *= v->classes;
    if (pv > cb->entries) return 0;
    v->partvals = (uint32_t)pv;
    for (uint32_t c = 0; c < v->classes; c++)
      for (uint32_t k = 0; k < 8; k++)
        if (v->book[c][k] >= (int32_t)s->books || (v->book[c][k] >= 0 && !s->src[v->book[c][k]].lookup)) return 0;
  }
  for (uint32_t i = 0; i < s->mappings; i++) {
    const vmapping *m = &s->mapping[i];
    for (uint32_t k = 0; k < m->steps; k++)
      if (m->mag[k] >= channels || m->ang[k] >= channels || m->mag[k] == m->ang[k]) return 0;
    for (unsigned c = 0; c < channels; c++)
      if (m->mux[c] >= m->submaps) return 0;
    for (uint32_t k = 0; k < m->submaps; k++)
      if (m->floor[k] >= s->floors || m->residue[k] >= s->residues) return 0;
  }
  return 1;
}

// What the setup asks of codebook b: entries the floors take (any codebook with them will do), a classbook's
// dimensions and least count of entries, values a residue takes
typedef struct {
  int used, vq;
  uint32_t cls_dim, cls_need;
} vrole;

static vrole vs_role(const vsetup *s, uint32_t b) {
  vrole ro = {0};
  for (uint32_t i = 0; i < s->floors; i++) {
    const vfloor *f = &s->floor[i];
    for (uint32_t p = 0; p < f->parts; p++) {
      uint32_t c = f->cls[p];
      if (f->subs[c] && f->master[c] == b) ro.used = 1;
      for (uint32_t k = 0; k < 1u << f->subs[c]; k++) ro.used |= f->sub[c][k] == (int32_t)b;
    }
  }
  for (uint32_t i = 0; i < s->residues; i++) {
    const vresidue *v = &s->residue[i];
    if (v->classbook == b) {
      ro.used = 1, ro.cls_dim = s->src[b].dim;
      if (v->partvals > ro.cls_need) ro.cls_need = v->partvals;
    }
    for (uint32_t c = 0; c < v->classes; c++)
      for (uint32_t k = 0; k < 8; k++)
        if (v->book[c][k] == (int32_t)b) ro.used = ro.vq = 1;
  }
  return ro;
}

// What writing the audio with d instead of a costs, as the bits a's lengths imply for its entries; < 0: d will not do
static double vb_cost(const vbook *a, const vbook *d, vrole ro) {
  if (!d->entries) return -1;
  if (ro.cls_dim && (d->dim != a->dim || d->entries < ro.cls_need)) return -1;
  if (ro.vq && (!d->lookup || d->dim != a->dim || d->min != a->min || d->delta != a->delta || d->seq != a->seq))
    return -1;
  double cost = 0;
  for (uint32_t e = 0; e < a->entries && ro.used; e++) {
    if (!a->len[e]) continue;
    if (e >= d->entries || !d->len[e]) return -1;
    for (uint32_t k = 0; ro.vq && k < a->dim; k++)
      if (vb_mult(a, e, k) != vb_mult(d, e, k)) return -1;
    cost += ldexp(d->len[e], -(int)a->len[e]);
  }
  return cost;
}

// The library's codebook for codebook b, the one whose codewords cost least; its number, or -1
static int32_t vs_choose(vsetup *s, const sb_books *lib, uint32_t b) {
  if (!s->lib) {
    if (!(s->lib = calloc(lib->n ? lib->n : 1, sizeof *s->lib))) return -1;
    for (uint32_t i = 0; i < lib->n; i++) {
      rd r = {lib->book[i], (uint64_t)lib->avail[i] * 8, 0, 0};
      if (!vb_read(&r, &s->lib[i], 1)) vb_free(&s->lib[i]);
    }
  }
  vrole ro = vs_role(s, b);
  for (;;) {
    int32_t best = -1;
    double low = 0;
    for (uint32_t i = 0; i < lib->n; i++) {
      double cost = vb_cost(&s->src[b], &s->lib[i], ro);
      if (cost >= 0 && (best < 0 || cost < low)) best = (int32_t)i, low = cost;
    }
    if (best < 0 || vb_codes(&s->lib[best])) return best;
    vb_free(&s->lib[best]);  // lengths that are no code: not one to write with
  }
}

// The setup header p[0..n) as the game's setup packet in w, and its parts in *s (the modes: how many, which have
// long blocks, their mappings): 1, or 0 with err
static int setup(const uint8_t *p, size_t n, unsigned channels, const sb_books *lib, wr *w, vsetup *s, uint8_t long_[64],
                 uint32_t *nmodes, char *err, size_t errlen) {
  if (n < 8 || memcmp(p, "\5vorbis", 7)) return fail(err, errlen, "no Vorbis setup header");
  rd r = {p + 7, (uint64_t)(n - 7) * 8, 0, 0};
  int32_t id[256];
  s->books = get(&r, 8) + 1;
  for (uint32_t b = 0; b < s->books; b++) {
    // the codebook in each form it can have in the library (one when its lengths are ordered, else one for each
    // width of the length field from the least that holds them), until the library has one
    id[b] = -1;
    rd at = r;
    for (unsigned width = 0, least = 0; width <= 7 && id[b] < 0; width++) {
      wr bw = {0};
      at = r;
      if (book_packed(&at, &bw, width, &least)) id[b] = book_find(lib, bw.d, bw.n);
      free(bw.d);
      if (at.bad) return fail(err, errlen, "the setup header ends in codebook %u", b);
      if (!least) break;
      if (width + 1 < least) width = least - 1;
    }
    // and by what it decodes to, for when the library has it only with other codewords (a codebook the library has
    // as it is but that cannot be read so is kept, and the stream is not written again)
    rd packed = at;
    at = r;
    if (!vb_read(&at, &s->src[b], 0)) {
      vb_free(&s->src[b]);
      if (id[b] >= 0) at = packed;
      else if (at.bad) return fail(err, errlen, "the setup header ends in codebook %u", b);
      else return fail(err, errlen, "codebook %u of %u is not one the game has", b, s->books);
    }
    r = at;
    s->dst[b] = id[b] >= 0 ? &s->src[b] : 0;
    if (id[b] < 0) s->recode = 1;
  }
  wr rest = {0};  // what follows the codebooks, written after their numbers
  for (uint32_t i = get(&r, 6) + 1; i; i--)
    if (get(&r, 16)) return free(rest.d), fail(err, errlen, "an unknown time domain transform");
  s->floors = pass(&r, &rest, 6) + 1;
  for (uint32_t i = 0; i < s->floors && !r.bad; i++) {
    if (get(&r, 16) != 1) return free(rest.d), fail(err, errlen, "a floor of type 0");
    floor1(&r, &rest, &s->floor[i]);
  }
  s->residues = pass(&r, &rest, 6) + 1;
  for (uint32_t i = 0; i < s->residues && !r.bad; i++) {
    uint32_t type = get(&r, 16);
    if (type > 2) return free(rest.d), fail(err, errlen, "an unknown residue type");
    put(&rest, type, 2);
    s->residue[i].type = type;
    residue(&r, &rest, &s->residue[i]);
  }
  s->mappings = pass(&r, &rest, 6) + 1;
  for (uint32_t i = 0; i < s->mappings && !r.bad; i++) {
    if (get(&r, 16)) return free(rest.d), fail(err, errlen, "an unknown mapping type");
    mapping(&r, &rest, channels, &s->mapping[i]);
  }
  *nmodes = pass(&r, &rest, 6) + 1;
  for (uint32_t i = 0; i < *nmodes; i++) {
    long_[i] = (uint8_t)pass(&r, &rest, 1);
    if (get(&r, 16) | get(&r, 16)) return free(rest.d), fail(err, errlen, "an unknown window or transform");
    s->mode_map[i] = pass(&r, &rest, 8);
  }
  if (!get(&r, 1) || r.bad) return free(rest.d), fail(err, errlen, "the setup header is cut short");
  if (s->recode) {
    // every codebook the library lacks as it is, by what it decodes to; then all of them read, to write the audio
    // again (a stream whose parts refer to what is not there would not play: no decoder takes it)
    int sound = vs_sound(s, channels);
    for (uint32_t i = 0; i < *nmodes; i++) sound &= s->mode_map[i] < s->mappings;
    if (!sound) return free(rest.d), fail(err, errlen, "a damaged setup header");
    for (uint32_t b = 0; b < s->books; b++) {
      if (id[b] >= 0 && !s->src[b].len) return free(rest.d), fail(err, errlen, "codebook %u of %u is not one the game has", b, s->books);
      if (id[b] < 0 && (id[b] = vs_choose(s, lib, b)) >= 0) s->dst[b] = &s->lib[id[b]];
      if (id[b] < 0) return free(rest.d), fail(err, errlen, "codebook %u of %u is not one the game has", b, s->books);
      if (!vb_codes(&s->src[b])) return free(rest.d), fail(err, errlen, "codebook %u of %u is damaged", b, s->books);
    }
  }
  put(w, s->books - 1, 8);
  for (uint32_t b = 0; b < s->books; b++) put(w, (uint32_t)id[b], 10);
  rd all = {rest.d, rest.n, 0, 0};
  for (uint64_t left = rest.n; left;) {
    unsigned take = left < 32 ? (unsigned)left : 32;
    pass(&all, w, take);
    left -= take;
  }
  free(rest.d);
  if (w->bad || rest.bad) return fail(err, errlen, "out of memory");
  return 1;
}

// --- an audio packet, its codewords written again ----------------------------------------------------------------
// The same walk as a decoder's (libvorbis' floor1_inverse1, mapping0_inverse, res0/res1/res2_inverse): where a decoder
// would stop reading, so does this, and what it would not read is left out.
static uint32_t rpass(rd *r, wr *w, unsigned n) {
  uint32_t v = get(r, n);
  if (!r->bad) put(w, v, n);
  return v;
}

static int32_t recode_word(rd *r, wr *w, const vsetup *s, uint32_t book) {
  int32_t e = vb_decode(r, &s->src[book]);
  if (e >= 0) vb_encode(w, s->dst[book], (uint32_t)e);
  return e;
}

// 1 when the channel has a floor (and so its residue is read)
static int recode_floor(rd *r, wr *w, const vsetup *s, const vfloor *f) {
  static const unsigned yb[4] = {8, 7, 7, 6};  // the bits of the first two values: ilog(256, 128, 86 or 64 less 1)
  if (rpass(r, w, 1) != 1 || r->bad) return 0;
  rpass(r, w, yb[f->mult - 1]), rpass(r, w, yb[f->mult - 1]);
  for (uint32_t i = 0; i < f->parts; i++) {
    uint32_t c = f->cls[i], subs = f->subs[c];
    int32_t cval = 0;
    if (subs && (cval = recode_word(r, w, s, f->master[c])) < 0) return 0;
    for (uint32_t k = 0; k < f->dim[c]; k++) {
      int32_t b = f->sub[c][(uint32_t)cval & ((1u << subs) - 1)];
      cval = (int32_t)((uint32_t)cval >> subs);
      if (b >= 0 && recode_word(r, w, s, (uint32_t)b) < 0) return 0;
    }
  }
  return 1;
}

// One submap's residue: ch channels of blocks of n, nz which have floors
static void recode_residue(rd *r, wr *w, const vsetup *s, const vresidue *v, const int *nz, unsigned ch, unsigned n) {
  uint32_t used = 0, ppw = s->src[v->classbook].dim, stages = 0;
  for (unsigned j = 0; j < ch; j++) used += nz[j] != 0;
  if (!used) return;
  uint32_t lanes = v->type == 2 ? 1 : used;
  uint64_t max = v->type == 2 ? (uint64_t)n * ch / 2 : n / 2, end = v->end < max ? v->end : max;
  if (end <= v->begin) return;
  uint32_t partvals = (uint32_t)((end - v->begin) / v->grouping), stride = partvals + ppw;
  uint8_t *cls = malloc((size_t)lanes * stride);
  if (!cls) return;
  for (uint32_t c = 0; c < v->classes; c++)
    if (ilog(v->stages[c]) > stages) stages = ilog(v->stages[c]);
  for (uint32_t st = 0; st < stages; st++)
    for (uint32_t i = 0, l = 0; i < partvals; l++) {
      if (!st)
        for (uint32_t j = 0; j < lanes; j++) {
          int32_t t = recode_word(r, w, s, v->classbook);
          if (t < 0 || (uint32_t)t >= v->partvals) goto out;
          for (uint32_t k = 0, val = (uint32_t)t, mult = v->partvals / v->classes; k < ppw; k++, mult /= v->classes)
            cls[j * stride + l * ppw + k] = (uint8_t)(val / mult), val %= mult;
        }
      for (uint32_t k = 0; k < ppw && i < partvals; k++, i++)
        for (uint32_t j = 0; j < lanes; j++) {
          uint32_t c = cls[j * stride + l * ppw + k];
          if (!(v->stages[c] >> st & 1) || !s->src[v->book[c][st]].used) continue;
          uint32_t book = (uint32_t)v->book[c][st], dim = s->src[book].dim, words;
          if (v->type == 0) words = v->grouping / dim;
          else if (v->type == 1) words = (v->grouping + dim - 1) / dim;
          else {
            uint64_t off = (uint64_t)i * v->grouping + v->begin;
            uint64_t vals = ((off + v->grouping) / ch - off / ch) * ch;
            words = (uint32_t)((vals + dim - 1) / dim);
          }
          for (uint32_t q = 0; q < words; q++)
            if (recode_word(r, w, s, book) < 0) goto out;
        }
    }
out:
  free(cls);
}

static void recode(rd *r, wr *w, const vsetup *s, uint32_t mode, unsigned channels, unsigned n) {
  const vmapping *m = &s->mapping[s->mode_map[mode]];
  int nz[2] = {0, 0};
  for (unsigned c = 0; c < channels; c++) nz[c] = recode_floor(r, w, s, &s->floor[m->floor[m->mux[c]]]);
  for (uint32_t k = 0; k < m->steps; k++)
    if (nz[m->mag[k]] || nz[m->ang[k]]) nz[m->mag[k]] = nz[m->ang[k]] = 1;
  for (uint32_t i = 0; i < m->submaps; i++) {
    int bz[2];
    unsigned in = 0;
    for (unsigned c = 0; c < channels; c++)
      if (m->mux[c] == i) bz[in++] = nz[c];
    recode_residue(r, w, s, &s->residue[m->residue[i]], bz, in, n);
  }
}

// --- the file ----------------------------------------------------------------------------------------------------
typedef struct {
  uint8_t *d;
  size_t n, cap;
  int bad;
} buf;

static void add(buf *b, const void *p, size_t n) {
  if (b->bad) return;
  if (n > b->cap - b->n) {
    size_t cap = b->cap ? b->cap * 2 : 1 << 16;
    while (cap - b->n < n) cap *= 2;
    uint8_t *d = realloc(b->d, cap);
    if (!d) {
      b->bad = 1;
      return;
    }
    b->d = d, b->cap = cap;
  }
  if (n) memcpy(b->d + b->n, p, n);
  b->n += n;
}
static void add16(buf *b, uint32_t v) { add(b, (uint8_t[]){(uint8_t)v, (uint8_t)(v >> 8)}, 2); }
static void add32(buf *b, uint32_t v) { add(b, (uint8_t[]){(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)}, 4); }

typedef struct {
  const sb_books *lib;
  vsetup *vs;
  char *err;
  size_t errlen;
  int failed;
  uint32_t seen;  // packets so far
  unsigned channels, bs[2], exp[2], mode_bits;
  uint32_t rate, nmodes;
  uint8_t long_[64];
  buf body, seek;  // setup packet and audio packets; the seek table
  size_t first;    // where the audio packets start in body
  uint32_t audio, largest, prev;
  uint64_t frames, granule;  // decoded by the block sizes; the last page's
  uint64_t seek_frames, seek_off;
} conv;

// One packet of the stream, in order; granule: of the page it ends on when it is the last to end there, else -1
static int packet(conv *c, const uint8_t *p, size_t n, int64_t granule) {
  uint32_t k = c->seen++;
  if (k == 0) {
    if (n < 30 || memcmp(p, "\1vorbis", 7) || p[7] | p[8] | p[9] | p[10])
      return fail(c->err, c->errlen, "not a Vorbis stream");
    c->channels = p[11];
    c->rate = (uint32_t)p[12] | (uint32_t)p[13] << 8 | (uint32_t)p[14] << 16 | (uint32_t)p[15] << 24;
    c->exp[0] = p[28] & 15, c->exp[1] = p[28] >> 4;
    c->bs[0] = 1u << c->exp[0], c->bs[1] = 1u << c->exp[1];
    if (c->channels < 1 || c->channels > 2) return fail(c->err, c->errlen, "%u channels: one or two are known", c->channels);
    if (!c->rate || c->exp[0] < 6 || c->exp[1] > 13 || c->exp[0] > c->exp[1]) return fail(c->err, c->errlen, "a damaged Vorbis header");
    return 1;
  }
  if (k == 1) return 1;  // the comments
  if (k == 2) {
    wr w = {0};
    int ok = setup(p, n, c->channels, c->lib, &w, c->vs, c->long_, &c->nmodes, c->err, c->errlen);
    size_t len = (size_t)((w.n + 7) / 8);
    if (ok && len > 0xffff) ok = fail(c->err, c->errlen, "the setup is too large");
    if (ok) add16(&c->body, (uint32_t)len), add(&c->body, w.d, len);
    free(w.d);
    c->mode_bits = ilog(c->nmodes - 1);
    c->first = c->body.n;
    return ok;
  }
  // audio: the type bit goes, and after the mode number a long block's two window flags (but for a stream whose two
  // block sizes are one: its packets keep both, as Wwise has them); the rest is as it is, or its codewords written again
  rd r = {p, (uint64_t)n * 8, 0, 0};
  if (!n || get(&r, 1)) return 1;  // not audio: nothing to play
  wr w = {0};
  int whole = c->exp[0] == c->exp[1];
  if (whole) put(&w, 0, 1);
  uint32_t mode = pass(&r, &w, c->mode_bits);
  if (mode >= c->nmodes) {
    free(w.d);
    return fail(c->err, c->errlen, "a packet of a mode the stream lacks");
  }
  if (c->long_[mode]) {
    if (whole) pass(&r, &w, 2);
    else get(&r, 2);
  }
  if (c->vs->recode) recode(&r, &w, c->vs, mode, c->channels, c->bs[c->long_[mode]]);
  else
    for (uint64_t left = r.n - r.p; left && !r.bad;) {
      unsigned take = left < 32 ? (unsigned)left : 32;
      pass(&r, &w, take);
      left -= take;
    }
  size_t len = (size_t)((w.n + 7) / 8);
  int ok = (c->vs->recode || !r.bad) && !w.bad && len <= 0xffff;  // a packet cut short: a decoder stops there too
  if (ok) {
    uint32_t cur = c->bs[c->long_[mode]];
    if (c->audio) c->frames += (c->prev + cur) / 4;
    c->prev = cur;
    // a seek entry for this packet when the last is far enough back, in frames or (a dense stream) in bytes
    uint64_t off = c->body.n, f = c->frames;  // frames decoded through this packet
    if (c->audio && (f - c->seek_frames >= SEEK_FRAMES || off - c->seek_off >= 0xc000)) {
      if (f - c->seek_frames > 0xffff || off - c->seek_off > 0xffff) ok = 0;
      else add16(&c->seek, (uint32_t)(f - c->seek_frames)), add16(&c->seek, (uint32_t)(off - c->seek_off));
      c->seek_frames = f, c->seek_off = off;
    }
    add16(&c->body, (uint32_t)len), add(&c->body, w.d, len);
    if (len > c->largest) c->largest = (uint32_t)len;
    c->audio++;
    if (granule > 0) c->granule = (uint64_t)granule;
  }
  free(w.d);
  return ok ? 1 : fail(c->err, c->errlen, "a packet that cannot be written (packet %u)", k);
}

uint8_t *sb_wem_from_ogg(const uint8_t *ogg, size_t n, const sb_books *lib, size_t *out_n, char *err, size_t errlen) {
  conv c = {.lib = lib, .vs = calloc(1, sizeof(vsetup)), .err = err, .errlen = errlen};
  buf cur = {0}, out = {0};
  uint8_t *res = 0;
  if (errlen) err[0] = 0;
  // the pages of the first stream: a packet is its segments up to one shorter than 255
  uint32_t serial = 0;
  int have_serial = 0, ok = c.vs ? 1 : fail(err, errlen, "out of memory");
  size_t o = 0;
  while (ok && o + 27 <= n) {
    if (memcmp(ogg + o, "OggS", 4) || ogg[o + 4]) {
      ok = fail(err, errlen, o ? "damaged Ogg pages" : "not an Ogg file");
      break;
    }
    unsigned nseg = ogg[o + 26];
    if (o + 27 + nseg > n) break;  // cut short: what was whole is played
    uint32_t ser = (uint32_t)ogg[o + 14] | (uint32_t)ogg[o + 15] << 8 | (uint32_t)ogg[o + 16] << 16 | (uint32_t)ogg[o + 17] << 24;
    int64_t granule = 0;
    for (int i = 7; i >= 0; i--) granule = (int64_t)((uint64_t)granule << 8 | ogg[o + 6 + i]);
    const uint8_t *lace = ogg + o + 27;
    size_t q = o + 27 + nseg, total = 0;
    unsigned ends = 0;
    for (unsigned i = 0; i < nseg; i++) total += lace[i], ends += lace[i] < 255;
    if (q + total > n) break;
    if (!have_serial) serial = ser, have_serial = 1;
    if (ser == serial) {
      if (!(ogg[o + 5] & 1) && cur.n) cur.n = 0;  // a page that does not continue a packet: the open one is lost
      for (unsigned i = 0; i < nseg && ok; i++) {
        add(&cur, ogg + q, lace[i]);
        q += lace[i];
        if (lace[i] < 255) {
          ok = !cur.bad && packet(&c, cur.d, cur.n, --ends ? -1 : granule);
          cur.n = 0;
        }
      }
    }
    o = o + 27 + nseg + total;
  }
  if (ok && !o) ok = fail(err, errlen, "not an Ogg file");
  if (ok && (c.seen < 4 || !c.audio)) ok = fail(err, errlen, "no audio in the stream");
  if (ok && (cur.bad || c.body.bad || c.seek.bad)) ok = fail(err, errlen, "out of memory");
  if (ok) {
    // the length as played: the last page's granule position when it cuts the last block short
    uint64_t frames = c.granule && c.granule <= c.frames ? c.granule : c.frames, extra = c.frames - frames;
    uint64_t data = c.seek.n + c.body.n;
    if (frames > 0xffffffffu || extra > 0xffff || data > 0xfffffff0u - 0x100) ok = fail(err, errlen, "the stream is too long");
    if (ok) {
      uint32_t mask = c.channels == 1 ? 4 : 3;
      add(&out, "RIFF", 4), add32(&out, (uint32_t)(4 + 8 + 0x42 + 8 + data));
      add(&out, "WAVEfmt ", 8), add32(&out, 0x42);
      add16(&out, 0xffff), add16(&out, c.channels), add32(&out, c.rate);
      add32(&out, frames ? (uint32_t)(data * c.rate / frames) : 0), add16(&out, 0), add16(&out, 0);
      add16(&out, 0x30), add16(&out, 0), add32(&out, mask);
      add32(&out, (uint32_t)frames), add32(&out, (uint32_t)c.first), add32(&out, (uint32_t)c.body.n);
      add16(&out, 0), add16(&out, (uint32_t)extra);
      add32(&out, (uint32_t)c.seek.n), add32(&out, (uint32_t)(c.seek.n + c.first));
      add16(&out, c.largest), add16(&out, (uint32_t)extra);
      add32(&out, SETUP_ROOM), add32(&out, SETUP_ROOM);
      add32(&out, (uint32_t)crc32(0, c.body.d + 2, (uInt)(c.first - 2)));
      add(&out, (uint8_t[]){(uint8_t)c.exp[0], (uint8_t)c.exp[1]}, 2);
      add(&out, "data", 4), add32(&out, (uint32_t)data);
      add(&out, c.seek.d, c.seek.n), add(&out, c.body.d, c.body.n);
      if (out.bad) ok = fail(err, errlen, "out of memory");
    }
  }
  if (ok) res = out.d, *out_n = out.n;
  else free(out.d);
  free(cur.d), free(c.body.d), free(c.seek.d);
  vs_free(c.vs, lib);
  return res;
}
