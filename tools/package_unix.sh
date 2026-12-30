#!/bin/sh
# Make the tar.gz a Linux or BSD release ships: the launcher and the game, the shaders, the SDL 3
# library they were built with, the licenses and a short start-here note.
#   tools/package_unix.sh [build folder]
# Build neots2 and neots2-launcher first. The programs look for SDL 3 in the lib folder beside them
# before the system's, so players need no SDL 3 package. FreeType comes from the system.
set -eu

os=$(uname -s)
if [ "$os" = Darwin ]; then
    echo "Use tools/package_macos.sh on macOS." >&2
    exit 1
fi
arch=$(uname -m)
if [ "$arch" = amd64 ]; then
    arch=x86_64
fi

source=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
build=${1:-"$source/build"}
if [ ! -f "$build/neots2" ] || [ ! -f "$build/neots2-launcher" ] || [ ! -d "$build/shaders" ]; then
    echo "Build neots2 and neots2-launcher first: cmake --build $build --target neots2 neots2-launcher" >&2
    exit 1
fi
if ! command -v patchelf >/dev/null; then
    echo "This script needs patchelf (install the patchelf package)." >&2
    exit 1
fi

version=$(sed -n 's/^project(NeoTS2 VERSION \([^ ]*\).*/\1/p' "$source/CMakeLists.txt")
if [ -z "$version" ]; then
    echo "Couldn't read NeoTS2's version from CMakeLists.txt." >&2
    exit 1
fi

name="NeoTS2-$version-$(echo "$os" | tr '[:upper:]' '[:lower:]')-$arch"
stage="$build/package/$name"
rm -rf "$build/package"
mkdir -p "$stage/lib" "$stage/shaders"
cp "$build/neots2" "$build/neots2-launcher" "$stage"
cp "$build"/shaders/*.spv "$stage/shaders"

# ldd's layout differs between systems, so take whichever field is SDL's path.
sdl=$(ldd "$build/neots2" | awk '{ for (i = 1; i <= NF; i++) if ($i ~ /^\/.*\/libSDL3\.so[^\/]*$/) { print $i; exit } }')
if [ -z "$sdl" ] || [ ! -f "$sdl" ]; then
    echo "neots2 doesn't load an SDL 3 library that could be found." >&2
    exit 1
fi
cp -L "$sdl" "$stage/lib/$(basename "$sdl")"
for program in "$stage/neots2" "$stage/neots2-launcher"; do
    patchelf --set-rpath '$ORIGIN/lib' "$program"
done

# With crash reports (NEOTS2_CRASHPAD): the crash catcher's program goes beside the game, and the
# symbols for BugSplat are kept in package/symbols (upload them with BugSplat's symbol-upload) before
# the shipped programs are stripped. Their build ids still match.
crashpad=no
if [ -f "$build/crashpad_handler" ]; then
    crashpad=yes
    cp "$build/crashpad_handler" "$stage"
    mkdir -p "$build/package/symbols"
    for program in neots2 crashpad_handler; do
        cp "$stage/$program" "$build/package/symbols/$program"
        strip --strip-debug "$stage/$program"
    done
fi

cp "$source/LICENSE" "$stage/LICENSE.txt"

# Every library's license, as their licenses ask when they are shipped.
heading() {
    rule="=============================================================================="
    printf '\n%s\n%s\n%s\n\n' "$rule" "$1" "$rule"
}
notice() {
    heading "$1"
    cat "$2"
}
{
    echo "NeoTS2 uses these libraries, and ships them inside its programs or beside them."
    notice "SDL 3 (zlib License)" "$source/third_party/licenses/SDL3-LICENSE.txt"
    notice "FreeType (The FreeType Project License). Portions of this software are copyright (c) 2024 The FreeType Project (www.freetype.org). All rights reserved." \
        "$source/third_party/licenses/FreeType-FTL.txt"
    notice "Dear ImGui (MIT License)" "$source/third_party/imgui/LICENSE.txt"
    notice "Noto Sans (SIL Open Font License 1.1)" "$source/third_party/fonts/OFL.txt"
    heading "stb_image (MIT License or public domain)"
    # The last copy of the license text, at the end of the header.
    awk '/This software is available under 2 licenses/ { text = "" } { text = text $0 "\n" } END { printf "%s", text }' \
        "$source/third_party/stb/stb_image.h"
    notice "Lua 5.0.3 (MIT License)" "$source/third_party/lua-5.0.3/COPYRIGHT"
    if [ "$crashpad" = yes ]; then
        licenses="$source/third_party/licenses/crashpad"
        notice "Crashpad (Apache License 2.0), in crashpad_handler and neots2" "$licenses/Crashpad-LICENSE.txt"
        notice "mini_chromium (BSD 3-Clause License), part of Crashpad" "$licenses/mini_chromium-LICENSE.txt"
        notice "Linux Syscall Support (BSD 3-Clause License), part of Crashpad" "$licenses/linux-syscall-support-LICENSE.txt"
        notice "getopt (public domain), part of Crashpad" "$licenses/getopt-LICENSE.txt"
        notice "MPack (MIT License), part of Crashpad" "$licenses/mpack-LICENSE.txt"
    fi
} > "$stage/THIRD-PARTY-NOTICES.txt"

case $os in
    Linux) driver="a Vulkan driver (Mesa's or your GPU maker's)" ;;
    FreeBSD) driver="graphics/vulkan-loader and a driver with Vulkan support
(for example graphics/drm-kmod for AMD and Intel cards)" ;;
    *) driver="the Vulkan loader and a driver with Vulkan support" ;;
esac

cat > "$stage/Start here.txt" <<EOF
NeoTS2 $version for $os ($arch)

BACK UP YOUR SAVES FIRST. NeoTS2 is early, unfinished software. Copy your save folder somewhere
safe first, or make a new save folder for NeoTS2 with the launcher's "New save folder..." button.

You need your own copy of The Sims 2: the Ultimate Collection or the Legacy Collection, with its
game folder on this computer.

The $os build is new and not well tested yet. If something goes wrong, please report it on
https://github.com/Asli-s/NeoTS2/issues with the log.

To play, run ./neots2-launcher. Choose your game folder and a save folder, and press Play.
NeoTS2 draws with Vulkan, so it needs $driver.

The launcher's settings and NeoTS2's logs are kept in ~/.local/share/NeoTS2. To remove NeoTS2,
delete this folder and that one.
EOF

archive="$build/$name.tar.gz"
rm -f "$archive"
tar -C "$build/package" -czf "$archive" "$name"
if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$archive"
else
    sha256 -r "$archive"
fi
echo "Made $archive"
