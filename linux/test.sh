#!/bin/sh
# The tests that need no game, on Linux (x86-64 or arm64): what linux/ adds (linux/compat.c, the installer app's
# logic) and the repository's own tests that run there. linux/container-build.sh --test runs it in the build's
# container.
#   linux/test.sh
# RS_REARMED: the rs-rearmed checkout (default ~/src/rs-rearmed), whose tools/ read archives. What needs what is not
# here is skipped, with a line that says so: --test (the offline converter, SB_CONVERTER), --test-feed and
# --test-names (feedpaks, SB_PAKS: a folder of them), the sound's tests without sox and vgmstream-cli, and the parts
# of the others that need the game's codebook library (rearmed-mods' stems helper keeps a copy) or sample archives.
# EMULATED=1 (linux/container-build.sh for another architecture than the machine's, under qemu-user): the album art's
# test looks for no leaks, which LeakSanitizer can't do there, and says so.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
export RS_REARMED=${RS_REARMED:-$HOME/src/rs-rearmed}
# The sanitizers look for leaks at the end of a process on Linux, not on the Mac: the tests' programs leave what they
# read for the end, so that is left as on the Mac (the album art's test measures the memory of many rounds instead).
export ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=0}
out=$here/build
mkdir -p "$out"
cd "$here"

echo "== linux/compat"
# (plain char signed on arm64 Linux too, as build.sh compiles the mod there)
signed=
[ "$(${CC:-cc} -dumpmachine | cut -d- -f1)" != aarch64 ] || signed=-fsigned-char
${CC:-cc} $signed -std=gnu11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -include linux/compat/sb_linux.h -Ilinux/compat \
  linux/test_compat.c linux/compat.c -pthread -o "$out/test_compat"
"$out/test_compat"

echo "== the installer app"
python3 -m unittest discover -s linux/gui -p 'test_*.py'
echo "== a release's mod.json"
python3 release/test_mod_json.py

for t in --test-varc --test-pak --test-cache; do
  echo "== ./build.sh $t"
  ./build.sh $t
done
for t in sng songtext art; do
  echo "== tests/build_${t}_test.sh"
  tests/build_${t}_test.sh
done
# the sound's tests make their Ogg Vorbis with sox and play the result back with vgmstream-cli
echo "== ./build.sh --test-wem, tests/build_bank_test.sh"
if command -v sox >/dev/null 2>&1 && command -v vgmstream-cli >/dev/null 2>&1; then
  ./build.sh --test-wem
  tests/build_bank_test.sh
else
  echo "skipped: the .wem repacker's test, and the sound banks' previews (they need sox and vgmstream-cli)"
  tests/build_bank_test.sh --codebooks /nonexistent
fi

echo "== ./build.sh --test-feed"
if [ -n "${SB_PAKS:-}" ]; then
  set --
  for p in "$SB_PAKS"/*.feedpak; do set -- "$@" --pak "$p"; done
  ./build.sh --test-feed "$@"
else
  echo "skipped: no feedpaks (SB_PAKS names a folder of them)"
fi
echo "== ./build.sh --test-names"
if [ -n "${SB_PAKS:-}" ]; then
  set -- "$SB_PAKS"/*.feedpak
  ./build.sh --test-names --pak "$1"
else
  echo "skipped: no feedpaks (SB_PAKS names a folder of them)"
fi
echo "== ./build.sh --test"
if [ -n "${SB_CONVERTER:-}" ]; then
  ./build.sh --test --converter "$SB_CONVERTER"
else
  echo "skipped: no offline converter to compare with (SB_CONVERTER)"
fi
echo "linux/test.sh: done"
