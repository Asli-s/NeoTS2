#include "content/cameras.hpp"

#include "content/added_packages.hpp"
#include "content/downloads.hpp"
#include "content/install.hpp"
#include "diag/log.hpp"
#include "formats/effects_script.hpp"
#include "paths/any_case.hpp"
#include "paths/names.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <exception>
#include <format>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>

namespace ts2::content {

namespace fs = std::filesystem;

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Each product's TSData/Res folder, oldest release first.
std::vector<fs::path> resFolders(std::vector<Product> products) {
    std::stable_sort(products.begin(), products.end(), [](const Product& a, const Product& b) { return a.releaseOrder < b.releaseOrder; });
    std::vector<fs::path> folders;
    std::set<fs::path> seen;
    for (const auto& product : products) {
        for (const auto& objects : product.objectPackages) {
            fs::path res = objects.parent_path();
            while (res.has_relative_path() && lower(res.filename().string()) != "res") {
                res = res.parent_path();
            }
            if (seen.insert(res).second) {
                folders.push_back(res);
            }
        }
    }
    return folders;
}

// The limits stop a broken file, such as one that includes itself, from holding up the start.
class CameraFolder {
public:
    explicit CameraFolder(const fs::path& folder) { read(paths::anyCase(folder / "cameras.txt"), 0, true); }

    const std::vector<camera::Config>& cameras() const { return cameras_; }

private:
    static constexpr int kMaxDepth = 8, kMaxFiles = 64;
    static constexpr std::uintmax_t kMaxFileBytes = 1u << 20;

    void read(const fs::path& file, int depth, bool mayMiss) {
        if (depth > kMaxDepth || files_ >= kMaxFiles) {
            diag::warnOnce("cameras: " + diag::utf8(file) + " is left out, the camera files include too many");
            return;
        }
        ++files_;
        std::error_code error;
        const bool found = fs::is_regular_file(file, error);
        const std::uintmax_t bytes = found ? fs::file_size(file, error) : 0;
        if (!found || error || bytes > kMaxFileBytes) {
            if (found || !mayMiss) {
                diag::warnOnce("cameras: " + diag::utf8(file) + " is missing or can't be read");
            }
            return;
        }
        std::string text(static_cast<std::size_t>(bytes), '\0');
        std::ifstream in(file, std::ios::binary);
        in.read(text.data(), static_cast<std::streamsize>(text.size()));
        text.resize(static_cast<std::size_t>(std::max<std::streamsize>(in.gcount(), 0)));
        readText(text, file.parent_path(), depth);
    }

    void readText(const std::string& text, const fs::path& folder, int depth) {
        std::istringstream in(text);
        std::string own;
        for (std::string line; std::getline(in, line);) {
            std::istringstream words(line);
            std::string command, name;
            words >> command;
            if (command != "include" && command != "sinclude") {
                own += line + '\n';
                continue;
            }
            take(own);
            own.clear();
            // A backslash in the name parts folders, so it escapes nothing.
            if (const auto path = words >> std::quoted(name, '"', '\0') ? inFolder(name) : std::nullopt) {
                read(paths::anyCase(folder / *path), depth + 1, command == "sinclude");
            } else {
                diag::warnOnce("cameras: an include without a file of the camera folder is left out");
            }
        }
        take(own);
    }

    void take(const std::string& text) {
        for (auto& camera : camera::parse(text)) {
            cameras_.push_back(std::move(camera));
        }
    }

    // None for a path that could leave the camera folder.
    static std::optional<fs::path> inFolder(std::string name) {
        std::replace(name.begin(), name.end(), '\\', '/');
        const auto path = paths::pathFromUtf8(name);
        if (!path || path->empty() || path->has_root_path()) {
            return std::nullopt;
        }
        // Windows also takes ".. " and "..." as names of folders above.
        const bool climbs = std::any_of(path->begin(), path->end(), [](const fs::path& part) { return paths::foldedName(part).empty(); });
        return climbs ? std::nullopt : path;
    }

    std::vector<camera::Config> cameras_;
    int files_ = 0;
};

} // namespace

void readCamera(const fs::path& folder, std::string_view name, std::optional<camera::Config>& camera) {
    const CameraFolder files(folder);
    for (const auto& definition : files.cameras()) {
        if (!camera::isNamed(definition, name)) {
            continue;
        }
        if (!camera) {
            camera.emplace();
            camera->name = definition.name;
            camera->controller = definition.controller;
        }
        camera::merge(*camera, definition);
    }
}

std::optional<camera::Config> findCamera(const fs::path& installRoot, std::string_view name, const fs::path& saveFolder) {
    return findCamera(findProducts(installRoot), name, saveFolder);
}

std::optional<camera::Config> findCamera(const std::vector<Product>& products, std::string_view name, const fs::path& saveFolder) {
    std::optional<camera::Config> found;
    const auto folders = resFolders(products);
    for (auto res = folders.rbegin(); res != folders.rend() && !found; ++res) {
        readCamera(paths::anyCase(*res / "UserData" / "Cameras"), name, found);
    }
    if (!saveFolder.empty()) {
        readCamera(saveFolder / "Cameras", name, found);
    }
    return found;
}

std::optional<fs::path> globalLot(const fs::path& installRoot, std::string_view name) {
    const auto folders = resFolders(findProducts(installRoot));
    for (auto res = folders.rbegin(); res != folders.rend(); ++res) {
        fs::path file = *res / "GlobalLots" / name;
        file += ".package";
        file = paths::anyCase(file);
        std::error_code ec;
        if (fs::is_regular_file(file, ec)) {
            return file;
        }
    }
    return std::nullopt;
}

std::optional<effects::File> joinEffects(ResourceIndex& index) {
    struct Read {
        std::uint32_t instance = 0;
        effects::File file;
    };
    std::vector<Read> files;
    for (const auto& resource : index.resources()) {
        if (resource.entry.key.type != effects::kEffectsType) {
            continue;
        }
        try {
            files.push_back({resource.entry.key.instance, effects::parse(index.read(resource))});
        } catch (const std::exception& ex) {
            diag::warnOnce("effects: " + diag::utf8(index.packagePath(resource.package)) + " can't be read and is passed over: " + ex.what());
        }
    }
    std::stable_sort(files.begin(), files.end(), [](const Read& a, const Read& b) { return a.instance < b.instance; });
    std::optional<effects::File> joined;
    for (auto& read : files) {
        if (joined) {
            effects::merge(*joined, std::move(read.file));
        } else {
            joined = std::move(read.file);
        }
    }
    return joined;
}

void addEffectScript(const fs::path& installRoot, effects::File& into) {
    auto folders = resFolders(findProducts(installRoot));
    std::reverse(folders.begin(), folders.end());
    std::error_code error;
    for (const fs::path& res : folders) {
        const fs::path programs = paths::anyCase(res.parent_path().parent_path() / "TSBin");
        if (!fs::is_directory(programs, error)) {
            continue;
        }
        const fs::path folder = programs / "Plugins";
        // A script can only include files of its own folder and the folders in it.
        const auto open = [&](std::string_view name) -> std::optional<std::string> {
            constexpr std::uintmax_t kLargest = 8u << 20;
            std::string path(name);
            std::replace(path.begin(), path.end(), '\\', '/');
            const fs::path inside = paths::pathFromUtf8(path).value_or(fs::path()).lexically_normal();
            if (inside.empty() || inside.has_root_path() || *inside.begin() == "..") {
                return std::nullopt;
            }
            std::error_code ec;
            const fs::path file = paths::anyCase(folder / inside);
            if (!fs::is_regular_file(file, ec) || fs::file_size(file, ec) > kLargest || ec) {
                return std::nullopt;
            }
            std::ifstream in(file, std::ios::binary);
            std::ostringstream text;
            text << in.rdbuf();
            return std::move(text).str();
        };
        if (const auto text = open("main.fx")) {
            const auto report = effects::addScript(into, *text, open);
            diag::info(std::format("effects: {} from {}", report.effects, diag::utf8(folder / "main.fx")));
            if (!report.error.empty()) {
                diag::warnOnce(std::format("effects: {} stops at line {}, and the effects after it are missing: {}", report.file.empty() ? "main.fx" : report.file, report.line, report.error));
            }
        }
        return;
    }
}

EffectsFiles::EffectsFiles(const fs::path& installRoot) : installRoot_(installRoot) {
    const auto products = findProducts(installRoot);
    for (const auto& res : resFolders(products)) {
        if (fs::path file = paths::anyCase(res / "Effects" / "effects.package"); fs::is_regular_file(file)) {
            paths_.push_back(std::move(file));
        }
    }
    const auto added = addedPackages(products);
    paths_.insert(paths_.end(), added.begin(), added.end());
}

const effects::File* EffectsFiles::all() {
    if (read_) {
        return joined_ ? &*joined_ : nullptr;
    }
    read_ = true;
    const auto start = std::chrono::steady_clock::now();
    ResourceIndex index;
    const auto add = [&](const fs::path& path, std::optional<std::uint32_t> localGroup) {
        try {
            index.addPackage(path, localGroup);
        } catch (const std::exception& ex) {
            diag::warnOnce("effects: " + diag::utf8(path) + " can't be read and is passed over: " + ex.what());
        }
    };
    for (const auto& path : paths_) {
        add(path, addedPackageGroup(path));
    }
    const auto downloads = downloadsWith(effects::kEffectsType);
    for (const auto& path : downloads) {
        add(path, packageNameGroup(path));
    }
    joined_ = joinEffects(index);
    if (joined_) {
        addEffectScript(installRoot_, *joined_);
        diag::info(std::format("effects: {} files, {} from Downloads, {} names, read in {:.0f} ms", paths_.size() + downloads.size(), downloads.size(),
                               joined_->names.size(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()));
    }
    return joined_ ? &*joined_ : nullptr;
}

const effects::File* EffectsFiles::with(std::string_view name) {
    const auto* joined = all();
    return joined != nullptr && joined->find(name) != nullptr ? joined : nullptr;
}

} // namespace ts2::content
