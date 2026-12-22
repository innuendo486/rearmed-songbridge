#!/bin/sh
# The Linux build in a container of an old system (linux/Containerfile), so that it runs on that system and on
# everything newer:
#   linux/container-build.sh         -> build/songbridge.so, build/Re-ARMed_Song_Bridge-<version>-x86_64.AppImage
#   linux/container-build.sh --test  the same after the tests that need no game (linux/test.sh) in the container
#   linux/container-build.sh aarch64 [--test]
#                                    -> build/aarch64/songbridge.so, build/aarch64/Re-ARMed_Song_Bridge-<version>-aarch64.AppImage
# It needs podman or docker (CONTAINER_ENGINE names another), the network for the first run (the base image, its
# packages, appimagetool), and RS Re-ARMed's checkout (RS_REARMED, default ~/src/rs-rearmed), which it reads: the mod
# is built against its rc_file.h. The source tree is the one this script is in, used as it is. At the end it says
# which C library the result asks for.
# For another machine's architecture (arm64 on an x86-64 PC) the engine runs the container emulated (qemu-user,
# registered with binfmt_misc: on Fedora the package qemu-user-static), as RS Re-ARMed's container-build.sh does;
# appimage.sh is told so (EMULATED=1).
set -eu
test=0 arch=x86_64
for a in "$@"; do
  case "$a" in
    --test) test=1 ;;
    x86_64|aarch64) arch=$a ;;
    *) echo "usage: $0 [x86_64|aarch64] [--test]" >&2; exit 2 ;;
  esac
done
root=$(cd "$(dirname "$0")/.." && pwd)
rearmed=$(cd "${RS_REARMED:-$HOME/src/rs-rearmed}" && pwd)
[ -f "$rearmed/tools/ws7/recomp/runtime/rc_file.h" ] || { echo "set RS_REARMED: no rs-rearmed checkout at $rearmed" >&2; exit 1; }
engine=${CONTAINER_ENGINE:-$(command -v podman >/dev/null 2>&1 && echo podman || echo docker)}
# (x86-64's image and folder as before, build/; arm64's its own image and build/aarch64)
# (localhost/: podman 3.4, Linux Mint 21.3's, doesn't find the image it just built by its short name)
case $arch in
x86_64) image=localhost/rearmed-songbridge-linux-build platform="--platform linux/amd64" out=build ;;
aarch64) image=localhost/rearmed-songbridge-linux-build-arm64 platform="--platform linux/arm64" out=build/aarch64 ;;
esac
host=$(uname -m)
[ "$host" != arm64 ] || host=aarch64  # (a Mac's name for it, whose engine's Linux is arm64)
emulated=
[ "$host" = "$arch" ] || emulated=1
"$engine" build $platform -t "$image" -f "$root/linux/Containerfile" "$root/linux"
# (label=disable: a system with SELinux lets the container read the trees without relabelling them; docker's
# containers run as the real root, so the build runs as the caller there, and the files it makes are the caller's)
user=
[ "$(basename "$engine")" = docker ] && user="--user $(id -u):$(id -g)"
set --  # (arm64's output folder and the emulation, given to the container; nothing for x86-64's, as before)
[ $arch = x86_64 ] || set -- -e SB_OUT=/src/$out
[ -z "$emulated" ] || set -- "$@" -e EMULATED=1
# (the album art's test looks for leaks, which needs ptrace: podman 3.4 allows it only when asked)
[ $test = 0 ] || set -- "$@" --cap-add SYS_PTRACE
"$engine" run --rm $platform --security-opt label=disable $user -v "$root":/src -v "$rearmed":/rearmed:ro -w /src \
  -e RS_REARMED=/rearmed "$@" "$image" sh -c '
    if [ "$1" = 1 ]; then linux/test.sh; fi &&
    lib=${SB_OUT:-build}/songbridge.so &&
    rm -f "$lib" && ./build.sh && linux/appimage.sh &&
    need=$(objdump -T "$lib" | grep -o "GLIBC_[0-9.]*" | sort -uV | tail -1) &&
    echo "the library asks for $need at most; this system has $(ldd --version | head -1 | grep -o "[0-9.]*$")"' \
  sh "$test"
ls -l "$root/$out"/*.AppImage
