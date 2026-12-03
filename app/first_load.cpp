#include "first_load.hpp"

#include "content/groups_cache.hpp"
#include "content/install.hpp"
#include "content/save_writer.hpp"
#include "diag/log.hpp"
#include "diag/timing.hpp"
#include "formats/pe_version.hpp"
#include "paths/names.hpp"
#include "paths/save_folders.hpp"
#include "scene/assets.hpp"
#include "sim/character_file.hpp"
#include "sim/hood_first_load.hpp"
#include "sim/sim_random.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <bit>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <random>

namespace app {

namespace fs = std::filesystem;

namespace {

std::vector<std::uint8_t> readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A product's folder: the one above TSData, which holds its objects package.
std::optional<fs::path> productFolder(const ts2::content::Product& product) {
    for (const fs::path& objects : product.objectPackages) {
        for (fs::path p = objects.parent_path(); p.has_relative_path() && p != p.parent_path(); p = p.parent_path()) {
            if (ts2::paths::utf8Text(p.filename()) == "TSData") {
                return p.parent_path();
            }
        }
    }
    return std::nullopt;
}

// The version of the newest product's game program (TSBin/Sims2*.exe), as the game writes its own.
std::string gameVersion(const ts2::content::Product& newest) {
    const auto folder = productFolder(newest);
    std::error_code error;
    for (fs::directory_iterator it(folder ? *folder / "TSBin" : fs::path{}, error), end; folder && !error && it != end; it.increment(error)) {
        const std::string name = ts2::paths::utf8Text(it->path().filename());
        if (name.starts_with("Sims2") && it->path().extension() == ".exe") {
            if (const auto version = ts2::pe::fileVersion(readFile(it->path()))) {
                return ts2::pe::versionText(*version);
            }
        }
    }
    return {};
}

} // namespace

std::uint32_t setUpFirstLoad(const fs::path& install, const fs::path& user, const fs::path& hoodFolder, const ts2::paths::SaveFolderLock* lock,
                             ts2::scene::Assets& assets, const FirstLoadTexts& texts, std::uint32_t seed) {
    try {
        const auto products = ts2::content::inGameOrder(ts2::content::findProducts(install));
        std::vector<ts2::sim::PackTemplate> templates;
        for (const auto& product : products) {
            const auto folder = productFolder(product);
            std::error_code error;
            for (fs::directory_iterator it(folder ? *folder / "TSData" / "Res" / "NeighborhoodTemplate" : fs::path{}, error), end; folder && !error && it != end;
                 it.increment(error)) {
                if (const auto t = ts2::sim::readPackTemplate(it->path(), ts2::content::gameNumber(product))) {
                    templates.push_back(*t);
                }
            }
        }
        const std::uint32_t mask = ts2::content::installedPacksMask(products);
        ts2::sim::FirstLoadInput in;
        in.hoodFolder = hoodFolder;
        in.templates = ts2::sim::templatesToMake(templates, mask, ts2::sim::subNeighborhoodTemplates(hoodFolder));
        if (in.templates.empty()) {
            return 0;
        }
        if (lock == nullptr) {
            ts2::diag::warning("the neighborhood's packs' sub-neighborhoods are not made: the save folder is not held by this game");
            return 0;
        }
        ts2::diag::Timer timer("neighborhood: first load setup");
        in.typeAttributeTemplates = in.templates;
        in.newestPack = mask == 0 ? 0 : 31u - static_cast<std::uint32_t>(std::countl_zero(mask));
        const ts2::content::Product* newest = nullptr;
        for (const auto& product : products) {
            if (ts2::content::gameNumber(product) == static_cast<int>(in.newestPack)) {
                newest = &product;
            }
        }
        const std::string version = newest != nullptr ? gameVersion(*newest) : std::string{};
        const std::string title = in.newestPack < texts.packTitles.size() ? texts.packTitles[in.newestPack] : std::string{};
        if (title.empty() || version.empty()) {
            ts2::diag::warning("the neighborhood's packs' sub-neighborhoods are not made: the newest pack's title or version can't be read");
            return 0;
        }
        in.installedPacks = ts2::sim::installedPacksRecord(title, version);
        std::optional<ts2::content::GroupsCache> groups;
        if (const auto bytes = readFile(user / "Groups.cache"); !bytes.empty()) {
            try {
                groups = ts2::content::readGroupsCache(bytes);
                in.groups = &*groups;
            } catch (const std::exception& ex) {
                ts2::diag::warning(std::string("Groups.cache can't be read, so the packs' Sims are copied in file name order: ") + ex.what());
            }
        }
        in.objectExists = [&](std::uint32_t guid) { return assets.objectDefinition(guid) != nullptr; };

        ts2::sim::SimRandom random(seed != 0 ? seed : std::random_device{}());
        std::optional<std::int64_t> lastCount;
        in.draws.guidCounts = [&](std::uint32_t counts) {
            std::int64_t count = ts2::sim::secondsSince1997();
            if (lastCount && count <= *lastCount) {
                count = *lastCount + 1;
            }
            lastCount = count + counts - 1;
            return static_cast<std::uint32_t>(count) & 0x1FFFFFFFu;
        };
        in.draws.below = [&](std::uint32_t n) { return static_cast<std::uint32_t>((static_cast<std::uint64_t>(random()) * n) >> 32); };
        // As Make New Character names a Sim: a row of the US English first name table, then one of the
        // surname table, each taken in every language. A table missing keeps the template's names.
        in.draws.names = [&](bool female, bool human) {
            const std::uint16_t firstNames = human ? (female ? 0x97 : 0x96) : (female ? 0xEB : 0xEA);
            const std::uint16_t surnames = human ? (female ? 0xCC : 0x98) : (female ? 0xED : 0xEC);
            std::vector<std::pair<std::string, std::string>> out(ts2::sim::kNameLanguages);
            for (const auto [table, first] : {std::pair{firstNames, true}, std::pair{surnames, false}}) {
                const auto names = texts.names.find(table);
                const auto lists = texts.languageNames.find(table);
                if (names == texts.names.end() || names->second.empty() || lists == texts.languageNames.end()) {
                    return std::vector<std::pair<std::string, std::string>>{};
                }
                const auto pick = static_cast<std::size_t>((static_cast<std::uint64_t>(random()) * names->second.size()) >> 32);
                const auto rows = ts2::sim::inEveryLanguage(lists->second, pick);
                if (rows.size() != out.size()) {
                    return std::vector<std::pair<std::string, std::string>>{};
                }
                for (std::size_t i = 0; i < rows.size(); ++i) {
                    (first ? out[i].first : out[i].second) = rows[i];
                }
            }
            return out;
        };

        const ts2::sim::FirstLoadOutput out = ts2::sim::makeFirstLoad(in);
        ts2::content::SaveWriter writer(*lock);
        writer.add(out.neighborhoodPath, out.neighborhood, ts2::content::SaveTarget::Replace);
        for (const auto& [path, bytes] : out.newFiles) {
            const bool copied = std::find(out.copiedLots.begin(), out.copiedLots.end(), path) != out.copiedLots.end();
            writer.add(path, bytes, ts2::content::SaveTarget::Create,
                       copied ? ts2::dbpf::PackageLayout::KeptInPlace : ts2::dbpf::PackageLayout::Rewritten);
        }
        writer.commit();
        std::string made;
        for (const auto& t : in.templates) {
            made += (made.empty() ? "" : ", ") + t.id;
        }
        ts2::diag::info(std::format("neighborhood's first load: made the sub-neighborhoods of {} ({} new files)", made, out.newFiles.size()));
        return out.welcomePack;
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("the neighborhood's packs' sub-neighborhoods could not be made: ") + ex.what());
        return 0;
    }
}

} // namespace app
