#!/bin/sh
# Builds and runs the chart reader's and song file writer's tests: arguments go to tests/run_sng_test.py
# (--tools DIR --samples DIR --feedpak FILE --native FILE ...; see its head). With rearmed-mods' checkout (RS_MODS) the
# native charts are also read by its own translator.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
out=$here/build
mkdir -p "$out"
# the compiler: the Mac's, or on Linux the system's with what macOS has and Linux has not (linux/compat)
case $(uname -s) in
Linux) arch="-fPIC -include $here/linux/compat/sb_linux.h -I$here/linux/compat"; cc0=${CC:-cc}; compat="$here/linux/compat.c"; libs="-lz -lm -pthread" ;;
*) arch="-arch arm64 -mmacosx-version-min=11.0"; cc0=clang; compat=; libs=-lz ;;
esac
# (plain char signed on arm64 Linux too, as build.sh compiles the mod there)
case $(uname -s) in Linux) [ "$($cc0 -dumpmachine | cut -d- -f1)" != aarch64 ] || arch="$arch -fsigned-char" ;; esac
$cc0 $arch -O1 -g -fsanitize=address,undefined -w -DYYJSON_DISABLE_WRITER -DYYJSON_DISABLE_UTILS -c "$here/vendor/yyjson/yyjson.c" \
  -o "$out/sng_yyjson.o"
$cc0 $arch -std=c11 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I"$here/src" -I"$here/vendor/yyjson" \
  -DYYJSON_DISABLE_WRITER -DYYJSON_DISABLE_UTILS "$here/tests/sngtest.c" "$here/src/chart.c" "$here/src/sng.c" "$out/sng_yyjson.o" $compat $libs \
  -o "$out/sngtest"
# rearmed-mods' reader of the native format, when that checkout is there (RS_MODS, default ~/src/rearmed-mods)
mods=${RS_MODS:-$HOME/src/rearmed-mods}
native=
if [ -f "$mods/src/seven_native_core.c" ]; then
  $cc0 $arch -std=c11 -O1 -g -fsanitize=address,undefined -w -I"$mods/src" "$here/tests/nativecheck.c" \
    "$mods/src/seven_native_core.c" -o "$out/nativecheck"
  native="--nativecheck $out/nativecheck"
fi
exec python3 -I "$here/tests/run_sng_test.py" "$out/sngtest" $native "$@"
