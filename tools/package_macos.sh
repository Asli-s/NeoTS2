#!/bin/sh
# Make the app and zip that a macOS release ships, named for the processor the game was built for.
set -eu

source=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
build=${1:-"$source/build-macos"}
if [ ! -f "$build/neots2" ] || [ ! -f "$build/neots2-launcher" ]; then
    echo "Build neots2 and neots2-launcher first: cmake --build $build --target neots2 neots2-launcher" >&2
    exit 1
fi
if ! command -v install_name_tool >/dev/null || ! command -v codesign >/dev/null; then
    echo "This script needs the macOS command-line tools." >&2
    exit 1
fi

version=$(sed -n 's/^project(NeoTS2 VERSION \([^ ]*\).*/\1/p' "$source/CMakeLists.txt")
if [ -z "$version" ]; then
    echo "Couldn't read NeoTS2's version from CMakeLists.txt." >&2
    exit 1
fi

app="$build/NeoTS2.app"
macos="$app/Contents/MacOS"
resources="$app/Contents/Resources"
frameworks="$app/Contents/Frameworks"
rm -rf "$app"
mkdir -p "$macos" "$resources/shaders" "$frameworks"
cp "$build/neots2-launcher" "$macos"
# SDL_GetBasePath() names Contents/Resources inside an app bundle, so keep the game and its
# shaders there for the launcher to find them beside each other.
cp "$build/neots2" "$resources"
cp "$build"/shaders/*.msl "$resources/shaders"
cp "$source/app/icon/neots2.icns" "$resources/neots2.icns"
sed "s/@NEOTS2_VERSION@/$version/g" "$source/cmake/macos/Info.plist.in" > "$app/Contents/Info.plist"

# With crash reports (NEOTS2_CRASHPAD) the crash catcher's program goes beside the game.
crashpad=no
set -- "$resources/neots2" "$macos/neots2-launcher"
if [ -f "$build/crashpad_handler" ]; then
    crashpad=yes
    cp "$build/crashpad_handler" "$resources"
    set -- "$@" "$resources/crashpad_handler"
fi

# Homebrew libraries the programs use are shipped in Frameworks. Release builds link SDL and
# FreeType in and ship none. Homebrew libraries name each other by full path or by @rpath, which
# is looked for beside the library that uses it, then in Homebrew's lib folder.
homebrew=$(brew --prefix 2>/dev/null) || homebrew=/opt/homebrew
homebrew_library() {
    case "$1" in
        "$homebrew"/*.dylib)
            echo "$1"
            ;;
        @rpath/*.dylib)
            for folder in "$(dirname "$2")" "$homebrew/lib"; do
                if [ -f "$folder/$(basename "$1")" ]; then
                    echo "$folder/$(basename "$1")"
                    return
                fi
            done
            ;;
    esac
}
copy_dependencies() {
    otool -L "$1" | tail -n +2 | awk '{print $1}' | while IFS= read -r library; do
        found=$(homebrew_library "$library" "$1")
        if [ -n "$found" ] && [ ! -f "$frameworks/$(basename "$found")" ]; then
            cp "$found" "$frameworks/$(basename "$found")"
            copy_dependencies "$found"
        fi
    done
}
for binary in "$@"; do
    copy_dependencies "$binary"
done
for library in "$frameworks"/*.dylib; do
    if [ -f "$library" ]; then
        set -- "$@" "$library"
    fi
done
for binary in "$@"; do
    otool -L "$binary" | tail -n +2 | awk '{print $1}' | while IFS= read -r library; do
        case "$library" in
            "$homebrew"/*.dylib | @rpath/*.dylib)
                if [ -f "$frameworks/$(basename "$library")" ]; then
                    install_name_tool -change "$library" "@executable_path/../Frameworks/$(basename "$library")" "$binary"
                fi
                ;;
        esac
    done
    case "$binary" in
        *.dylib) install_name_tool -id "@executable_path/../Frameworks/$(basename "$binary")" "$binary" ;;
    esac
done

# The dSYM symbols for BugSplat are kept in symbols/ beside the app before the programs are
# stripped. Their ids still match.
if [ "$crashpad" = yes ]; then
    rm -rf "$build/symbols"
    mkdir -p "$build/symbols"
    for program in neots2 crashpad_handler; do
        dsymutil "$resources/$program" -o "$build/symbols/$program.dSYM"
        strip -S "$resources/$program"
    done
fi

# NeoTS2's license and every library's, as their licenses ask when they are shipped.
cp "$source/LICENSE" "$resources/LICENSE.txt"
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
        notice "getopt (public domain), part of Crashpad" "$licenses/getopt-LICENSE.txt"
        notice "MPack (MIT License), part of Crashpad" "$licenses/mpack-LICENSE.txt"
    fi
} > "$resources/THIRD-PARTY-NOTICES.txt"

# A Mac without Homebrew has only the system's libraries and the ones in the app. Any other would
# stop a program before it starts.
unshipped=$(for binary in "$@"; do
    otool -L "$binary" | tail -n +2 | awk -v binary="$(basename "$binary")" \
        '$1 !~ /^(\/usr\/lib\/|\/System\/|@executable_path\/\.\.\/Frameworks\/)/ { print binary ": " $1 }'
done)
if [ -n "$unshipped" ]; then
    echo "These libraries are loaded but not shipped in the app:" >&2
    echo "$unshipped" >&2
    exit 1
fi

# Every program and library must run on the macOS that Info.plist promises. NEOTS2_ANY_MACOS=1
# allows an app for this Mac only.
minimum=$(plutil -extract LSMinimumSystemVersion raw "$app/Contents/Info.plist")
too_new=$(for binary in "$@"; do
    otool -l "$binary" | awk -v binary="$(basename "$binary")" -v minimum="$minimum" '
        function newer(a, b,    x, y, i) {
            split(a, x, ".")
            split(b, y, ".")
            for (i = 1; i <= 3; i++) {
                if (x[i] + 0 != y[i] + 0) return x[i] + 0 > y[i] + 0
            }
            return 0
        }
        $2 == "LC_BUILD_VERSION" || $2 == "LC_VERSION_MIN_MACOSX" { load = 1; next }
        load && ($1 == "minos" || $1 == "version") {
            if (newer($2, minimum)) print binary ": macOS " $2
            load = 0
        }'
done)
if [ -n "$too_new" ]; then
    echo "Info.plist promises macOS $minimum, but these need a newer one:" >&2
    echo "$too_new" >&2
    if [ "${NEOTS2_ANY_MACOS:-0}" != 1 ]; then
        exit 1
    fi
fi

# arm64 for Apple Silicon or x86_64 for Intel. The rest of the app must run there too.
arch=$(lipo -archs "$resources/neots2")
for binary in "$@"; do
    if ! lipo "$binary" -verify_arch $arch; then
        echo "$(basename "$binary") isn't built for $arch, as the game is." >&2
        exit 1
    fi
done

for binary in "$@"; do
    codesign --force --sign - "$binary"
done
codesign --force --sign - "$app"
codesign --verify --strict "$app"

archive="$build/NeoTS2-$version-macos-$(echo "$arch" | tr ' ' '-').zip"
rm -f "$archive"
ditto -c -k --sequesterRsrc --keepParent "$app" "$archive"
shasum -a 256 "$archive"
echo "Made $archive"
