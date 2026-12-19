#!/bin/sh
# tests/build_bank_test.sh [arguments for tests/run_bank_test.py]
# Builds banktest (the bank builder and the preview cutter, with the sanitizers) and runs their tests.
# RS_REARMED: the rs-rearmed checkout whose tools/psarc_extract.py reads the sample archives (as build.sh)
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
rearmed=${RS_REARMED:-$HOME/src/rs-rearmed}
out=$here/build
mkdir -p "$out"
# the compiler: the Mac's, or on Linux the system's with what macOS has and Linux has not (linux/compat)
case $(uname -s) in
Linux) arch="-fPIC -include $here/linux/compat/sb_linux.h -I$here/linux/compat"; cc0=${CC:-cc}; compat="$here/linux/compat.c"; libs="-lz -lm -pthread" ;;
*) arch="-arch arm64 -mmacosx-version-min=11.0"; cc0=clang; compat=; libs=-lz ;;
esac
# (plain char signed on arm64 Linux too, as build.sh compiles the mod there)
case $(uname -s) in Linux) [ "$($cc0 -dumpmachine | cut -d- -f1)" != aarch64 ] || arch="$arch -fsigned-char" ;; esac
$cc0 $arch -std=c11 -Wall -Wextra -O1 -g -fsanitize=address,undefined \
  -fno-sanitize-recover=undefined -I"$here/src" "$here/tests/banktest.c" "$here/src/bank.c" "$here/src/wemcut.c" \
  "$here/src/wem.c" $libs -o "$out/banktest"
exec python3 -I "$here/tests/run_bank_test.py" "$out/banktest" --tools "$rearmed/tools" "$@"
