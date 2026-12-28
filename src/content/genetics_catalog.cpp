#include "content/genetics_catalog.hpp"

#include "content/added_packages.hpp"
#include "content/downloads.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/propset.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <set>

namespace ts2::content {

namespace {

namespace fs = std::filesystem;

constexpr std::uint32_t kSkinTone = 0x4C158081, kHairTone = 0x8C1580B5, kTextureOverlay = 0x2C1FD8A1;

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string value(const std::map<std::string, std::string>& set, const char* key) {
    const auto it = set.find(key);
    return it != set.end() ? it->second : std::string{};
}

} // namespace

GeneticsCatalog loadGeneticsCatalog(const std::vector<Product>& products) {
    GeneticsCatalog catalog;
    std::set<std::string> seenSkins, seenHairs, seenEyes;
    const auto isColour = [](std::uint32_t type) { return type == kSkinTone || type == kHairTone || type == kTextureOverlay; };
    const auto take = [&](std::uint32_t type, const std::vector<std::uint8_t>& bytes) {
        const auto set = propset::parse(bytes);
        if (!set.contains("genetic") || (type == kTextureOverlay && value(set, "subtype") != "3")) {
            return;
        }
        GeneticColour colour{lower(value(set, "family")), std::strtof(value(set, "genetic").c_str(), nullptr)};
        // A broken file's value that isn't a number would match no range of values.
        if (!std::isfinite(colour.genetic)) {
            return;
        }
        auto& list = type == kSkinTone ? catalog.skins : type == kHairTone ? catalog.hairs : catalog.eyes;
        auto& seen = type == kSkinTone ? seenSkins : type == kHairTone ? seenHairs : seenEyes;
        if (seen.insert(colour.guid).second) {
            list.push_back(std::move(colour));
        }
    };
    const auto packages = catalogPackages(products, "Skins");
    const LastCopies last(packages, std::array{kSkinTone, kHairTone, kTextureOverlay});
    for (std::size_t i = 0; i < packages.size(); ++i) {
        try {
            dbpf::Package package{packages[i]};
            for (const auto& e : package.entries()) {
                if (!isColour(e.key.type) || !last.isIn(i, packages[i], e.key)) {
                    continue;
                }
                try {
                    take(e.key.type, package.read(e));
                } catch (const std::exception& ex) {
                    diag::warnOnce(std::string("genetics: a colour that can't be read is left out: ") + ex.what());
                }
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("genetics: a skin catalog that can't be read is left out: ") + ex.what());
        }
    }
    ResourceIndex downloads;
    addDownloads(downloads);
    for (const auto& r : downloads.resources()) {
        try {
            if (isColour(r.entry.key.type)) {
                take(r.entry.key.type, downloads.read(r));
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("genetics: a custom colour that can't be read is left out: ") + ex.what());
        }
    }
    return catalog;
}

const GeneticColour* findColour(const std::vector<GeneticColour>& colours, const std::string& guid) {
    const std::string wanted = lower(guid);
    const auto it = std::find_if(colours.begin(), colours.end(), [&](const GeneticColour& c) { return c.guid == wanted; });
    return it != colours.end() ? &*it : nullptr;
}

} // namespace ts2::content
