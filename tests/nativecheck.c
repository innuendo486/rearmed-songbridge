// rearmed-mods' own reader of RS Extended Range's native format (its src/seven_native_core.c, linked from that
// checkout: RS_MODS), run on what Song Bridge writes, so that the native charts and manifests made of a feedpak are
// checked by the code that will read them in the game. tests/run_sng_test.py and tests/run_feedsong_test.py drive it.
//   nativecheck sng IN OUT        an inflated SNXR chart turned into the Seven-String unit's form: "ok", or the status
//   nativecheck manifest IN OUT   a manifest or .hsan with its native arrangements' Tuning rewritten:
//                                 "rewritten R bad B", or "none"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "seven_native.h"

static unsigned char *slurp(const char *path, size_t *n) {
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  fseek(f, 0, SEEK_END);
  long len = ftell(f);
  fseek(f, 0, SEEK_SET);
  unsigned char *d = malloc((size_t)len + 1);
  if (!d || fread(d, 1, (size_t)len, f) != (size_t)len) exit(2);
  fclose(f);
  d[len] = 0, *n = (size_t)len;
  return d;
}

static void spit(const char *path, const void *d, size_t n) {
  FILE *f = fopen(path, "wb");
  if (!f || fwrite(d, 1, n, f) != n || fclose(f)) exit(2);
}

int main(int argc, char **argv) {
  size_t n;
  unsigned char *in = argc == 4 ? slurp(argv[2], &n) : 0;
  if (!in) {
    fprintf(stderr, "usage: nativecheck sng|manifest IN OUT\n");
    return 2;
  }
  if (!strcmp(argv[1], "sng")) {
    unsigned char *out = malloc(n ? n : 1);
    char why[200];
    seven_native_status st = seven_native_sng(in, n, out, why, sizeof why);
    if (st != SEVEN_NATIVE_OK) {
      printf("status %d: %s\n", (int)st, why);
      return 0;
    }
    spit(argv[3], out, n);
    printf("ok\n");
    return 0;
  }
  if (!strcmp(argv[1], "manifest")) {
    char *out = 0;
    size_t on = 0;
    int rewritten = 0, bad = 0;
    if (!seven_native_manifest((const char *)in, n, &out, &on, &rewritten, &bad)) {
      printf("none\n");
      return 0;
    }
    spit(argv[3], out, on);
    printf("rewritten %d bad %d\n", rewritten, bad);
    return 0;
  }
  return 2;
}
