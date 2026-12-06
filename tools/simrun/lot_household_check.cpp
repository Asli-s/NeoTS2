#include "lot_household_check.hpp"

#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/fami.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "sim/lot_household.hpp"

#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>

namespace fs = std::filesystem;

namespace {

std::vector<std::uint8_t> readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::vector<std::uint8_t> bodyOf(const ts2::dbpf::StoredResource& r) {
    return r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes;
}

std::string keyName(const ts2::dbpf::ResourceKey& k) {
    char text[64];
    std::snprintf(text, sizeof(text), "%08X %08X %08X %08X", k.type, k.group, k.instance, k.instanceHigh);
    return text;
}

// Prints the resources of two packages that differ, and returns how many.
int compare(const char* what, const ts2::dbpf::PackageImage& ours, const ts2::dbpf::PackageImage& game) {
    std::map<std::string, std::vector<std::uint8_t>> mine, theirs;
    for (const auto& r : ours.resources) {
        mine[keyName(r.key)] = bodyOf(r);
    }
    for (const auto& r : game.resources) {
        theirs[keyName(r.key)] = bodyOf(r);
    }
    int differ = 0, same = 0;
    for (const auto& [k, bytes] : theirs) {
        const auto at = mine.find(k);
        if (at == mine.end()) {
            std::printf("%s %s: missing from ours (%zu bytes)\n", what, k.c_str(), bytes.size());
            ++differ;
        } else if (at->second != bytes) {
            std::size_t i = 0;
            while (i < bytes.size() && i < at->second.size() && bytes[i] == at->second[i]) {
                ++i;
            }
            std::printf("%s %s: differs from byte %zu (ours %zu bytes, the game's %zu)\n", what, k.c_str(), i, at->second.size(), bytes.size());
            ++differ;
        } else {
            ++same;
        }
    }
    for (const auto& [k, bytes] : mine) {
        if (!theirs.contains(k)) {
            std::printf("%s %s: only in ours (%zu bytes)\n", what, k.c_str(), bytes.size());
            ++differ;
        }
    }
    std::printf("%s: %d the same, %d differ\n", what, same, differ);
    return differ;
}

} // namespace

int checkLotHousehold(const char* /*install*/, const char* before, const char* after, const char* catalogLot, std::int32_t lotId,
                      std::uint32_t firstWardrobeEntry) {
    const fs::path beforeDir(before), afterDir(after), catalogPath(catalogLot);
    const std::string id = beforeDir.filename().string();
    ts2::dbpf::PackageImage hood = ts2::dbpf::readImage(readFile(beforeDir / (id + "_Neighborhood.package")));
    const ts2::dbpf::PackageImage gameHood = ts2::dbpf::readImage(readFile(afterDir / (id + "_Neighborhood.package")));
    const fs::path lotName = id + "_Lot" + std::to_string(lotId) + ".package";
    const ts2::dbpf::PackageImage gameLot = ts2::dbpf::readImage(readFile(afterDir / "Lots" / lotName));

    ts2::sim::LotHouseholdInput in;
    in.catalog = ts2::dbpf::readImage(readFile(catalogPath));
    const std::string stem = catalogPath.stem().string();
    std::error_code error;
    for (fs::directory_iterator it(catalogPath.parent_path(), error), end; !error && it != end; it.increment(error)) {
        if (it->path().filename().string().starts_with("cx_Character_" + stem + "_")) {
            in.characters.push_back(ts2::dbpf::readImage(readFile(it->path())));
        }
    }
    in.lotId = lotId;
    in.hoodId = id;
    for (fs::directory_iterator it(beforeDir / "Characters", error), end; !error && it != end; it.increment(error)) {
        in.characterFiles.push_back(it->path().filename().string());
    }
    for (const auto& r : gameLot.resources) {
        if (r.key.type == 0xEBFEE342 && r.key.instance == 1) {
            in.installedPacks = bodyOf(r);
        }
    }
    // Every token's object counts as one the game has.
    in.objectExists = [](std::uint32_t) { return true; };

    // The GUIDs the game drew: the wardrobe's first entry, then each member's, from its family record.
    std::deque<std::uint32_t> guids{firstWardrobeEntry};
    std::uint32_t drawn = 0;
    for (const auto& r : gameHood.resources) {
        if (r.key.type != ts2::fami::kType) {
            continue;
        }
        const auto family = ts2::fami::parse(bodyOf(r));
        if (static_cast<std::int32_t>(family.lot) == lotId) {
            guids.insert(guids.end(), family.members.begin(), family.members.end());
        }
    }
    ts2::sim::FirstLoadDraws draws;
    draws.below = [&](std::uint32_t) {
        drawn = guids.empty() ? 0 : guids.front();
        if (!guids.empty()) {
            guids.pop_front();
        }
        return drawn >> 29;
    };
    draws.guidCounts = [&](std::uint32_t) { return drawn & 0x1FFFFFFFu; };

    ts2::sim::LotHouseholdOutput out;
    try {
        out = ts2::sim::importLotHousehold(hood, in, draws);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "the household can't be placed: %s\n", e.what());
        return 1;
    }
    // The lot's own records (its description, name and empty inventory) come from placing it, which
    // --check-place-lot checks. Here they are the game's.
    for (const auto& g : gameHood.resources) {
        const bool lotRecord = (g.key.type == 0x0BF999E7 && g.key.instance == static_cast<std::uint32_t>(lotId)) ||
                               (g.key.type == 0x53545223 && g.key.instance == 0x8000u + static_cast<std::uint32_t>(lotId));
        if (lotRecord) {
            hood.resources.push_back(g);
            hood.dataOrder.push_back(hood.resources.size() - 1);
        }
    }
    for (auto& r : hood.resources) {
        if (r.key.type == ts2::ngbh::kType) {
            if (auto record = ts2::ngbh::readRecord(bodyOf(r))) {
                record->lots.emplace_back(static_cast<std::int16_t>(lotId), ts2::ngbh::Inventory{ts2::ngbh::kInventoryVersion, {}, {}});
                r = ts2::dbpf::storeResource(r.key, ts2::ngbh::writeRecord(*record));
            }
        }
    }
    compare("neighborhood", hood, gameHood);
    compare("lot", out.lot, gameLot);
    for (const auto& [name, file] : out.characters) {
        const fs::path game = afterDir / "Characters" / (name + ".package");
        if (!fs::exists(game, error)) {
            std::printf("%s: the game has no such file\n", name.c_str());
            continue;
        }
        compare(name.c_str(), file, ts2::dbpf::readImage(readFile(game)));
    }
    return 0;
}
