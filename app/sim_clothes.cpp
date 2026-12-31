#include "sim_clothes.hpp"

#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "scene/age_data.hpp"

#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

namespace app {

namespace {

std::optional<ts2::scene::AgeData> ownAgeData(const std::filesystem::path& file) {
    constexpr std::uint32_t kAgeData = 0xAC598EAC, kOwn = 1;
    ts2::dbpf::Package package{file};
    std::optional<ts2::dbpf::IndexEntry> data, references;
    for (const auto& e : package.entries()) {
        if (e.key.instance == kOwn && e.key.type == kAgeData) {
            data = e;
        } else if (e.key.instance == kOwn && e.key.type == ts2::reflist::kType) {
            references = e;
        }
    }
    if (!data || !references) {
        return std::nullopt;
    }
    return ts2::scene::readAgeData(ts2::propset::parse(package.read(*data)), ts2::reflist::parse(package.read(*references)));
}

} // namespace

std::vector<ts2::scenegraph::Link> clothesOf(const CharacterFiles& files, std::span<const std::uint32_t> guids,
                                             const ts2::scene::OutfitCatalog& catalog) {
    std::vector<ts2::scene::AgeData> looks;
    for (const std::uint32_t guid : guids) {
        const auto file = files.find(guid);
        if (file == files.end()) {
            continue;
        }
        try {
            if (auto own = ownAgeData(file->second)) {
                looks.push_back(std::move(*own));
            }
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::string("a Sim's clothes can't be read from its character file: ") + ex.what());
        }
    }
    std::vector<const ts2::scene::AgeData*> each;
    for (const auto& look : looks) {
        each.push_back(&look);
    }
    return ts2::sim::broughtOutfits(each, catalog);
}

ts2::sim::ProductOf productsIn(const ts2::scene::OutfitCatalog& catalog) {
    return [&catalog](const ts2::scenegraph::Link& outfit) {
        const auto* part = ts2::scene::findPart(catalog, outfit);
        return part != nullptr ? part->product : 1u;
    };
}

} // namespace app
