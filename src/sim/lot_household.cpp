#include "sim/lot_household.hpp"

#include "formats/fami.hpp"
#include "formats/famt.hpp"
#include "formats/lot_records.hpp"
#include "formats/neighbor_remap.hpp"
#include "formats/ngbh.hpp"
#include "formats/objd.hpp"
#include "formats/reference_list.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "formats/srel.hpp"
#include "sim/character_file.hpp"
#include "sim/lot_place.hpp"
#include "sim/sub_neighborhood.hpp"
#include "sim/template_households.hpp"
#include "sim/template_lots.hpp"
#include "sim/template_sims.hpp"
#include "sim/template_wardrobes.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <stdexcept>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
// A neighbor id is a positive 16-bit number.
constexpr std::int32_t kMostNeighborIds = 32767;
// The Sims' own data tables carry the description's type in the instance's high word.
constexpr std::uint32_t kSimTables = sdsc::kType;
// Records of the household that the placed lot no longer holds, at instance 1: a small table naming
// the household (what else it holds is not known yet), the household's DNA index and the exported
// tables, which the lot gets again at instance 2.
constexpr std::uint32_t kHouseholdLink = 0x6DB6F410;
constexpr std::uint32_t kExportedInstance = 1;
// The household's picture.
constexpr std::uint32_t kHouseholdPicture = 0x6CD85218;
// The GUID table: 64 zero bytes, "batG", its version, a zero and the count, then the pairs.
constexpr std::size_t kGuidPairsAt = 80;
constexpr std::uint32_t kGuidTableVersion = 0x55;
constexpr std::uint32_t kInstalledPacksType = 0xEBFEE342;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& r) {
    return r.compressed ? qfs::decompress(r.bytes) : r.bytes;
}

std::uint32_t u32(std::span<const std::uint8_t> b, std::size_t at) {
    return static_cast<std::uint32_t>(b[at] | b[at + 1] << 8 | b[at + 2] << 16 | static_cast<std::uint32_t>(b[at + 3]) << 24);
}

void put32(std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t v) {
    for (std::size_t i = 0; i < 4; ++i) {
        b[at + i] = static_cast<std::uint8_t>(v >> (8 * i));
    }
}

std::uint32_t neighborInstance(std::int16_t id) {
    return static_cast<std::uint16_t>(id);
}

std::uint32_t singleGuid(const FirstLoadDraws& draws) {
    const std::uint32_t top = draws.below(8);
    return (top & 7u) << 29 | (draws.guidCounts(1) & 0x1FFFFFFFu);
}

const dbpf::StoredResource* findKey(const dbpf::PackageImage& image, std::uint32_t type, std::uint32_t instance) {
    const auto it = std::find_if(image.resources.begin(), image.resources.end(),
                                 [&](const dbpf::StoredResource& r) { return r.key.type == type && r.key.instance == instance; });
    return it == image.resources.end() ? nullptr : &*it;
}

struct CatalogSim {
    sdsc::SimDescription description;
    const dbpf::PackageImage* file = nullptr;
};

// The lot's household laid out as a neighborhood template holds one, for the template merges: its
// family record, name table and wardrobe, and each Sim's description, DNA, data tables, the
// relationships among them, their family ties and a neighborhood record holding their inventories.
dbpf::PackageImage householdTemplate(const dbpf::PackageImage& catalog, std::int16_t family, const std::set<std::int16_t>& sims) {
    dbpf::PackageImage out;
    const auto add = [&](const dbpf::StoredResource& r) {
        out.resources.push_back(r);
        out.dataOrder.push_back(out.resources.size() - 1);
    };
    const auto isSim = [&](std::uint32_t id) { return id <= 0xFFFF && sims.contains(static_cast<std::int16_t>(id)); };
    const std::uint32_t familyInstance = neighborInstance(family);
    ngbh::Record record;
    for (const dbpf::StoredResource& r : catalog.resources) {
        const std::uint32_t t = r.key.type, i = r.key.instance;
        if (((t == fami::kType || t == types::kStringTable) && i == familyInstance) || t == sdsc::kType || t == famt::kType ||
            t == kWardrobeType || t == kWardrobeEntryType || t == reflist::kType) {
            add(r);
        } else if ((t == types::kSimDna && isSim(i)) || (t == types::kDataTables && r.key.instanceHigh == kSimTables && isSim(i)) ||
                   (t == srel::kType && isSim(i >> 16) && isSim(i & 0xFFFF))) {
            add(r);
        } else if (t == ngbh::kLotSimInventoryType && isSim(i)) {
            auto inventory = ngbh::readLotSimInventory(bodyOf(r));
            if (!inventory) {
                throw std::runtime_error("lot household: a Sim's inventory can't be read");
            }
            record.neighbors.emplace_back(static_cast<std::int16_t>(i), std::move(*inventory));
        }
    }
    std::sort(record.neighbors.begin(), record.neighbors.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    add(dbpf::storeResource({ngbh::kType, kLocalGroup, 1, 0}, ngbh::writeRecord(record)));
    return out;
}

// The GUID table with the new pairs after the ones it holds, at the newest version.
std::vector<std::uint8_t> appendGuids(std::vector<std::uint8_t> table, const neighbor_remap::Pairs& pairs) {
    if (table.size() < kGuidPairsAt || u32(table, kGuidPairsAt - 4) != (table.size() - kGuidPairsAt) / 8 ||
        (table.size() - kGuidPairsAt) % 8 != 0 || !std::equal(table.begin() + 64, table.begin() + 68, "batG")) {
        throw std::runtime_error("lot household: the lot's GUID table can't be read");
    }
    for (const auto& [from, to] : pairs) {
        table.resize(table.size() + 8);
        put32(table, table.size() - 8, from);
        put32(table, table.size() - 4, to);
    }
    put32(table, 68, kGuidTableVersion);
    put32(table, kGuidPairsAt - 4, static_cast<std::uint32_t>((table.size() - kGuidPairsAt) / 8));
    return table;
}

} // namespace

bool holdsHousehold(const dbpf::PackageImage& catalog) {
    return std::any_of(catalog.resources.begin(), catalog.resources.end(), [](const dbpf::StoredResource& r) { return r.key.type == fami::kType; });
}

LotHouseholdOutput importLotHousehold(dbpf::PackageImage& hood, const LotHouseholdInput& in, const FirstLoadDraws& draws) {
    const dbpf::StoredResource* familyRecord = nullptr;
    for (const dbpf::StoredResource& r : in.catalog.resources) {
        if (r.key.type == fami::kType) {
            if (familyRecord != nullptr || r.key.instance > 0xFFFF) {
                throw std::runtime_error("lot household: the lot's family records are broken");
            }
            familyRecord = &r;
        }
    }
    if (familyRecord == nullptr) {
        throw std::runtime_error("lot household: the lot holds no household");
    }
    const auto family = static_cast<std::int16_t>(familyRecord->key.instance);
    const fami::Family oldFamily = fami::parse(bodyOf(*familyRecord));

    // The Sims, in the order the game copies them.
    std::map<std::uint32_t, const dbpf::PackageImage*> fileOfGuid;
    for (const dbpf::PackageImage& file : in.characters) {
        for (const dbpf::StoredResource& r : file.resources) {
            if (r.key.type == types::kObjectDefinition) {
                fileOfGuid[objd::parse(bodyOf(r)).guid()] = &file;
            }
        }
    }
    std::vector<CatalogSim> sims;
    std::set<std::int16_t> simIds;
    for (const dbpf::StoredResource& r : in.catalog.resources) {
        if (r.key.type == sdsc::kType) {
            CatalogSim sim{sdsc::parse(bodyOf(r)), nullptr};
            const auto file = fileOfGuid.find(sim.description.guid);
            if (file == fileOfGuid.end()) {
                throw std::runtime_error("lot household: a Sim has no character file");
            }
            sim.file = file->second;
            simIds.insert(sim.description.neighborId);
            sims.push_back(std::move(sim));
        }
    }
    std::sort(sims.begin(), sims.end(), [](const CatalogSim& a, const CatalogSim& b) {
        return static_cast<std::int32_t>(a.description.guid) < static_cast<std::int32_t>(b.description.guid);
    });
    const dbpf::PackageImage tmpl = householdTemplate(in.catalog, family, simIds);

    // New ids are searched from the neighborhood's counter, its value last.
    std::set<std::int32_t> usedIds;
    std::int32_t nextId = 1;
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == sdsc::kType) {
            usedIds.insert(sdsc::parse(bodyOf(r)).neighborId);
        } else if (r.key.type == lotrecords::kShortRecordType) {
            const auto body = bodyOf(r);
            if (body.size() >= 2) {
                nextId = body[body.size() - 2] | body[body.size() - 1] << 8;
            }
        }
    }
    const std::uint32_t firstWardrobeEntry = singleGuid(draws);
    TemplateHouseholds households;
    households.order = {family};
    households.unloaded = unloadedHouseholds(hood);
    households.ids7[family] = oldFamily.id7;
    households.lots[oldFamily.lot] = in.lotId;
    households.lots[oldFamily.currentLot] = in.lotId;
    TemplateSims merged;
    for (const CatalogSim& sim : sims) {
        std::int32_t id = std::max(nextId, 1);
        while (id <= kMostNeighborIds && usedIds.contains(id)) {
            ++id;
        }
        // The counter is read as 16 bits, so it can start past the last id.
        if (id > kMostNeighborIds) {
            throw std::runtime_error("lot household: no free neighbor id left");
        }
        usedIds.insert(id);
        nextId = id + 1;
        const std::int16_t from = sim.description.neighborId;
        merged.ids[from] = static_cast<std::int16_t>(id);
        merged.guids[from] = singleGuid(draws);
        households.members[family].push_back(merged.guids[from]);
    }

    merged.families = mergeTemplateHouseholds(hood, tmpl, households);
    mergeTemplateSims(hood, tmpl, merged);
    mergeTemplateRecords(hood, tmpl, merged, in.objectExists);
    if (findKey(tmpl, kWardrobeType, neighborInstance(family)) != nullptr) {
        TemplateWardrobes wardrobes;
        wardrobes.firstEntries[family] = firstWardrobeEntry;
        mergeTemplateWardrobes(hood, tmpl, merged.families, wardrobes);
    }

    LotHouseholdOutput out;
    std::vector<std::string> names = in.characterFiles;
    neighbor_remap::Pairs newGuids;
    for (const CatalogSim& sim : sims) {
        TemplateSimCopy copy;
        copy.fileName = newCharacterFileName(in.hoodId, names);
        if (copy.fileName.empty()) {
            throw std::runtime_error("lot household: no free character file name left");
        }
        names.push_back(copy.fileName + ".package");
        copy.guid = merged.guids.at(sim.description.neighborId);
        newGuids.emplace_back(sim.description.guid, copy.guid);
        // The character file keeps its own installed packs record.
        std::vector<std::uint8_t> ownPacks;
        for (const dbpf::StoredResource& r : sim.file->resources) {
            if (r.key.type == kInstalledPacksType) {
                ownPacks = bodyOf(r);
            }
        }
        out.characters.emplace_back(copy.fileName, copyTemplateCharacter(*sim.file, copy, ownPacks));
    }

    // The lot file.
    dbpf::PackageImage lot = catalogLotPackage(in.catalog, in.installedPacks);
    std::optional<neighbor_remap::Tables> exported;
    if (const dbpf::StoredResource* r = findKey(lot, neighbor_remap::kExportType, kExportedInstance)) {
        exported = neighbor_remap::readExport(bodyOf(*r));
    }
    if (!exported) {
        throw std::runtime_error("lot household: the lot's exported tables can't be read");
    }
    if (!exported->others.empty()) {
        throw std::runtime_error("lot household: Sims outside the household came along, which can't be placed yet");
    }
    for (const auto& [from, to] : merged.ids) {
        exported->neighborIds.emplace_back(neighborInstance(from), neighborInstance(to));
    }
    exported->guids = newGuids;
    for (dbpf::StoredResource& r : lot.resources) {
        if (r.key.type == kGuidTableType && r.key.group == kLocalGroup && r.key.instance == 1) {
            r = dbpf::storeResource(r.key, appendGuids(bodyOf(r), newGuids));
        }
    }
    const std::uint32_t familyInstance = neighborInstance(family);
    dropWardrobe(lot, familyInstance);
    dbpf::removeResources(lot, [&](const dbpf::ResourceKey& k) {
        return ((k.type == fami::kType || k.type == types::kStringTable) && k.instance == familyInstance) || k.type == sdsc::kType ||
               k.type == ngbh::kLotSimInventoryType || (k.type == types::kDataTables && k.instanceHigh == kSimTables) ||
               ((k.type == kHouseholdLink || k.type == lotrecords::kDnaIndexType || k.type == neighbor_remap::kExportType) &&
                k.instance == kExportedInstance) ||
               (k.type == types::kImage && k.instance == kHouseholdPicture);
    });
    lot.resources.push_back(dbpf::storeResource({neighbor_remap::kExportType, kLocalGroup, kRemapInstance, 0}, neighbor_remap::writeExport(*exported)));
    lot.dataOrder.push_back(lot.resources.size() - 1);
    out.lot = std::move(lot);
    return out;
}

} // namespace ts2::sim
