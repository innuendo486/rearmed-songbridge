#!/bin/sh
# Re-ARMed Song Bridge as an AppImage, as the Mac has it as an app: one file that opens the installer (linux/gui) and
# carries the mod it installs (build/songbridge.so, from ./build.sh first).
#   linux/appimage.sh           -> build/Re-ARMed_Song_Bridge-<version>-x86_64.AppImage
# Inside, the app is laid out as in this repository (usr/share/rearmed-songbridge/linux/gui, the mod beside app.py,
# where installer.py looks for it). It uses the system's Python 3 with GTK 3, as RS Re-ARMed's installer does.
# appimagetool and the runtime it puts in front of the image are downloaded once into build/appimagetool, each a fixed
# release checked against its SHA-256 (the ones Re-ARMed Mods' AppImage is made with), and appimagetool (an AppImage
# itself) is run unpacked, as a build container has no FUSE. linux/container-build.sh builds both in a container of
# an older system, for an AppImage that runs on that system and everything newer.
set -eu
here=$(cd "$(dirname "$0")/.." && pwd)
out=$here/build
version=$(cat "$here/VERSION")
lib=$out/songbridge.so
[ -f "$lib" ] || { echo "appimage: no $lib: run ./build.sh first" >&2; exit 1; }

tools=$out/appimagetool
tool_url=https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage
tool_sha=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
runtime_url=https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64
runtime_sha=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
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
fetch "$tool_url" "$tool_sha" "$tools/appimagetool-x86_64.AppImage"
fetch "$runtime_url" "$runtime_sha" "$tools/runtime-x86_64"
chmod +x "$tools/appimagetool-x86_64.AppImage"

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

image=$out/Re-ARMed_Song_Bridge-$version-x86_64.AppImage
rm -f "$image"
ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$tools/appimagetool-x86_64.AppImage" --no-appstream \
  --runtime-file "$tools/runtime-x86_64" "$app" "$image"
echo "made $image ($(du -h "$image" | cut -f1))"
