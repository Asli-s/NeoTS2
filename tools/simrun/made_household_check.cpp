#include "made_household_check.hpp"

#include "formats/dbpf_writer.hpp"
#include "formats/dbpf.hpp"
#include "formats/fami.hpp"
#include "formats/objd.hpp"
#include "formats/propset.hpp"
#include "formats/qfs.hpp"
#include "formats/reference_list.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "formats/str.hpp"
#include "scene/age_data.hpp"
#include "scene/assets.hpp"
#include "scene/outfit_catalog.hpp"
#include "sim/index_code_source.hpp"
#include "sim/made_household.hpp"
#include "sim/made_wardrobe.hpp"
#include "sim/template_households.hpp"
#include "sim/template_wardrobes.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

namespace {

ts2::dbpf::PackageImage readPackage(const char* path) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    return ts2::dbpf::readImage(std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
}

std::vector<std::uint8_t> recordOf(const ts2::dbpf::PackageImage& package, std::uint32_t type, std::uint32_t instance) {
    for (const auto& r : package.resources) {
        if (r.key.type == type && r.key.instance == instance) {
            return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes;
        }
    }
    return {};
}

using Key = std::pair<std::uint32_t, std::uint32_t>;  // type and instance

std::map<Key, std::vector<std::uint8_t>> wardrobeOf(const ts2::dbpf::PackageImage& package, std::uint32_t household) {
    std::map<Key, std::vector<std::uint8_t>> all, out;
    for (const auto& r : package.resources) {
        if (r.key.type == ts2::sim::kWardrobeType || r.key.type == ts2::sim::kWardrobeEntryType || r.key.type == ts2::reflist::kType) {
            all[{r.key.type, r.key.instance}] = r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes;
        }
    }
    const auto take = [&](std::uint32_t type, std::uint32_t instance) {
        out[{type, instance}] = all[{type, instance}];
        out[{ts2::reflist::kType, instance}] = all[{ts2::reflist::kType, instance}];
    };
    take(ts2::sim::kWardrobeType, household);
    for (const auto& [key, body] : all) {
        const auto list = all.find({ts2::reflist::kType, key.second});
        if (key.first != ts2::sim::kWardrobeEntryType || list == all.end()) {
            continue;
        }
        const auto links = ts2::reflist::parse(list->second);
        if (links.size() > 1 && links[1].type == ts2::sim::kWardrobeType && links[1].instance == household) {
            take(key.first, key.second);
        }
    }
    return out;
}

// By Sim GUID.
std::map<std::uint32_t, ts2::scene::AgeData> ageDataOf(const std::filesystem::path& characters) {
    constexpr std::uint32_t kObjectDefinition = 0x4F424A44, kAgeData = 0xAC598EAC;
    std::map<std::uint32_t, ts2::scene::AgeData> out;
    for (const auto& file : std::filesystem::directory_iterator(characters)) {
        ts2::dbpf::Package package{file.path()};
        std::uint32_t guid = 0;
        std::vector<std::uint8_t> data, references;
        for (const auto& e : package.entries()) {
            if (e.key.type == kObjectDefinition) {
                guid = ts2::objd::parse(package.read(e)).guid();
            } else if (e.key.type == kAgeData && e.key.instance == 1) {
                data = package.read(e);
            } else if (e.key.type == ts2::reflist::kType && e.key.instance == 1) {
                references = package.read(e);
            }
        }
        if (guid != 0 && !data.empty() && !references.empty()) {
            out[guid] = ts2::scene::readAgeData(ts2::propset::parse(data), ts2::reflist::parse(references));
        }
    }
    return out;
}

} // namespace

int checkMadeHouseholds(ts2::content::ResourceIndex& index, const char* install, int count, char** args) {
    if (count < 3) {
        std::fprintf(stderr, "a neighborhood before, the game's after and the household ids are needed\n");
        return 2;
    }
    constexpr std::size_t kAge = 0x3A, kSpecies = 0xBA;
    ts2::dbpf::PackageImage hood = readPackage(args[0]);
    const ts2::dbpf::PackageImage game = readPackage(args[1]);
    ts2::sim::IndexCodeSource code(index);
    std::map<std::uint32_t, ts2::sim::HouseholdSim> sims;  // by GUID
    for (const auto& r : game.resources) {
        if (r.key.type != ts2::sdsc::kType) {
            continue;
        }
        if (const auto sim = ts2::sdsc::readRecord(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes)) {
            sims[sim->guid] = {sim->personData.at(kAge), sim->personData.at(kSpecies)};
        }
    }
    const auto looks = ageDataOf(std::filesystem::path(args[1]).parent_path() / "Characters");
    ts2::scene::Assets assets{install};
    const auto catalog = ts2::scene::readOutfitCatalog(assets.skinCatalog(), assets.skinCatalogProducts());
    const auto productOf = [&](const ts2::scenegraph::Link& outfit) {
        const auto part = std::ranges::find_if(catalog.parts, [&](const auto& p) { return p.key == outfit; });
        return part != catalog.parts.end() ? part->product : 1u;
    };
    int wrong = 0;
    for (int i = 2; i < count; ++i) {
        const int expected = std::stoi(args[i], nullptr, 0);
        const auto gameFamily = recordOf(game, ts2::fami::kType, static_cast<std::uint32_t>(expected));
        const auto gameName = recordOf(game, ts2::types::kStringTable, static_cast<std::uint32_t>(expected));
        if (gameFamily.empty() || gameName.empty()) {
            std::printf("household 0x%X: the game has none\n", expected);
            return 2;
        }
        const ts2::fami::Family theirs = ts2::fami::parse(gameFamily);
        const auto names = ts2::str::readRecord(gameName);
        std::vector<ts2::sim::HouseholdSim> members;
        for (const std::uint32_t guid : theirs.members) {
            members.push_back(sims[guid]);
        }
        ts2::sim::NewHousehold made;
        made.name = names && !names->entries.empty() ? names->entries.front().value : std::string();
        made.members = theirs.members;
        made.album = theirs.id7;
        made.funds = ts2::sim::startingFunds(code, members, false);
        const std::int16_t id = ts2::sim::freeHouseholdId(hood, ts2::sim::unloadedHouseholds(hood));
        ts2::sim::addHousehold(hood, id, made);
        const bool sameFamily = recordOf(hood, ts2::fami::kType, static_cast<std::uint32_t>(id)) == gameFamily;
        const bool sameName = recordOf(hood, ts2::types::kStringTable, static_cast<std::uint32_t>(id)) == gameName;
        std::printf("%s: id 0x%X (the game's 0x%X), %d funds, record %s, name %s\n", made.name.c_str(), id, expected, made.funds,
                    sameFamily ? "the same" : "DIFFERS", sameName ? "the same" : "DIFFERS");
        wrong += (id != expected) + !sameFamily + !sameName;

        const auto gameWardrobe = wardrobeOf(game, static_cast<std::uint32_t>(expected));
        // The game's numbers for its indexes come from a count of its own, so ours start at its first.
        const auto first = gameWardrobe.lower_bound({ts2::sim::kWardrobeEntryType, 0});
        std::vector<const ts2::scene::AgeData*> people;
        for (const std::uint32_t guid : theirs.members) {
            if (const auto look = looks.find(guid); look != looks.end()) {
                people.push_back(&look->second);
            }
        }
        const auto outfits = ts2::sim::broughtOutfits(people);
        ts2::sim::addWardrobe(hood, id, outfits, first != gameWardrobe.end() ? first->first.second : 1, productOf);
        const bool sameWardrobe = wardrobeOf(hood, static_cast<std::uint32_t>(id)) == gameWardrobe;
        std::printf("  wardrobe: %zu outfits of %zu Sims, %zu records in the game's, %s\n", outfits.size(), people.size(), gameWardrobe.size(),
                    sameWardrobe ? "the same" : "DIFFERS");
        wrong += !sameWardrobe;
    }
    const ts2::dbpf::PackageImage before = readPackage(args[0]);
    int changed = 0, removed = 0;
    std::map<std::pair<std::uint32_t, std::uint64_t>, std::vector<std::uint8_t>> now;
    const auto keyOf = [](const ts2::dbpf::ResourceKey& k) { return std::pair{k.type, std::uint64_t{k.group} << 32 | k.instance}; };
    for (const auto& r : hood.resources) {
        now[keyOf(r.key)] = r.bytes;
    }
    for (const auto& r : before.resources) {
        const auto at = now.find(keyOf(r.key));
        removed += at == now.end();
        changed += at != now.end() && at->second != r.bytes;
    }
    std::printf("%zu records before, %zu now: %d changed, %d removed\n", before.resources.size(), hood.resources.size(), changed, removed);
    return wrong == 0 ? 0 : 1;
}
