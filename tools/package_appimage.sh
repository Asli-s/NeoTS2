#!/bin/sh
# Make the AppImage a Linux release ships, a single file that starts the launcher. It holds the same
# files as the tar.gz, so run tools/package_linux.sh first.
#   APPIMAGETOOL=<appimagetool> APPIMAGE_RUNTIME=<runtime-x86_64> tools/package_appimage.sh [build folder]
# Both files come from https://github.com/AppImage (appimagetool and type2-runtime).
set -eu

source=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
build=$(CDPATH= cd -- "${1:-"$source/build"}" && pwd)
version=$(sed -n 's/^project(NeoTS2 VERSION \([^ ]*\).*/\1/p' "$source/CMakeLists.txt")
name="NeoTS2-$version-linux-x86_64"
packed="$build/package/$name"
if [ ! -x "$packed/neots2-launcher" ]; then
    echo "Run tools/package_linux.sh $build first." >&2
    exit 1
fi
if [ ! -f "${APPIMAGETOOL:-}" ] || [ ! -f "${APPIMAGE_RUNTIME:-}" ]; then
    echo "Set APPIMAGETOOL and APPIMAGE_RUNTIME to the two downloaded files." >&2
    exit 1
fi

app="$build/package/NeoTS2.AppDir"
rm -rf "$app"
cp -R "$packed" "$app"
cp "$source/app/icon/neots2.svg" "$app/neots2.svg"

cat > "$app/neots2.desktop" <<'END'
[Desktop Entry]
Type=Application
Name=NeoTS2
Comment=A new engine for The Sims 2
Exec=neots2-launcher
Icon=neots2
Categories=Game;Simulation;
Terminal=false
END

cat > "$app/AppRun" <<'END'
#!/bin/sh
# Starts the launcher, or the game itself when it is given options.
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
code=0
if [ $# -gt 0 ]; then
    "$here/neots2" "$@" || code=$?
else
    "$here/neots2-launcher" || code=$?
fi
# An AppImage's files are gone once this script ends, and the game can go on after the launcher closes.
while ls -l /proc/[0-9]*/exe 2>/dev/null | grep -qF -e "-> $here/"; do
    sleep 2
done
exit "$code"
END
chmod +x "$app/AppRun"

image="$build/$name.AppImage"
rm -f "$image"
# The tool is an AppImage too. Unpacking itself lets it run where AppImages can't be mounted.
ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$APPIMAGETOOL" --no-appstream --runtime-file "$APPIMAGE_RUNTIME" "$app" "$image"
sha256sum "$image"
echo "Made $image"
