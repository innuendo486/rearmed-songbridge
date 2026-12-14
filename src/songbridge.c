// The file provider: in the game's dlc folder and below, an archive of the other platform (x_p.psarc in the Mac
// edition, x_m.psarc in Learn & Play) is listed under this edition's suffix and served as this edition's archive
// (psarc.c); its own name is left out of the listing. A song (by its key: the archive's xblock names) is shown
// once: an archive of this edition's own wins over one of the other's, and of two of the other's the first by path.
// A file that is not a whole archive is left as it is. An RS Extended Range native package (x_rsxr_p.psarc, magic
// PSXR) is an archive like any other here (x_rsxr_p.psarc listed as x_rsxr_m.psarc and the reverse), served as it is
// but for its platform's parts: its magic, plain table of contents and plain song files kept (psarc.c).
//
// A feedpak (x.feedpak, a zip file or a folder: feedsong.h) there is listed as x with this edition's suffix and served
// as the song archive made of it, under the same rules: its song is shown once, and an archive wins over a package.
// A package is also left out when the game has its song by artist and title already, in an archive shown, its own
// songs.psarc or an earlier package (a package converted from an archive has a key of its own), unless the settings
// say hide_duplicate_feedpaks = off. The sizes of what it is made of are kept in ~/Library/Caches/RS Re-ARMed/songbridge, on Linux
// ~/.cache/rs-rearmed/songbridge (RS_SONGBRIDGE_CACHE names another folder), which can be deleted at any time. A
// package not known there is made whole once to learn them, a quarter of a second or more: the packages a walk finds
// new are made on as many threads as the processor has (make_paks), as the game waits for the listing either way.
//
// The dlc folder is the last folder named "dlc" on a path. It is walked when the game lists a folder in it (again
// when that was more than sb_rescan_ms ago; a file is read again only when its size or date changed).
#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "feedsong.h"
#include "sng.h"
#include "psarc.h"
#include "yyjson.h"
#ifdef SB_TEST  // tests/sbtest.c starts it, for either edition
#include "rc_file.h"
#else
#include "rc_mod.h"
#endif

// The mod's version, where the installer app finds it in the file (app/Sources/SongBridgeApp/Installer.swift)
#ifndef SB_VERSION
#define SB_VERSION "0"
#endif
__attribute__((used)) const char sb_version_tag[] = "songbridge-version:" SB_VERSION;

#define SFX_LEN 8  // "_m.psarc"
#define MAX_ROOTS 8
#define MAX_DEPTH 8

int sb_rescan_ms = 500;

typedef struct arch {
  char *real, *lreal;    // the file; lower case
  char *lvpath, *vname;  // other platform's: the path it is served at (lower case), the name it is listed by
  int64_t size, mtime;
  int foreign, parsed, valid, shown, virt_failed, keep, dead, handles;
  int pak;      // a feedpak (foreign too: it is served, never read by the game itself)
  sb_arc *arc;  // other platform's
  sb_virt *virt;
  sb_feedsong *song;  // a feedpak's archive
  char **keys;
  int nkeys;
  char **names;  // its songs by artist and title (song_name), once read (named)
  int nnames, named;
} arch;

typedef struct {
  char *path, *lpath;
  arch **a;      // by lreal
  arch **shown;  // by lvpath
  int n, nshown, scanned;
  uint64_t at;
  arch *disc;  // the game's own songs (songs.psarc beside the folder), once its songs are wanted by artist and title
} root;

typedef struct {
  arch *a;
  int fd;
  _Atomic uint64_t reads, bytes, upto;  // for the log: how much of it the game read
} handle;

static int own = -1;
static const char *sfx[2] = {"_m.psarc", "_p.psarc"};
static root roots[MAX_ROOTS];
static int nroots;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;

// The mod's own files where nothing names another place: the settings in RS Re-ARMed's folder, the cache among the
// user's caches. On the Mac ~/Library/Application Support/RS Re-ARMed/NAME and ~/Library/Caches/RS Re-ARMed/songbridge/
// NAME; on Linux, RS Re-ARMed's home there (RS_NATIVE_HOME, else $XDG_DATA_HOME/rs-rearmed, else
// ~/.local/share/rs-rearmed) and $XDG_CACHE_HOME/rs-rearmed/songbridge (else ~/.cache/rs-rearmed/songbridge). 1, or 0
// with no home to put it in.
static int own_path(char *out, size_t n, int cache, const char *name) {
  const char *home = getenv("HOME");
#ifdef __linux__
  const char *e = getenv(cache ? "XDG_CACHE_HOME" : "RS_NATIVE_HOME"), *x = cache ? 0 : getenv("XDG_DATA_HOME");
  int k;
  if (!cache && e && *e) k = snprintf(out, n, "%s/%s", e, name);
  else if (cache && e && *e == '/') k = snprintf(out, n, "%s/rs-rearmed/songbridge/%s", e, name);
  else if (!cache && x && *x == '/') k = snprintf(out, n, "%s/rs-rearmed/%s", x, name);
  else if (home && *home) k = snprintf(out, n, cache ? "%s/.cache/rs-rearmed/songbridge/%s" : "%s/.local/share/rs-rearmed/%s", home, name);
  else return 0;
#else
  if (!home) return 0;
  int k = snprintf(out, n, cache ? "%s/Library/Caches/RS Re-ARMed/songbridge/%s" : "%s/Library/Application Support/RS Re-ARMed/%s",
                   home, name);
#endif
  if (k < 0 || (size_t)k >= n) return 0;
  if (cache) {  // the folder, without the slash after it
    size_t l = strlen(out);
    while (l > 1 && out[l - 1] == '/') out[--l] = 0;
  }
  return 1;
}

static int verbose(void) {
  static int on = -1;
  if (on < 0) {
    // RS_SONGBRIDGE_LOG, or (the game is started as an app, with no place for a variable) a file named "trace" in
    // the cache folder
    const char *e = getenv("RS_SONGBRIDGE_LOG");
    char flag[PATH_MAX];
    on = e && *e && *e != '0';
    if (!on && own_path(flag, sizeof flag, 1, "trace")) on = !access(flag, F_OK);
    sb_feedsong_log = on;
  }
  return on;
}

static uint64_t now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static char *lower(const char *s) {
  char *l = strdup(s);
  for (char *p = l; l && *p; p++) *p = (char)tolower((unsigned char)*p);
  return l;
}

// 0 mac, 1 pc: the platform path's suffix names; -1 none
static int platform_of(const char *path) {
  size_t n = strlen(path);
  if (n <= SFX_LEN) return -1;
  for (int k = 0; k < 2; k++)
    if (!strcasecmp(path + n - SFX_LEN, sfx[k])) return k;
  return -1;
}

// 1 when the name is a feedpak's
static int pak_name(const char *name) {
  size_t n = strlen(name);
  return n > 8 && !strcasecmp(name + n - 8, ".feedpak");
}

// --- what a feedpak's archive needs of the game ----------------------------------------------------------------------
// The game's Vorbis codebook library (ak_vorbis_codebooks: a table of pointers to where each codebook starts, in one
// block), or 0 when this game does not name it. tests/sbtest.c has its own, from a file.
#ifdef SB_TEST
const sb_books *sb_test_books(void);
static const sb_books *books(void) { return sb_test_books(); }
#else
#define BOOK_SLACK 0x400  // the table does not say where the last codebook ends
static sb_books game_books;
static void books_once(void) {
  uint64_t a = RC_ADDR(ak_vorbis_codebooks);
  int64_t n = RC_OFF(ak_vorbis_codebook_count);
  if (!a || n == RC_NO_OFF || n < 1 || n > 4096) return;
  const uint8_t *table = (const uint8_t *)(uintptr_t)RC_A(a);
  const uint8_t **book = calloc((size_t)n, sizeof *book);
  size_t *avail = calloc((size_t)n, sizeof *avail);
  if (!book || !avail) return;
  for (int64_t i = 0; i < n; i++)
    if (!(book[i] = rc_mod_ptr(table + i * rc_guest_ptr_size)) || (i && book[i] <= book[i - 1])) return;
  for (int64_t i = 0; i < n; i++) avail[i] = i + 1 < n ? (size_t)(book[i + 1] - book[i]) + 8 : BOOK_SLACK;
  game_books = (sb_books){(uint32_t)n, book, avail};
}
static const sb_books *books(void) {
  static pthread_once_t once = PTHREAD_ONCE_INIT;
  pthread_once(&once, books_once);
  return game_books.n ? &game_books : 0;
}
#endif

// --- settings --------------------------------------------------------------------------------------------------------
// ~/Library/Application Support/RS Re-ARMed/songbridge.ini, on Linux songbridge.ini in RS Re-ARMed's home
// (RS_SONGBRIDGE_SETTINGS names another file), one for both editions, which the installer app writes: "name = value" lines, "#" a comment. Read once, when the mod starts.
//   extended_tones = on    a feedpak's arrangement changes to more tones than four: Tone_E to Tone_Z, which
//                          rearmed-mods' Seven-String Guitar plays (else, as without the setting, those changes are
//                          left out)
//   hide_duplicate_feedpaks = off
//                          a feedpak whose song an archive has by artist and title is shown as well (else, as without
//                          the setting, only the archive is)
static int hide_dups = 1;

static int setting_on(const char *v) {
  return !strcasecmp(v, "on") || !strcasecmp(v, "1") || !strcasecmp(v, "true") || !strcasecmp(v, "yes");
}

static void settings_read(void) {
  const char *e = getenv("RS_SONGBRIDGE_SETTINGS");
  char path[PATH_MAX], line[512];
  if (e && *e) snprintf(path, sizeof path, "%s", e);
  else if (!own_path(path, sizeof path, 0, "songbridge.ini")) return;
  FILE *f = fopen(path, "r");
  if (!f) return;
  while (fgets(line, sizeof line, f)) {
    char *k = line, *eq = strchr(line, '='), *v;
    while (*k == ' ' || *k == '\t') k++;
    if (!eq || *k == '#' || *k == ';') continue;
    *eq = 0, v = eq + 1;
    k[strcspn(k, " \t")] = 0;
    while (*v == ' ' || *v == '\t') v++;
    v[strcspn(v, " \t\r\n#;")] = 0;
    if (!strcasecmp(k, "extended_tones")) sb_feedsong_tones = setting_on(v) ? SB_SNG_MAX_TONES : 4;
    else if (!strcasecmp(k, "hide_duplicate_feedpaks")) hide_dups = setting_on(v);
  }
  fclose(f);
  if (sb_feedsong_tones > 4) fprintf(stderr, "[songbridge] feedpaks' tones past Tone_D: Tone_E to Tone_Z\n");
  if (!hide_dups) fprintf(stderr, "[songbridge] feedpaks of songs an archive has (by artist and title): shown as well\n");
}

static const char *cache_dir(void) {  // looked up once, whether there is one or not (make_paks' threads only read it)
  static char dir[PATH_MAX];
  static int looked;
  if (!looked) {
    looked = 1;
    const char *e = getenv("RS_SONGBRIDGE_CACHE");
    if (e && *e) snprintf(dir, sizeof dir, "%s", e);
    else if (!own_path(dir, sizeof dir, 1, "")) dir[0] = 0;
  }
  return dir[0] ? dir : 0;
}

// The length of the dlc folder's path in `path` (a folder when is_dir, else a file), 0 when it is in none
static size_t root_len(const char *path, int is_dir) {
  size_t n = strlen(path), best = 0;
  if (path[0] != '/') return 0;
  for (size_t i = 0; i < n;) {  // i at a '/'
    size_t j = i + 1;
    while (j < n && path[j] != '/') j++;
    if (j - i == 4 && !strncasecmp(path + i + 1, "dlc", 3) && (j < n || is_dir)) best = j;
    i = j;
  }
  return best;
}

// --- one archive -------------------------------------------------------------------------------------------------
static void arch_free(arch *a) {
  sb_feedsong_free(a->song);
  sb_virt_free(a->virt);
  sb_arc_free(a->arc);
  for (int i = 0; i < a->nkeys; i++) free(a->keys[i]);
  for (int i = 0; i < a->nnames; i++) free(a->names[i]);
  free(a->keys), free(a->names), free(a->real), free(a->lreal), free(a->lvpath), free(a->vname);
  free(a);
}
// Out of the table: freed with its last open file
static void arch_retire(arch *a) {
  if (a->handles) a->dead = 1;
  else arch_free(a);
}

static void add_key(void *ctx, const char *key) {
  arch *a = ctx;
  char **k = realloc(a->keys, (size_t)(a->nkeys + 1) * sizeof *k);
  if (!k) return;
  a->keys = k;
  if ((k[a->nkeys] = strdup(key))) a->nkeys++;
}

// --- a song by artist and title ----------------------------------------------------------------------------------
// A feedpak converted from an archive has a song key of its own (from the artist and the title), so the two are one
// song by their artist and title alone: those of the song list manifest (.hsan) each has, the package's as its
// archive gives them to the game.

// The artist and the title as one name that case, spaces and punctuation don't part: their letters and digits, in
// lower case (A to Z, and the UTF-8 of À to Þ; any other byte past ASCII as it is), "\x1f" between them (malloc'd); 0
// when either has none
static char *song_name(const char *artist, const char *title) {
  if (!artist || !title) return 0;
  char *s = malloc(strlen(artist) + strlen(title) + 2), *o = s;
  for (int k = 0; s && k < 2; k++) {
    const char *start = o;
    for (const unsigned char *p = (const unsigned char *)(k ? title : artist); *p; p++)
      if (p[0] == 0xc3 && p[1] >= 0x80 && p[1] <= 0x9e && p[1] != 0x97)  // (0xc3 0x97 is ×)
        *o++ = (char)p[0], *o++ = (char)(p[1] + 0x20), p++;
      else if (*p >= 0x80 || (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z')) *o++ = (char)*p;
      else if (*p >= 'A' && *p <= 'Z') *o++ = (char)(*p + 32);
    if (o == start) {
      free(s);
      return 0;
    }
    *o++ = k ? 0 : 0x1f;
  }
  return s;
}

// A song of the first Rocksmith's DLC (the RS1 compatibility pack's: DLCRS1Key) is one the game shows only when that
// DLC counts as owned, as it asks Steam for each: in RS Re-ARMed, its WIN32 AppID in RS_STEAM_OWNED, or "all" there.
// 1 for one it shows, or any other song.
static int rs1_owned(yyjson_val *at) {
  yyjson_val *key = yyjson_obj_get(at, "DLCRS1Key");
  if (!yyjson_is_arr(key) || !yyjson_arr_size(key)) return 1;
  yyjson_val *id = yyjson_obj_get(yyjson_arr_get_first(key), "WIN32");
  int64_t want = yyjson_is_int(id) ? yyjson_get_sint(id) : yyjson_is_str(id) ? atoll(yyjson_get_str(id)) : 0;
  const char *owned = getenv("RS_STEAM_OWNED");
  if (want <= 0 || !owned) return 0;
  if (!strcmp(owned, "all")) return 1;
  for (const char *p = owned; *p;) {  // (AppIDs with anything between them, as the Steam layer reads them)
    char *end;
    unsigned long long v = strtoull(p, &end, 10);
    if (end == p) {
      p++;
      continue;
    }
    if ((int64_t)v == want) return 1;
    p = end;
  }
  return 0;
}

// Each song a song list manifest names (its entries' ArtistName and SongName) that the game shows, once, into a's names
static void add_names(void *ctx, const char *json, size_t n) {
  arch *a = ctx;
  yyjson_doc *d = yyjson_read(json, n, 0);
  yyjson_val *entries = yyjson_obj_get(yyjson_doc_get_root(d), "Entries"), *k, *v;
  size_t i, max;
  if (yyjson_is_obj(entries))
    yyjson_obj_foreach(entries, i, max, k, v) {
      yyjson_val *at = yyjson_obj_get(v, "Attributes");
      if (!rs1_owned(at)) continue;
      char *s = song_name(yyjson_get_str(yyjson_obj_get(at, "ArtistName")), yyjson_get_str(yyjson_obj_get(at, "SongName")));
      int have = !s;
      for (int j = 0; j < a->nnames && !have; j++) have = !strcmp(a->names[j], s);
      char **g = have ? 0 : realloc(a->names, (size_t)(a->nnames + 1) * sizeof *g);
      if (g) a->names = g, g[a->nnames++] = s;
      else free(s);
    }
  yyjson_doc_free(d);
}

// a's songs by artist and title, read once: a package's from its archive (kept with the sizes), an archive's from
// the file
static void arch_names(arch *a) {
  if (a->named) return;
  a->named = 1;
  if (a->pak) {
    size_t n = 0;
    const char *h = a->song ? sb_feedsong_hsan(a->song, &n) : 0;
    if (h) add_names(a, h, n);
    return;
  }
  int fd = open(a->real, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return;
  sb_arc *arc = a->arc ? a->arc : sb_parse(fd, a->size);
  if (arc) sb_arc_each(arc, fd, ".hsan", add_names, a);
  if (arc != a->arc) sb_arc_free(arc);
  close(fd);
}

// The game's own songs, by artist and title: songs.psarc in the folder the dlc folder is in (read again when it
// changed; *fresh then 1), or 0 where there is none
static arch *disc_of(root *r, int *fresh) {
  char path[PATH_MAX];
  const char *slash = strrchr(r->path, '/');
  struct stat st;
  if (!slash || snprintf(path, sizeof path, "%.*s/songs.psarc", (int)(slash - r->path), r->path) >= (int)sizeof path ||
      stat(path, &st) || !S_ISREG(st.st_mode))
    return 0;
  arch *d = r->disc;
  if (d && (d->size != st.st_size || d->mtime != st.st_mtimespec.tv_sec)) arch_free(d), d = r->disc = 0;
  if (!d && (d = calloc(1, sizeof *d))) {
    if (!(d->real = strdup(path))) {
      free(d);
      return 0;
    }
    d->size = st.st_size, d->mtime = st.st_mtimespec.tv_sec;
    arch_names(d);
    r->disc = d;
    *fresh = 1;
  }
  return d;
}

// A set of names, by hash (the strings are the archives': the set only points at them)
typedef struct {
  const char **s;
  size_t cap, n;
} nameset;

static size_t name_hash(const char *s) {
  uint64_t h = 1469598103934665603ull;
  for (; *s; s++) h = (h ^ (uint8_t)*s) * 1099511628211ull;
  return (size_t)h;
}
static int ns_has(const nameset *t, const char *s) {
  for (size_t i = t->cap ? name_hash(s) & (t->cap - 1) : 0; t->cap && t->s[i]; i = (i + 1) & (t->cap - 1))
    if (!strcmp(t->s[i], s)) return 1;
  return 0;
}
static void ns_add(nameset *t, const char *s) {  // (out of memory: not added)
  if (ns_has(t, s)) return;
  if (2 * (t->n + 1) > t->cap) {
    size_t cap = t->cap ? 2 * t->cap : 1024;
    const char **g = calloc(cap, sizeof *g);
    if (!g) return;
    for (size_t j = 0; j < t->cap; j++)
      if (t->s[j]) {
        size_t i = name_hash(t->s[j]) & (cap - 1);
        while (g[i]) i = (i + 1) & (cap - 1);
        g[i] = t->s[j];
      }
    free(t->s);
    t->s = g, t->cap = cap;
  }
  size_t i = name_hash(s) & (t->cap - 1);
  while (t->s[i]) i = (i + 1) & (t->cap - 1);
  t->s[i] = s, t->n++;
}

static void arch_parse(arch *a);

// --- feedpaks made side by side ----------------------------------------------------------------------------------
// The packages of a walk not read yet, on a thread for each processor (at most MAKERS_MOST): each is read or made by
// itself (feedsong.c shares only what is read: the codebooks, the settings), and what this file shares is set up
// before the threads start (cache_dir, books, verbose). With a library of new ones the game waits minutes at its
// profile screen: the log counts them every MAKERS_SAY_MS. With the lock held, which the threads don't take.
#define MAKERS_MOST 16
#define MAKERS_SAY_MS 10000
#define MAKERS_STACK (8u << 20)  // a thread's stack as the main thread's (macOS gives another 512 KiB)
typedef struct {
  arch **a;
  int n;
  _Atomic int next, done, ready;  // ready: those served (one that can't be is read again at the next start)
  _Atomic uint64_t said;
} makers;

static void *maker(void *arg) {
  makers *m = arg;
  for (int i; (i = atomic_fetch_add(&m->next, 1)) < m->n;) {
    arch_parse(m->a[i]);
    if (m->a[i]->valid) atomic_fetch_add(&m->ready, 1);
    int done = atomic_fetch_add(&m->done, 1) + 1;
    uint64_t said = atomic_load(&m->said), t = now_ms();  // (in that order: t is never before said)
    if (done < m->n && t - said >= MAKERS_SAY_MS && atomic_compare_exchange_strong(&m->said, &said, t))
      fprintf(stderr, "[songbridge] feedpaks: %d of %d read (a new one is made once, and kept for the starts after)\n", done,
              m->n);
  }
  return 0;
}

static void make_paks(arch **a, int n) {
  long cpus = sysconf(_SC_NPROCESSORS_ONLN);
  int want = cpus < 1 ? 1 : cpus > MAKERS_MOST ? MAKERS_MOST : (int)cpus, nt = 0;
  if (want > n) want = n;
  uint64_t t0 = now_ms();
  makers m = {.a = a, .n = n};
  atomic_store(&m.said, t0);
  (void)cache_dir(), (void)books(), (void)verbose();  // what the threads read, set up now
  pthread_t th[MAKERS_MOST];
  pthread_attr_t at;
  int attr = want > 1 && !pthread_attr_init(&at);
  if (attr) pthread_attr_setstacksize(&at, MAKERS_STACK);
  for (; attr && nt < want - 1; nt++)  // and this thread too
    if (pthread_create(&th[nt], &at, maker, &m)) break;
  if (attr) pthread_attr_destroy(&at);
  maker(&m);
  for (int i = 0; i < nt; i++) pthread_join(th[i], 0);
  uint64_t took = now_ms() - t0;
  if (took >= MAKERS_SAY_MS || verbose())
    fprintf(stderr, "[songbridge] feedpaks: %d of %d ready in %.1f s, on %d threads\n", atomic_load(&m.ready), n,
            (double)took / 1000, nt + 1);
}

static void arch_parse(arch *a) {
  a->parsed = 1;
  if (a->pak) {  // the package's archive, from what was kept of it or made now (then this takes a moment)
    char err[400];
    if ((a->song = sb_feedsong_open(a->real, own, cache_dir(), books, err, sizeof err))) {
      a->valid = 1;
      add_key(a, sb_feedsong_key(a->song));
      if (*sb_feedsong_note(a->song)) fprintf(stderr, "[songbridge] %s: %s\n", a->real, sb_feedsong_note(a->song));
    } else {
      fprintf(stderr, "[songbridge] %s is not served: %s\n", a->real, err);
    }
    return;
  }
  int fd = open(a->real, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return;
  sb_arc *arc = sb_parse(fd, a->size);
  close(fd);
  if (!arc) return;
  a->valid = 1;
  sb_arc_keys(arc, add_key, a);
  if (a->foreign) a->arc = arc;
  else sb_arc_free(arc);
}

// 1 when the archive can be served
static int arch_ready(arch *a) { return a->pak ? a->song != 0 : a->virt != 0; }
static int64_t arch_size(const arch *a) { return a->pak ? sb_feedsong_size(a->song) : sb_virt_size(a->virt); }

static void arch_build(arch *a) {
  if (a->pak) return;
  int fd = open(a->real, O_RDONLY | O_CLOEXEC);
  if (fd >= 0) {
    a->virt = sb_virt_build(a->arc, fd, own);
    close(fd);
  }
  a->virt_failed = !a->virt;
}

// --- the folder --------------------------------------------------------------------------------------------------
typedef struct {
  arch **a;
  int n, cap;
} alist;

static void walk(const char *dir, int depth, alist *out) {
  DIR *d = opendir(dir);
  if (!d) return;
  for (struct dirent *e; (e = readdir(d));) {
    if (e->d_name[0] == '.') continue;
    int plat = platform_of(e->d_name), pak = pak_name(e->d_name);
    if (plat < 0 && !pak && e->d_type == DT_REG) continue;
    char path[PATH_MAX];
    struct stat st;
    if (snprintf(path, sizeof path, "%s/%s", dir, e->d_name) >= (int)sizeof path || stat(path, &st)) continue;
    if (S_ISDIR(st.st_mode) && !pak) {
      if (depth < MAX_DEPTH) walk(path, depth + 1, out);
      continue;
    }
    if (pak ? !S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode) : plat < 0 || !S_ISREG(st.st_mode)) continue;
    if (pak && S_ISDIR(st.st_mode)) {  // a package that is a folder changes when its manifest does
      char mf[PATH_MAX];
      struct stat ms;
      if (snprintf(mf, sizeof mf, "%s/manifest.yaml", path) < (int)sizeof mf && !stat(mf, &ms)) st.st_size = ms.st_size, st.st_mtimespec = ms.st_mtimespec;
    }
    if (out->n == out->cap) {
      arch **g = realloc(out->a, (size_t)(out->cap = out->cap ? out->cap * 2 : 256) * sizeof *g);
      if (!g) break;
      out->a = g;
    }
    arch *a = calloc(1, sizeof *a);
    if (!a) break;
    a->real = strdup(path), a->lreal = lower(path);
    a->size = st.st_size, a->mtime = st.st_mtimespec.tv_sec;
    a->pak = pak;
    a->foreign = pak || plat != own;
    if (a->foreign && a->real) {
      size_t n = strlen(path);
      // x_p.psarc is served as x_m.psarc, x.feedpak as x_m.psarc (".feedpak" and "_m.psarc" are as long)
      memcpy(path + n - SFX_LEN, sfx[own], SFX_LEN);
      a->lvpath = lower(path);
      a->vname = strdup(strrchr(path, '/') + 1);
    }
    if (!a->real || !a->lreal || (a->foreign && (!a->lvpath || !a->vname))) {
      arch_free(a);
      break;
    }
    out->a[out->n++] = a;
  }
  closedir(d);
}

static int by_lreal(const void *x, const void *y) { return strcmp((*(arch *const *)x)->lreal, (*(arch *const *)y)->lreal); }
static int by_lvpath(const void *x, const void *y) { return strcmp((*(arch *const *)x)->lvpath, (*(arch *const *)y)->lvpath); }
static int by_str(const void *x, const void *y) { return strcmp(*(char *const *)x, *(char *const *)y); }

static arch *find_real(const root *r, const char *lreal) {
  int lo = 0, hi = r->n - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2, c = strcmp(lreal, r->a[mid]->lreal);
    if (!c) return r->a[mid];
    if (c < 0) hi = mid - 1;
    else lo = mid + 1;
  }
  return 0;
}
static arch *find_shown(const root *r, const char *lvpath) {
  int lo = 0, hi = r->nshown - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2, c = strcmp(lvpath, r->shown[mid]->lvpath);
    if (!c) return r->shown[mid];
    if (c < 0) hi = mid - 1;
    else lo = mid + 1;
  }
  return 0;
}

static void scan(root *r) {
  alist fl = {0};
  walk(r->path, 0, &fl);
  if (fl.n) qsort(fl.a, (size_t)fl.n, sizeof *fl.a, by_lreal);
  // a file as it was keeps what is known of it
  for (int i = 0; i < fl.n; i++) {
    arch *old = find_real(r, fl.a[i]->lreal);
    if (old && !old->keep && old->size == fl.a[i]->size && old->mtime == fl.a[i]->mtime && !strcmp(old->real, fl.a[i]->real)) {
      arch_free(fl.a[i]);
      fl.a[i] = old;
      old->keep = 1;
    }
  }
  for (int i = 0; i < r->n; i++)
    if (!r->a[i]->keep) arch_retire(r->a[i]);
  free(r->a);
  free(r->shown);
  r->a = fl.a, r->n = fl.n, r->shown = 0, r->nshown = 0;

  int nforeign = 0, nvalid = 0, ndup = 0, ntaken = 0, npak = 0, nnamed = 0;
  // the packages not read yet, side by side
  arch **paks = calloc((size_t)r->n + 1, sizeof *paks);
  int npaks = 0;
  for (int i = 0; paks && i < r->n; i++)
    if (r->a[i]->pak && r->a[i]->foreign && !r->a[i]->parsed) paks[npaks++] = r->a[i];
  if (npaks > 1) make_paks(paks, npaks);
  free(paks);
  // archives before packages: of an archive and a package with one song, the archive is the one shown
  for (int pass = 0; pass < 2; pass++)
    for (int i = 0; i < r->n; i++) {
      arch *a = r->a[i];
      if (a->pak != pass) continue;
      a->keep = 0, a->shown = 0;
      if (!a->foreign) continue;
      nforeign++;
      if (!a->parsed) arch_parse(a);
      nvalid += a->valid;
    }
  if (nvalid) {
    // the songs this edition's own archives have
    char **keys = 0;
    size_t nkeys = 0, cap = 0;
    int oom = 0;
    for (int i = 0; i < r->n; i++) {
      arch *a = r->a[i];
      if (a->foreign) continue;
      if (!a->parsed) arch_parse(a);
      for (int k = 0; k < a->nkeys; k++) {
        if (nkeys == cap) {
          char **g = realloc(keys, (cap = cap ? cap * 2 : 1024) * sizeof *g);
          if (!g) {
            oom = 1;
            break;
          }
          keys = g;
        }
        keys[nkeys++] = a->keys[k];
      }
    }
    size_t nown = nkeys;
    if (nown) qsort(keys, nown, sizeof *keys, by_str);
    nameset seen = {0}, served = {0};  // the songs shown by artist and title; the names they are served by
    int named = 0;
    r->shown = calloc((size_t)nvalid, sizeof *r->shown);
    for (int k = 0; k < 2 * r->n && r->shown && !oom; k++) {
      arch *a = r->a[k % r->n];
      if (a->pak != k / r->n) continue;  // the other platform's archives first, then the packages
      if (!a->foreign || !a->valid || a->virt_failed) continue;
      if (find_real(r, a->lvpath) || ns_has(&served, a->lvpath)) {  // this edition's own archive has the name, or one
                                                                    // shown before (x_p.psarc's and x.feedpak's is one)
        ntaken++;
        continue;
      }
      int dup = 0;
      for (int k = 0; k < a->nkeys && !dup; k++) {
        dup = nown && bsearch(&a->keys[k], keys, nown, sizeof *keys, by_str) != 0;
        for (size_t j = nown; j < nkeys && !dup; j++) dup = !strcmp(keys[j], a->keys[k]);  // an earlier shown one's
      }
      if (dup) {
        ndup++;
        continue;
      }
      if (a->pak && hide_dups) {  // and a package whose song an archive shown has by artist and title
        if (!named) {  // the archives' songs, and the game's own, read when the first package comes (every archive's
                       // place is known by then)
          named = 1;
          uint64_t t0 = now_ms();
          int nread = 0;
          arch *disc = disc_of(r, &nread);
          for (int j = 0; disc && j < disc->nnames; j++) ns_add(&seen, disc->names[j]);
          for (int i = 0; i < r->n; i++) {
            arch *b = r->a[i];
            if (b->pak || !b->valid || (b->foreign && !b->shown)) continue;
            nread += !b->named;
            arch_names(b);
            for (int j = 0; j < b->nnames; j++) ns_add(&seen, b->names[j]);
          }
          uint64_t took = now_ms() - t0;
          if (took >= 1000 || verbose())
            fprintf(stderr, "[songbridge] the songs of %d archives read by artist and title in %.1f s (the game's own: %d)\n",
                    nread, (double)took / 1000, disc ? disc->nnames : 0);
        }
        arch_names(a);
        int same = 0;
        for (int j = 0; j < a->nnames && !same; j++) same = ns_has(&seen, a->names[j]);
        if (same) {
          ndup++, nnamed++;
          continue;
        }
      }
      if (!arch_ready(a)) arch_build(a);
      if (!arch_ready(a)) continue;
      if (nkeys + (size_t)a->nkeys > cap) {
        char **g = realloc(keys, (cap = (nkeys + (size_t)a->nkeys) * 2) * sizeof *g);
        if (!g) break;
        keys = g;
      }
      for (int k = 0; k < a->nkeys; k++) keys[nkeys++] = a->keys[k];
      if (a->pak && hide_dups)
        for (int j = 0; j < a->nnames; j++) ns_add(&seen, a->names[j]);
      ns_add(&served, a->lvpath);
      a->shown = 1;
      npak += a->pak;
      r->shown[r->nshown++] = a;
    }
    free(keys);
    free(seen.s), free(served.s);
    if (r->nshown) qsort(r->shown, (size_t)r->nshown, sizeof *r->shown, by_lvpath);
  }
  static int said_n = -1, said_dup = -1;
  if (verbose() || r->nshown != said_n || ndup + ntaken != said_dup) {
    char by_name[64] = "";
    if (nnamed) snprintf(by_name, sizeof by_name, ": %d feedpaks by artist and title", nnamed);
    fprintf(stderr, "[songbridge] %s: %d %s archives and feedpaks of %d served as %s (%d feedpaks); %d left out (the song or its name is there already%s), %d not served\n",
            r->path, r->nshown, sfx[!own], nforeign, sfx[own], npak, ndup + ntaken, by_name, nforeign - nvalid);
    said_n = r->nshown, said_dup = ndup + ntaken;
  }
  r->scanned = 1;
  r->at = now_ms();
}

// The dlc folder of path, walked when it never was or (fresh) when that was a while ago; 0 when path is in none.
// With the lock held.
static root *root_of(const char *path, int is_dir, int fresh) {
  size_t n = root_len(path, is_dir);
  if (!n || n >= PATH_MAX) return 0;
  char buf[PATH_MAX];
  memcpy(buf, path, n);
  buf[n] = 0;
  root *r = 0;
  for (int i = 0; i < nroots && !r; i++)
    if (!strcasecmp(roots[i].path, buf)) r = &roots[i];
  if (!r) {
    struct stat st;
    if (nroots == MAX_ROOTS || stat(buf, &st) || !S_ISDIR(st.st_mode)) return 0;
    r = &roots[nroots];
    *r = (root){.path = strdup(buf), .lpath = lower(buf)};
    if (!r->path || !r->lpath) return 0;
    nroots++;
  }
  if (!r->scanned || (fresh && now_ms() - r->at >= (uint64_t)sb_rescan_ms)) scan(r);
  return r;
}

// The other platform's archive served at path, or 0. With the lock held.
static arch *served(const char *path) {
  if (own < 0 || platform_of(path) != own) return 0;
  root *r = root_of(path, 0, 0);
  if (!r || !r->nshown) return 0;
  char *l = lower(path);
  arch *a = l ? find_shown(r, l) : 0;
  free(l);
  return a;
}

// --- the provider ------------------------------------------------------------------------------------------------
static void *p_open(void *user, const char *path, rc_file_info *info) {
  (void)user;
  if (own < 0 || platform_of(path) != own || !root_len(path, 0)) return 0;
  pthread_mutex_lock(&mu);
  arch *a = served(path);
  handle *h = a ? calloc(1, sizeof *h) : 0;
  if (h) {
    struct stat st;
    h->fd = open(a->real, O_RDONLY | O_CLOEXEC);
    // (a package is read by its own means, and one that is a folder is known by its manifest: only that it is there)
    if (h->fd < 0 || fstat(h->fd, &st) || (!a->pak && (st.st_size != a->size || st.st_mtimespec.tv_sec != a->mtime))) {
      if (h->fd >= 0) close(h->fd);  // gone or changed since it was listed: the next listing sees it
      free(h);
      h = 0;
    } else {
      h->a = a;
      a->handles++;
      *info = (rc_file_info){arch_size(a), a->mtime};
    }
  }
  pthread_mutex_unlock(&mu);
  if (h && verbose()) fprintf(stderr, "[songbridge] open %s (from %s)\n", path, a->real);
  return h;
}

static int64_t p_read(void *user, void *file, void *buf, uint64_t n, int64_t off) {
  (void)user;
  handle *h = file;
  int64_t r = h->a->pak ? sb_feedsong_read(h->a->song, buf, n, off) : sb_virt_read(h->a->virt, h->fd, buf, n, off);
  if (r > 0) {
    h->reads++;
    h->bytes += (uint64_t)r;
    if ((uint64_t)(off + r) > h->upto) h->upto = (uint64_t)(off + r);
  }
  return r;
}

static void p_close(void *user, void *file) {
  (void)user;
  handle *h = file;
  close(h->fd);
  if (verbose())
    fprintf(stderr, "[songbridge] close %s: %llu reads, %llu bytes, up to %llu\n", h->a->vname, (unsigned long long)h->reads,
            (unsigned long long)h->bytes, (unsigned long long)h->upto);
  pthread_mutex_lock(&mu);
  arch *a = h->a;
  if (--a->handles == 0) {
    if (a->dead) arch_free(a);
    else if (a->pak) sb_feedsong_drop(a->song);
    else sb_virt_drop(a->virt);
  }
  pthread_mutex_unlock(&mu);
  free(h);
}

static int p_stat(void *user, const char *path, rc_file_info *info) {
  (void)user;
  if (own < 0 || platform_of(path) != own || !root_len(path, 0)) return 0;
  pthread_mutex_lock(&mu);
  arch *a = served(path);
  if (a) *info = (rc_file_info){arch_size(a), a->mtime};
  pthread_mutex_unlock(&mu);
  return a != 0;
}

static void p_list(void *user, const char *dir, rc_file_add add, void *ctx) {
  (void)user;
  if (own < 0 || !root_len(dir, 1)) return;
  pthread_mutex_lock(&mu);
  root *r = root_of(dir, 1, 1);
  size_t n = strlen(dir);
  for (int i = 0; r && i < r->nshown; i++) {
    const arch *a = r->shown[i];
    const char *slash = strrchr(a->real, '/');
    if ((size_t)(slash - a->real) == n && !strncasecmp(a->real, dir, n)) add(ctx, a->vname);
  }
  pthread_mutex_unlock(&mu);
}

static int p_hide(void *user, const char *dir, const char *name) {
  (void)user;
  if (own < 0 || platform_of(name) != !own || !root_len(dir, 1)) return 0;
  char path[PATH_MAX];
  if (snprintf(path, sizeof path, "%s/%s", dir, name) >= (int)sizeof path) return 0;
  char *l = lower(path);
  pthread_mutex_lock(&mu);
  root *r = root_of(dir, 1, 0);
  arch *a = r && l ? find_real(r, l) : 0;
  int hide = a && a->foreign && a->valid && !a->virt_failed;
  pthread_mutex_unlock(&mu);
  free(l);
  return hide;
}

// Registers the provider for target ("mac-x64" or "win-x86"): 0, or -1
int sb_init(const char *target) {
  if (own >= 0) return 0;
  int t = target && !strcmp(target, "mac-x64") ? SB_MAC : target && !strcmp(target, "win-x86") ? SB_PC : -1;
  if (t < 0) {
    fprintf(stderr, "[songbridge] off: no archives known for target %s\n", target ? target : "(none)");
    return -1;
  }
  static const rc_file_provider p = {.open = p_open, .read = p_read, .close = p_close, .stat = p_stat, .list = p_list, .hide = p_hide};
  settings_read();
  if (rc_file_provide(&p)) return -1;
  own = t;
  fprintf(stderr, "[songbridge] %s: %s archives in dlc are read as %s\n", target, sfx[!own], sfx[own]);
  return 0;
}

#ifndef SB_TEST
__attribute__((constructor)) static void init(void) { sb_init(rc_target()); }
#endif
