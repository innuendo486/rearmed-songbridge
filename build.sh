#!/bin/sh
# ./build.sh            build/songbridge.dylib (on Linux, x86-64 or arm64: build/songbridge.so)
# ./build.sh --install  also copy it into RS Re-ARMed's mods folders (quit the game first)
# ./build.sh --test     run the tests instead (arguments after it go to tests/run_tests.py)
# ./build.sh --test-varc  the archive assembler's tests (arguments after it go to tests/run_varc_test.py)
# ./build.sh --test-wem   the Ogg to .wem repacker's tests (arguments after it go to tests/run_wem_test.py)
# ./build.sh --test-pak   the feedpak reader's tests (arguments after it go to tests/run_pak_test.py)
# ./build.sh --test-cache the size cache's test
# ./build.sh --test-names --pak FILE  a feedpak of an archive's song, by artist and title (tests/run_names_test.py)
# RS_REARMED: the rs-rearmed checkout with tools/ws7/recomp/runtime/rc_file.h
# SB_OUT: the folder the build goes to (default build/; linux/container-build.sh aarch64 gives build/aarch64)
set -eu
here=$(cd "$(dirname "$0")" && pwd)
rearmed=${RS_REARMED:-$HOME/src/rs-rearmed}
runtime=$rearmed/tools/ws7/recomp/runtime
[ -f "$runtime/rc_file.h" ] || { echo "set RS_REARMED: no $runtime/rc_file.h" >&2; exit 1; }
out=${SB_OUT:-$here/build}
mkdir -p "$out"
# On Linux (RS Re-ARMed's Linux edition, x86-64 or arm64: the Mac game, and Learn & Play, each reading the other's
# archives as on the Mac), what macOS has and Linux has not is in linux/ (CommonCrypto: linux/compat.c behind
# linux/compat), and the album art is read by stb_image (vendor/stb). The library keeps its names to itself: RS
# Re-ARMed loads mods into one namespace there, where another mod's (rearmed-mods' own CommonCrypto) would otherwise
# stand in for the mod's. Plain char is signed on x86-64 and on the Mac's arm64, which the sources are written and
# tested for, and unsigned on arm64 Linux, where RS Re-ARMed builds both games with -fsigned-char: so is the mod.
case $(uname -s) in
Linux)
  linux=1
  machine=$(${CC:-cc} -dumpmachine | cut -d- -f1)
  base="${CC:-cc} -fPIC"
  [ "$machine" != aarch64 ] || base="$base -fsigned-char"
  cc="$base -Wall -Wextra -Wno-unknown-pragmas -include $here/linux/compat/sb_linux.h -I$here/linux/compat -I$here/src -I$runtime"
  compat="$here/linux/compat.c"
  syslibs="-lz -lm -pthread"
  lib=songbridge.so ;;
*)
  linux=0
  base="clang -arch arm64 -mmacosx-version-min=11.0"
  cc="$base -Wall -Wextra -I$here/src -I$runtime"
  compat=
  syslibs="-lz -framework ImageIO -framework CoreGraphics -framework CoreFoundation"
  lib=songbridge.dylib ;;
esac
# the vendored libraries (vendor/README.md), built without warnings: they are not ours to fix
yaml="-DHAVE_CONFIG_H -DYAML_DECLARE_STATIC -I$here/vendor/libyaml"
vendored() {  # $1: more compiler flags; the objects' paths in $vobj
  vobj=
  for f in api reader scanner parser loader; do
    $base -O2 -w $1 $yaml -c "$here/vendor/libyaml/$f.c" -o "$out/yaml_$f.o"
    vobj="$vobj $out/yaml_$f.o"
  done
  $base -O2 -w $1 -DYYJSON_DISABLE_UTILS -c "$here/vendor/yyjson/yyjson.c" -o "$out/yyjson.o"
  vobj="$vobj $out/yyjson.o"
}
# everything a feedpak's archive is made with, and what the album art needs (the frameworks; stb_image on Linux)
feed="$here/src/feedsong.c $here/src/feedpak.c $here/src/chart.c $here/src/sng.c $here/src/songtext.c $here/src/wem.c \
  $here/src/wemcut.c $here/src/bank.c $here/src/art.c $here/src/varc.c $here/src/sizecache.c $here/src/vocals.c $compat"
feedlibs=$syslibs
inc="$yaml -I$here/vendor/yyjson -I$here/vendor/stb"

if [ "${1:-}" = --test-varc ]; then
  shift
  $cc -O1 -g -fsanitize=address,undefined "$here/tests/varctest.c" "$here/src/varc.c" "$here/src/psarc.c" $compat $syslibs \
    -o "$out/varctest"
  exec python3 -I "$here/tests/run_varc_test.py" "$out/varctest" --tools "$rearmed/tools" "$@"
fi

if [ "${1:-}" = --test-feed ]; then
  shift
  vendored "-g -fsanitize=address,undefined"
  $cc $inc -O1 -g -fsanitize=address,undefined "$here/tests/feedsongtest.c" $feed "$here/src/psarc.c" $vobj $feedlibs \
    -o "$out/feedsongtest"
  $cc $inc -O1 -g -fsanitize=address,undefined "$here/tests/vocalstest.c" "$here/src/vocals.c" "$here/src/sng.c" \
    "$here/src/chart.c" "$out/yyjson.o" $compat $syslibs -o "$out/vocalstest"
  # rearmed-mods' reader of the native format, when that checkout is there (RS_MODS, default ~/src/rearmed-mods)
  mods=${RS_MODS:-$HOME/src/rearmed-mods}
  native=
  if [ -f "$mods/src/seven_native_core.c" ]; then
    $cc -std=c11 -O1 -g -fsanitize=address,undefined -w -I"$mods/src" "$here/tests/nativecheck.c" \
      "$mods/src/seven_native_core.c" -o "$out/nativecheck"
    native="--nativecheck $out/nativecheck"
  fi
  exec python3 -I "$here/tests/run_feedsong_test.py" "$out/feedsongtest" --tools "$rearmed/tools" \
    --vocalstest "$out/vocalstest" $native "$@"
fi

if [ "${1:-}" = --test-cache ]; then
  $cc -O1 -g -fsanitize=address,undefined "$here/tests/cachetest.c" "$here/src/sizecache.c" $syslibs -o "$out/cachetest"
  tmp=$(mktemp -d)
  "$out/cachetest" "$tmp"
  rm -rf "$tmp"
  exit 0
fi

if [ "${1:-}" = --test-pak ]; then
  shift
  vendored "-g -fsanitize=address,undefined"
  $cc $yaml -O1 -g -fsanitize=address,undefined "$here/tests/paktest.c" "$here/src/feedpak.c" $vobj $syslibs -o "$out/paktest"
  exec python3 -I "$here/tests/run_pak_test.py" "$out/paktest" "$@"
fi

if [ "${1:-}" = --test-wem ]; then
  shift
  $cc -O1 -g -fsanitize=address,undefined "$here/tests/wemtest.c" "$here/src/wem.c" $syslibs -o "$out/wemtest"
  exec python3 -I "$here/tests/run_wem_test.py" "$out/wemtest" "$@"
fi

if [ "${1:-}" = --test ]; then
  shift
  vendored "-g -fsanitize=address,undefined"
  $cc $inc -O1 -g -fsanitize=address,undefined -DSB_TEST "$here/tests/sbtest.c" "$here/src/psarc.c" \
    "$here/src/songbridge.c" $feed "$runtime/rc_file.c" $vobj $feedlibs -o "$out/sbtest"
  exec python3 -I "$here/tests/run_tests.py" "$out/sbtest" "$@"
fi

if [ "${1:-}" = --test-names ]; then
  shift
  vendored "-g -fsanitize=address,undefined"
  $cc $inc -O1 -g -fsanitize=address,undefined -DSB_TEST "$here/tests/sbtest.c" "$here/src/psarc.c" \
    "$here/src/songbridge.c" $feed "$runtime/rc_file.c" $vobj $feedlibs -o "$out/sbtest"
  $cc -O1 -g -fsanitize=address,undefined "$here/tests/varctest.c" "$here/src/varc.c" "$here/src/psarc.c" $compat $syslibs \
    -o "$out/varctest"
  exec python3 -I "$here/tests/run_names_test.py" "$out/sbtest" "$out/varctest" "$@"
fi

if [ $linux = 1 ]; then
  # (the runtime the mod calls is the game program's, found when the program loads it: nothing here to link it to)
  vendored "-fvisibility=hidden"
  $cc $inc -DSB_VERSION="\"$(cat "$here/VERSION")\"" -O2 -g -fvisibility=hidden -shared -Wl,-soname,songbridge.so \
    -Wl,--version-script="$here/linux/exports.map" \
    -I"$rearmed/tools/ws7/recomp/overrides" "$here/src/psarc.c" "$here/src/songbridge.c" $feed $vobj $feedlibs \
    -o "$out/songbridge.so"
else
  vendored ""
  $cc $inc -DSB_VERSION="\"$(cat "$here/VERSION")\"" -O2 -dynamiclib -Wl,-undefined,dynamic_lookup -install_name @rpath/songbridge.dylib \
    -I"$rearmed/tools/ws7/recomp/overrides" "$here/src/psarc.c" "$here/src/songbridge.c" $feed $vobj $feedlibs \
    -o "$out/songbridge.dylib"
  codesign --force -s - "$out/songbridge.dylib" 2>/dev/null || true
fi
echo "$out/$lib"

if [ "${1:-}" = --install ]; then
  if [ $linux = 1 ]; then
    home=${RS_NATIVE_HOME:-"${XDG_DATA_HOME:-$HOME/.local/share}/rs-rearmed"}
    if pgrep -x rs-rearmed >/dev/null || pgrep -x rs2014_lp >/dev/null; then echo "quit the game first" >&2; exit 1; fi
  else
    home=${RS_NATIVE_HOME:-"$HOME/Library/Application Support/RS Re-ARMed"}
    if pgrep -xq Rocksmith2014 || pgrep -xq rs2014_lp; then echo "quit the game first" >&2; exit 1; fi
  fi
  found=0
  for dir in "$home" "$home/learn-play"; do
    [ -d "$dir/game" ] || continue
    mkdir -p "$dir/mods"
    # a new file renamed over the old one, never a loaded library overwritten in place
    cp "$out/$lib" "$dir/mods/$lib.new"
    mv -f "$dir/mods/$lib.new" "$dir/mods/$lib"
    echo "installed: $dir/mods/$lib"
    found=1
  done
  [ $found = 1 ] || { echo "no RS Re-ARMed install at $home" >&2; exit 1; }
fi
