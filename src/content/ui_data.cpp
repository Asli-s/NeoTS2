#include "content/ui_data.hpp"

#include "content/downloads.hpp"

#include "content/install.hpp"
#include "formats/hash.hpp"
#include "formats/image.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"
#include "paths/any_case.hpp"
#include "paths/languages.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

namespace ts2::content {

namespace {

namespace fs = std::filesystem;

constexpr std::uint8_t kUsEnglish = 1;

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

// A product's TSData/Res folder, above its objects package.
std::optional<fs::path> resFolder(const fs::path& objects) {
    for (fs::path p = objects.parent_path(); p.has_relative_path(); p = p.parent_path()) {
        if (lower(utf8(p.filename())) == "res") {
            return p;
        }
    }
    return std::nullopt;
}

} // namespace

std::vector<UiPackage> uiPackages(const fs::path& install) {
    std::vector<UiPackage> out;
    std::set<fs::path> seen;
    for (const auto& product : findProducts(install)) {
        for (const auto& objects : product.objectPackages) {
            const auto res = resFolder(objects);
            if (!res || !seen.insert(*res).second) {
                continue;
            }
            const fs::path ui = paths::anyCase(*res / "UI" / "ui.package");
            if (fs::exists(ui)) {
                out.push_back({ui, std::nullopt});
            }
            // A stuff pack keeps some text tables in StuffPack/Text, such as Kitchen & Bath's Build
            // table 310. Which copy the game reads where both folders hold a table is not known yet,
            // and the Text folder's is kept.
            for (const fs::path& text : {paths::anyCase(*res / "StuffPack" / "Text"), paths::anyCase(*res / "Text")}) {
                if (!fs::is_directory(text)) {
                    continue;
                }
                std::vector<fs::path> packages;
                for (const auto& item : fs::directory_iterator(text)) {
                    if (item.is_regular_file() && lower(utf8(item.path().extension())) == ".package") {
                        packages.push_back(item.path());
                    }
                }
                std::sort(packages.begin(), packages.end());
                for (const auto& p : packages) {
                    out.push_back({p, hash::groupId(utf8(p.stem()))});
                }
            }
        }
    }
    return out;
}

UiData::UiData(const fs::path& install) {
    for (const auto& p : uiPackages(install)) {
        index_.addPackage(p.path, p.localGroup);
    }
    // Each product's pictures with text in them, in the game's language, win over the shared ones
    // of every product. Products without that language's folder add nothing.
    std::set<fs::path> seen;
    const std::string_view language = paths::languageName(str::textLanguage());
    for (const auto& product : findProducts(install)) {
        for (const auto& objects : product.objectPackages) {
            const auto res = resFolder(objects);
            if (!language.empty() && res && seen.insert(*res).second) {
                const fs::path ui = paths::anyCase(*res / "Locale" / std::string(language) / "UI" / "ui.package");
                if (fs::exists(ui)) {
                    index_.addPackage(ui);
                }
            }
        }
    }
    addDownloads(index_);
}

std::optional<std::vector<ui::Window>> UiData::script(std::uint32_t group, std::uint32_t instance) {
    const auto* r = smallLayouts_ && group == kScripts ? index_.find({types::kUiScript, kSmallScripts, instance, 0}) : nullptr;
    if (!r) {
        r = index_.find({types::kUiScript, group, instance, 0});
    }
    if (!r) {
        return std::nullopt;
    }
    const auto data = index_.read(*r);
    return ui::parse(std::string_view(reinterpret_cast<const char*>(data.data()), data.size()));
}

std::optional<tga::Pixels> UiData::image(std::uint32_t group, std::uint32_t instance) {
    const auto* r = index_.find({types::kImage, group, instance, 0});
    if (!r) {
        return std::nullopt;
    }
    return image::decode(index_.read(*r));
}

std::vector<tga::Pixels> UiData::sharedImages(std::uint32_t group) {
    std::map<std::uint32_t, const ResourceIndex::Resource*> found;
    for (const auto& r : index_.resources()) {
        const auto& key = r.entry.key;
        if (key.type == types::kImage && key.group == group && lower(utf8(index_.packagePath(r.package).filename())) == "ui.package") {
            found[key.instance] = &r;
        }
    }
    std::vector<tga::Pixels> images;
    for (const auto& [instance, resource] : found) {
        if (auto picture = image::decode(index_.read(*resource))) {
            images.push_back(std::move(*picture));
        }
    }
    return images;
}

std::vector<std::uint8_t> UiData::bytes(std::uint32_t type, std::uint32_t group, std::uint32_t instance) {
    const auto* r = index_.find({type, group, instance, 0});
    return r ? index_.read(*r) : std::vector<std::uint8_t>{};
}

std::vector<std::string> UiData::texts(std::uint32_t group, std::uint32_t instance, std::uint8_t language) {
    const auto* r = index_.find({types::kStringTable, group, instance, 0});
    if (!r) {
        return {};
    }
    const std::uint64_t key = static_cast<std::uint64_t>(group) << 32 | instance;
    auto known = tables_.find(key);
    if (known == tables_.end()) {
        known = tables_.emplace(key, str::parse(index_.read(*r))).first;
    }
    std::vector<std::string> out;
    for (const str::Entry* e : known->second.inLanguage(language)) {
        out.push_back(str::asUtf8(e->value));
    }
    return out;
}

std::vector<std::vector<std::string>> UiData::languageTexts(std::uint32_t group, std::uint32_t instance) {
    const auto* r = index_.find({types::kStringTable, group, instance, 0});
    if (!r) {
        return {};
    }
    const std::uint64_t key = static_cast<std::uint64_t>(group) << 32 | instance;
    auto known = tables_.find(key);
    if (known == tables_.end()) {
        known = tables_.emplace(key, str::parse(index_.read(*r))).first;
    }
    std::vector<std::vector<std::string>> out;
    for (const auto& e : known->second.entries) {
        // Language 0 is no language the game names, so it has no list.
        if (e.language == 0) {
            continue;
        }
        if (out.size() < e.language) {
            out.resize(e.language);
        }
        out[e.language - 1u].push_back(e.value);
    }
    return out;
}

std::string UiData::text(std::uint32_t group, std::uint32_t value, std::uint8_t language) {
    const auto* r = index_.find({types::kStringTable, group, value >> 16, 0});
    const std::uint32_t n = value & 0xFFFF;
    if (!r || n == 0) {
        return {};
    }
    // A script's captions mostly come from a few tables: each is read once.
    const std::uint64_t key = static_cast<std::uint64_t>(group) << 32 | (value >> 16);
    auto known = tables_.find(key);
    if (known == tables_.end()) {
        known = tables_.emplace(key, str::parse(index_.read(*r))).first;
    }
    // Found in place, as captions are asked for every frame.
    const auto nth = [&](std::uint8_t wanted) -> const str::Entry* {
        std::uint32_t seen = 0;
        for (const auto& e : known->second.entries) {
            if (e.language == wanted && ++seen == n) {
                return &e;
            }
        }
        return nullptr;
    };
    const str::Entry* own = nth(language);
    if (own == nullptr || (own->value.empty() && language != kUsEnglish)) {
        if (const str::Entry* english = nth(kUsEnglish)) {
            return str::asUtf8(english->value);
        }
    }
    return own == nullptr ? std::string{} : str::asUtf8(own->value);
}

} // namespace ts2::content
