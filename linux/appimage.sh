#!/bin/sh
# Re-ARMed Song Bridge as an AppImage, as the Mac has it as an app: one file that opens the installer (linux/gui) and
# carries the mod it installs (build/songbridge.so, from ./build.sh first; SB_OUT names another folder, as there).
#   linux/appimage.sh           -> build/Re-ARMed_Song_Bridge-<version>-<arch>.AppImage
# <arch> is the mod's (x86_64 or aarch64), read from songbridge.so; the runtime put in front of the image is that
# architecture's, appimagetool the build machine's (as RS Re-ARMed's AppImage is made). EMULATED=1
# (linux/container-build.sh, in a container of another architecture than the machine's) runs appimagetool as qemu-user
# takes it.
# Inside, the app is laid out as in this repository (usr/share/rearmed-songbridge/linux/gui, the mod beside app.py,
# where installer.py looks for it). It uses the system's Python 3 with GTK 3, as RS Re-ARMed's installer does.
# appimagetool and the runtime it puts in front of the image are downloaded once into build/appimagetool, each a fixed
# release checked against its SHA-256 (the ones Re-ARMed Mods' AppImage is made with), and appimagetool (an AppImage
# itself) is run unpacked, as a build container has no FUSE. linux/container-build.sh builds both in a container of
# an older system, for an AppImage that runs on that system and everything newer.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
out=${SB_OUT:-$here/build}
version=$(cat "$here/VERSION")
lib=$out/songbridge.so
[ -f "$lib" ] || { echo "appimage: no $lib: run ./build.sh first" >&2; exit 1; }
# (the library's machine: ELF's e_machine, byte 18)
case $(od -An -tx1 -j18 -N1 "$lib" | tr -d ' ') in
3e) arch=x86_64 runtime_sha=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d ;;
b7) arch=aarch64 runtime_sha=00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444 ;;
*) echo "appimage: $lib is neither x86-64 nor arm64" >&2; exit 1 ;;
esac
case $(uname -m) in
x86_64) tool=appimagetool-x86_64.AppImage tool_sha=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0 ;;
aarch64) tool=appimagetool-aarch64.AppImage tool_sha=f0837e7448a0c1e4e650a93bb3e85802546e60654ef287576f46c71c126a9158 ;;
*) echo "appimage: no appimagetool here for $(uname -m)" >&2; exit 1 ;;
esac

tools=$out/appimagetool
tool_url=https://github.com/AppImage/appimagetool/releases/download/1.9.1/$tool
runtime=runtime-$arch
runtime_url=https://github.com/AppImage/type2-runtime/releases/download/20251108/$runtime
fetch() {  # URL SHA256 FILE
  if [ ! -f "$3" ] || [ "$(sha256sum "$3" | cut -d' ' -f1)" != "$2" ]; then
    echo "downloading $1"
    curl -fL --retry 3 -o "$3.part" "$1"
    got=$(sha256sum "$3.part" | cut -d' ' -f1)
    [ "$got" = "$2" ] || { echo "appimage: $1 is not the file expected (SHA-256 $got)" >&2; rm -f "$3.part"; exit 1; }
    mv "$3.part" "$3"
  fi
}
mkdir -p "$tools"
fetch "$tool_url" "$tool_sha" "$tools/$tool"
fetch "$runtime_url" "$runtime_sha" "$tools/$runtime"
chmod +x "$tools/$tool"
run=$tools/$tool
if [ -n "${EMULATED:-}" ]; then
  # (binfmt_misc gives qemu-user an ELF file by its header, whose padding an AppImage marks as one, "AI\2" at byte 8; a
  # copy without the mark is a plain ELF file to it, and runs the same: RS Re-ARMed's linux/install/appimage.sh)
  run=$tools/$tool.emulated
  cp "$tools/$tool" "$run"
  printf '\0\0\0' | dd of="$run" bs=1 seek=8 conv=notrunc 2>/dev/null
fi

app=$out/AppDir
share=$app/usr/share/rearmed-songbridge
rm -rf "$app"
mkdir -p "$share/linux/gui"
for f in "$here"/linux/gui/*.py; do
  case "$(basename "$f")" in test_*) ;; *) install -m 644 "$f" "$share/linux/gui/" ;; esac
done
install -m 755 "$here/linux/gui/rearmed-songbridge" "$share/linux/gui/"
install -m 644 "$here/linux/gui/icon.svg" "$share/linux/gui/"
strip --strip-debug -o "$share/linux/gui/songbridge.so" "$lib"
install -m 644 "$here/README.md" "$share/"
for l in README.md libyaml/License yyjson/LICENSE; do
  install -D -m 644 "$here/vendor/$l" "$share/vendor/$l"
done
cat > "$app/AppRun" <<'END'
#!/bin/sh
exec "$(dirname "$(readlink -f "$0")")/usr/share/rearmed-songbridge/linux/gui/rearmed-songbridge" "$@"
END
chmod 755 "$app/AppRun"
cat > "$app/rearmed-songbridge.desktop" <<END
[Desktop Entry]
Type=Application
Name=Re-ARMed Song Bridge
Comment=Install the Song Bridge mod: RS Re-ARMed plays the other platform's songs and feedpak packages
Exec=rearmed-songbridge
Icon=rearmed-songbridge
Terminal=false
Categories=Game;Settings;
StartupWMClass=rearmed-songbridge
X-AppImage-Version=$version
END
cp "$here/linux/gui/icon.svg" "$app/rearmed-songbridge.svg"
ln -s rearmed-songbridge.svg "$app/.DirIcon"

image=$out/Re-ARMed_Song_Bridge-$version-$arch.AppImage
rm -f "$image"
ARCH=$arch APPIMAGE_EXTRACT_AND_RUN=1 "$run" --no-appstream \
  --runtime-file "$tools/$runtime" "$app" "$image"
echo "made $image ($(du -h "$image" | cut -f1))"
