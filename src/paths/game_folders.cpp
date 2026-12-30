#include "paths/game_folders.hpp"

#include "paths/names.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>
#include <system_error>

namespace ts2::paths {

namespace {

namespace fs = std::filesystem;

// A complete install has about 6,000 files in folders a few levels deep. The limits stop the walk
// early when the player picks a whole drive or a folder that only links back to itself.
constexpr int kMaxEntries = 200000;
constexpr int kMaxDepth = 10;

// True for <base>/TSData/Res/Objects/objects.package, where <base> is Base, the disc installs'
// The Sims 2, the Mac app's Assets or Home, or the recorded base game folder.
bool isBaseObjects(const fs::path& file, const std::vector<RegisteredPack>& registered) {
    const fs::path objects = file.parent_path();
    const fs::path res = objects.parent_path();
    const fs::path tsdata = res.parent_path();
    if (foldedName(file.filename()) != "objects.package" || foldedName(objects.filename()) != "objects" ||
        foldedName(res.filename()) != "res" || foldedName(tsdata.filename()) != "tsdata") {
        return false;
    }
    const std::string product = foldedName(tsdata.parent_path().filename());
    return product == "base" || product == "the sims 2" || isMacAppGameFolder(tsdata.parent_path()) ||
           std::any_of(registered.begin(), registered.end(), [&](const RegisteredPack& pack) {
               return pack.number == 0 && sameFolder(pack.folder, tsdata.parent_path());
           });
}

// A package's header as the game reads it: the DBPF mark, version 1, then the index's entry count,
// offset and size at 0x24, 0x28 and 0x2C. Each index entry takes at least 20 bytes.
bool packageHeaderWhole(const fs::path& file, std::uintmax_t size) {
    constexpr std::size_t kHeaderSize = 96;
    std::array<unsigned char, kHeaderSize> h{};
    std::ifstream in(file, std::ios::binary);
    if (size < kHeaderSize || !in.read(reinterpret_cast<char*>(h.data()), h.size())) {
        return false;
    }
    const auto u32 = [&](std::size_t at) {
        return std::uint64_t{h[at]} | std::uint64_t{h[at + 1]} << 8 | std::uint64_t{h[at + 2]} << 16 | std::uint64_t{h[at + 3]} << 24;
    };
    const std::uint64_t count = u32(0x24), offset = u32(0x28), indexSize = u32(0x2C);
    return h[0] == 'D' && h[1] == 'B' && h[2] == 'P' && h[3] == 'F' && u32(4) == 1 &&
           (count == 0 || (offset + indexSize <= size && count * 20 <= indexSize));
}

// A Mac's AppleDouble sidecar, a "._" file of metadata that starts 00 05 16 07. Loading the game
// data leaves these out, so they aren't damage.
bool appleDouble(const fs::path& file) {
    constexpr std::array<unsigned char, 4> kMarker{0x00, 0x05, 0x16, 0x07};
    std::array<unsigned char, 4> h{};
    std::ifstream in(file, std::ios::binary);
    return in.read(reinterpret_cast<char*>(h.data()), h.size()) && h == kMarker;
}

} // namespace

bool damagedPackage(const fs::path& file) {
    std::error_code error;
    const std::uintmax_t size = fs::file_size(file, error);
    return error || (!packageHeaderWhole(file, size) && !appleDouble(file));
}

bool isMacAppGameFolder(const fs::path& folder) {
    std::error_code error;
    fs::path path = fs::absolute(folder, error).lexically_normal();
    if (path.has_parent_path() && path.filename().empty()) {
        path = path.parent_path();
    }
    const std::string name = foldedName(path.filename());
    return (name == "assets" || name == "home") && foldedName(path.parent_path().filename()) == "contents" &&
           foldedName(path.parent_path().parent_path().filename()).ends_with(".app");
}

std::string_view editionName(Edition edition) {
    switch (edition) {
    case Edition::UltimateCollection: return "The Sims 2 Ultimate Collection";
    case Edition::LegacyCollection: return "The Sims 2 Legacy Collection";
    case Edition::SuperCollection: return "The Sims 2 Super Collection";
    case Edition::Other: break;
    }
    return "The Sims 2";
}

InstallCheck checkInstall(const fs::path& root) {
    InstallCheck check;
    const std::vector<RegisteredPack> registered = registeredPacks(root);
    std::error_code error;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error);
    int entries = 0;
    for (; !error && it != fs::recursive_directory_iterator(); it.increment(error)) {
        if (++entries > kMaxEntries) {
            check.tooLarge = true;
            break;
        }
        const fs::directory_entry& entry = *it;
        std::error_code typeError;
        // Loading reads linked files but never enters linked folders.
        const bool linked = entry.is_symlink(typeError);
        if (entry.is_directory(typeError)) {
            if (linked || it.depth() >= kMaxDepth) {
                it.disable_recursion_pending();
            } else if (foldedName(entry.path().filename()) == "tsdata") {
                ++check.packFolders;
            }
            continue;
        }
        const std::string name = foldedName(entry.path().filename());
        if (name.ends_with("_dip_staged")) {
            check.downloading = true;
        } else if (isBaseObjects(entry.path(), registered)) {
            if (entry.is_regular_file(typeError)) {
                check.hasBaseObjects = true;
            } else if (linked) {
                check.brokenObjectsLink = true;
            }
        }
    }
    // A folder that is gone reads as missing files.
    check.unreadable = error.value() != 0 && entries > 0;
    return check;
}

DamagedPackages findDamagedPackages(const fs::path& root) {
    constexpr std::size_t kExamples = 5;
    DamagedPackages damaged;
    std::error_code error;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error);
    int entries = 0;
    for (; !error && it != fs::recursive_directory_iterator() && ++entries <= kMaxEntries; it.increment(error)) {
        const fs::directory_entry& entry = *it;
        std::error_code typeError;
        // Linked packages are checked, as loading reads them.
        if (entry.is_directory(typeError) && (entry.is_symlink(typeError) || it.depth() >= kMaxDepth)) {
            it.disable_recursion_pending();
            continue;
        }
        if (!entry.is_regular_file(typeError) || !foldedName(entry.path().filename()).ends_with(".package")) {
            continue;
        }
        if (damagedPackage(entry.path())) {
            ++damaged.count;
            if (damaged.examples.size() < kExamples) {
                damaged.examples.push_back(entry.path());
            }
        }
    }
    return damaged;
}

fs::path commonFolder(const std::vector<fs::path>& folders) {
    if (folders.empty()) {
        return {};
    }
    fs::path common = folders.front().lexically_normal();
    for (const fs::path& folder : folders) {
        const fs::path normal = folder.lexically_normal();
        fs::path shared;
        auto a = common.begin();
        auto b = normal.begin();
        for (; a != common.end() && b != normal.end() && foldedName(*a) == foldedName(*b); ++a, ++b) {
            shared /= *a;
        }
        common = shared;
    }
    // A shared drive alone isn't an install folder.
    if (common == common.root_path() || common == common.root_name()) {
        return {};
    }
    return common;
}

bool isMacGameApp(const fs::path& app) {
    std::error_code error;
    return foldedName(app.filename()).ends_with(".app") && (fs::is_directory(app / "Contents" / "Assets" / "TSData", error) ||
                                                            fs::is_directory(app / "Contents" / "Home" / "TSData", error));
}

std::vector<GameInstall> macAppInstalls(const std::vector<fs::path>& applicationFolders) {
    // An Applications folder and what lies two levels in is far smaller than this.
    constexpr int kMaxAppEntries = 10000;
    constexpr int kMaxSubfolders = 2;  // levels below the given folder
    std::vector<GameInstall> installs;
    for (const fs::path& folder : applicationFolders) {
        std::error_code error;
        int entries = 0;
        for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, error), end;
             !error && it != end && ++entries <= kMaxAppEntries; it.increment(error)) {
            std::error_code typeError;
            const fs::path& path = it->path();
            const bool app = foldedName(path.filename()).ends_with(".app");
            if (app || it.depth() >= kMaxSubfolders || it->is_symlink(typeError)) {
                it.disable_recursion_pending();
            }
            if (!app || !isMacGameApp(path)) {
                continue;
            }
            GameInstall install;
            install.edition = Edition::SuperCollection;
            install.root = path;
            install.check = checkInstall(path);
            installs.push_back(std::move(install));
        }
    }
    return installs;
}

#ifndef _WIN32
std::vector<GameInstall> findInstalls() {
#ifdef __APPLE__
    std::vector<fs::path> folders{"/Applications"};
    if (const char* home = std::getenv("HOME"); home != nullptr && home[0] != 0) {
        folders.push_back(fs::path(home) / "Applications");
    }
    return macAppInstalls(folders);
#else
    return {};
#endif
}

std::vector<std::filesystem::path> originalSaveFolderNames() {
    return {u8"The Sims 2", u8"The Sims 2 Legacy"};
}

std::filesystem::path eaGamesFolder() {
    return {};
}

std::filesystem::path systemFontsFolder() {
    return {};
}

std::optional<std::string> recordedPlayer() {
    return std::nullopt;
}
#endif

} // namespace ts2::paths
