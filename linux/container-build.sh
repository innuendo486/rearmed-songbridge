#!/bin/sh
# The Linux build in a container of an old system (linux/Containerfile), so that it runs on that system and on
# everything newer:
#   linux/container-build.sh         -> build/songbridge.so, build/Re-ARMed_Song_Bridge-<version>-x86_64.AppImage
#   linux/container-build.sh --test  the same after the tests that need no game (linux/test.sh) in the container
# It needs podman or docker (CONTAINER_ENGINE names another), the network for the first run (the base image, its
# packages, appimagetool), and RS Re-ARMed's checkout (RS_REARMED, default ~/src/rs-rearmed), which it reads: the mod
# is built against its rc_file.h. The source tree is the one this script is in, used as it is. At the end it says
# which C library the result asks for.
set -eu
test=0
case "${1:-}" in
  --test) test=1 ;;
  "") ;;
  *) echo "usage: $0 [--test]" >&2; exit 2 ;;
esac
root=$(cd "$(dirname "$0")/.." && pwd)
rearmed=$(cd "${RS_REARMED:-$HOME/src/rs-rearmed}" && pwd)
[ -f "$rearmed/tools/ws7/recomp/runtime/rc_file.h" ] || { echo "set RS_REARMED: no rs-rearmed checkout at $rearmed" >&2; exit 1; }
engine=${CONTAINER_ENGINE:-$(command -v podman >/dev/null 2>&1 && echo podman || echo docker)}
image=rearmed-songbridge-linux-build
"$engine" build -t "$image" -f "$root/linux/Containerfile" "$root/linux"
# (label=disable: a system with SELinux lets the container read the trees without relabelling them; docker's
# containers run as the real root, so the build runs as the caller there, and the files it makes are the caller's)
user=
[ "$(basename "$engine")" = docker ] && user="--user $(id -u):$(id -g)"
"$engine" run --rm --security-opt label=disable $user -v "$root":/src -v "$rearmed":/rearmed:ro -w /src \
  -e RS_REARMED=/rearmed "$image" sh -c '
    if [ "$1" = 1 ]; then linux/test.sh; fi &&
    rm -f build/songbridge.so && ./build.sh && linux/appimage.sh &&
    need=$(objdump -T build/songbridge.so | grep -o "GLIBC_[0-9.]*" | sort -uV | tail -1) &&
    echo "the library asks for $need at most; this system has $(ldd --version | head -1 | grep -o "[0-9.]*$")"' \
  sh "$test"
ls -l "$root"/build/*.AppImage
