#include "sim/hood_save_detail.hpp"

#include "diag/log.hpp"
#include "formats/datatables.hpp"
#include "formats/famt.hpp"
#include "formats/lot_records.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "formats/str.hpp"
#include "formats/swaf.hpp"
#include "sim/hood_save.hpp"
#include "sim/lot_save.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace ts2::sim::hoodsave {

namespace {

constexpr std::uint32_t kRecessiveKey = 0x10000000;  // a gene's recessive allele is saved under its number plus this

bool hasResource(const dbpf::PackageImage& hood, const dbpf::ResourceKey& key) {
    return std::any_of(hood.resources.begin(), hood.resources.end(),
                       [&](const dbpf::StoredResource& r) { return r.key == key; });
}

void append(dbpf::PackageImage& hood, const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
    hood.resources.push_back(dbpf::storeResource(key, body));
    hood.dataOrder.push_back(hood.resources.size() - 1);
}

} // namespace

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

std::optional<std::vector<propset::Property>> dnaProperties(const Genome& genome, bool bornPet) {
    std::vector<std::uint32_t> order{kSkinGene, kSkinAllelesGene, kHairGene, kEyeGene, kFaceGene};
    if (genome.contains(kCoatLayersGene)) {
        order = {kEyeGene, kSecondEyeGene, kTailGene, kEarGene, kCoatShapeGene, kCoatShapeAmountGene, kCoatFlagsGene, kCoatLayersGene};
        if (bornPet) {
            order = {kSkinGene, kSkinAllelesGene, kHairGene, kEyeGene, kFaceGene, kTailGene, kEarGene, kCoatFlagsGene, kCoatLayersGene,
                     kCoatShapeGene, kCoatShapeAmountGene, kSecondEyeGene, kMeshOverlaysGene};
        }
        for (std::uint32_t i = 0; genome.contains(kCoatColourGenes + i) && i < kMostListGenes; ++i) {
            order.insert(order.end(), {kCoatColourGenes + i, kCoatMaskGenes + i, kCoatAmountGenes + i});
        }
        order.push_back(kShapeStepsGene);
        for (std::uint32_t i = 0; genome.contains(kShapeStepGenes + i) && i < kMostListGenes; ++i) {
            order.push_back(kShapeStepGenes + i);
        }
        if (!bornPet) {
            order.push_back(kMeshOverlaysGene);
        }
        for (std::uint32_t i = 0; genome.contains(kMeshOverlayGenes + i) && i < kMostListGenes; ++i) {
            order.push_back(kMeshOverlayGenes + i);
        }
    }
    const std::set<std::uint32_t> known(order.begin(), order.end());
    for (const auto& [gene, value] : genome) {
        if (!known.contains(gene)) {
            return std::nullopt;
        }
    }
    std::vector<propset::Property> out;
    for (const std::uint32_t gene : order) {
        const auto it = genome.find(gene);
        if (it == genome.end()) {
            continue;
        }
        out.push_back({propset::kStringType, std::to_string(gene), 0, it->second.dominant, {}});
        out.push_back({propset::kStringType, std::to_string(gene + kRecessiveKey), 0, it->second.recessive, {}});
    }
    return out;
}

int addNewDescriptions(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut) {
    int added = 0;
    for (const std::int16_t id : world.addedNeighbors()) {
        const SavedNeighbor* neighbor = world.neighbor(id);
        const dbpf::ResourceKey key{sdsc::kType, 0xFFFFFFFF, static_cast<std::uint32_t>(static_cast<std::uint16_t>(id)), 0};
        if (neighbor == nullptr || leftOut.contains(id) || hasResource(hood, key)) {
            continue;
        }
        sdsc::Record record;
        for (std::size_t i = 0; i < record.personData.size(); ++i) {
            record.personData[i] = world.neighborPersonValue(id, i);
        }
        record.neighborId = id;
        record.guid = neighbor->guid;
        append(hood, key, sdsc::writeRecord(record));
        ++added;
    }
    return added;
}

int addNewDna(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut) {
    std::vector<std::uint32_t> made;
    std::set<std::int16_t> given(world.addedNeighbors().begin(), world.addedNeighbors().end());
    given.insert(world.parentsGivenGenes().begin(), world.parentsGivenGenes().end());
    for (const std::int16_t id : given) {
        const SavedNeighbor* neighbor = world.neighbor(id);
        const auto instance = static_cast<std::uint32_t>(static_cast<std::uint16_t>(id));
        const dbpf::ResourceKey key{types::kSimDna, 0xFFFFFFFF, instance, 0};
        // A made Sim has only its face gene until Create a Sim gives it the rest, or for a pet its
        // character file.
        if (neighbor == nullptr || leftOut.contains(id) || neighbor->genes.empty() ||
            (neighbor->madeAs && !neighbor->genes.contains(kSkinGene) && !neighbor->genes.contains(kCoatLayersGene)) ||
            hasResource(hood, key)) {
            continue;
        }
        const std::optional<std::vector<propset::Property>> properties =
            dnaProperties(neighbor->genes, neighbor->parentA != 0 || neighbor->genes.contains(kSkinGene));
        if (!properties) {
            diag::warning("save: a new DNA record is left out, as it holds a gene that isn't known");
            continue;
        }
        append(hood, key, propset::writeXml(*properties));
        made.push_back(instance);
    }
    if (made.empty()) {
        return 0;
    }
    for (dbpf::StoredResource& resource : hood.resources) {
        if (resource.key.type != lotrecords::kDnaIndexType) {
            continue;
        }
        std::optional<std::vector<std::uint32_t>> index = lotrecords::readDnaIndex(bodyOf(resource));
        if (!index) {
            break;
        }
        for (const std::uint32_t instance : made) {
            const auto at = std::lower_bound(index->begin(), index->end(), instance);
            if (at == index->end() || *at != instance) {
                index->insert(at, instance);
            }
        }
        resource = dbpf::storeResource(resource.key, lotrecords::writeDnaIndex(*index));
        break;
    }
    return static_cast<int>(made.size());
}

int saveChangedDna(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut) {
    int saved = 0;
    for (const std::int16_t id : world.changedGenes()) {
        const SavedNeighbor* neighbor = world.neighbor(id);
        const dbpf::ResourceKey key{types::kSimDna, 0xFFFFFFFF, static_cast<std::uint32_t>(static_cast<std::uint16_t>(id)), 0};
        const auto record = std::ranges::find(hood.resources, key, &dbpf::StoredResource::key);
        if (neighbor == nullptr || leftOut.contains(id) || record == hood.resources.end()) {
            continue;
        }
        if (const auto properties = dnaProperties(neighbor->genes, neighbor->genes.contains(kSkinGene))) {
            *record = dbpf::storeResource(key, propset::writeXml(*properties));
            ++saved;
        } else {
            diag::warning("save: a pet's changed DNA holds a gene that isn't known and is left as it was");
        }
    }
    return saved;
}

bool saveFamilyTies(dbpf::StoredResource& resource, const World& world, const std::set<std::int16_t>& leftOut) {
    const std::map<std::int16_t, std::vector<famt::Tie>>* now = world.allFamilyTies();
    if (now == nullptr) {
        return false;
    }
    famt::FamilyTies record;
    try {
        record = famt::parse(bodyOf(resource));
    } catch (const std::runtime_error&) {
        return false;
    }
    if (record.version != famt::kWrittenVersion || record.extraBytes != 0) {
        return false;
    }
    const auto same = [](const std::vector<famt::Tie>& a, const std::vector<famt::Tie>& b) {
        return std::equal(a.begin(), a.end(), b.begin(), b.end(),
                          [](const famt::Tie& x, const famt::Tie& y) { return x.type == y.type && x.other == y.other; });
    };
    const auto kept = [&](const std::vector<famt::Tie>& ties) {
        std::vector<famt::Tie> out;
        for (const famt::Tie& tie : ties) {
            if (!leftOut.contains(tie.other)) {
                out.push_back(tie);
            }
        }
        return out;
    };
    bool changed = false;
    std::set<std::int16_t> listed;
    for (famt::SimTies& sim : record.sims) {
        listed.insert(sim.sim);
        if (const auto it = now->find(sim.sim); it != now->end()) {
            std::vector<famt::Tie> ties = kept(it->second);
            if (!same(ties, sim.ties)) {
                sim.ties = std::move(ties);
                changed = true;
            }
        }
    }
    for (const auto& [sim, all] : *now) {
        const std::vector<famt::Tie> ties = kept(all);
        if (!listed.contains(sim) && !leftOut.contains(sim) && !ties.empty()) {
            const auto at = std::lower_bound(record.sims.begin(), record.sims.end(), sim,
                                             [](const famt::SimTies& s, std::int16_t id) { return s.sim < id; });
            record.sims.insert(at, famt::SimTies{sim, 1, ties});
            changed = true;
        }
    }
    if (changed) {
        resource = dbpf::storeResource(resource.key, famt::write(record));
    }
    return changed;
}

bool saveNeighborCounter(dbpf::StoredResource& resource, const World& world) {
    const std::optional<std::uint16_t> saved = lotrecords::readShortRecord(bodyOf(resource));
    const auto now = static_cast<std::uint16_t>(world.nextNeighborId());
    if (!saved || *saved == now) {
        return false;
    }
    resource = dbpf::storeResource(resource.key, lotrecords::writeShortRecord(now));
    return true;
}

namespace {

void putHoodResource(dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance, const std::vector<std::uint8_t>& body) {
    for (dbpf::StoredResource& resource : hood.resources) {
        if (resource.key.type == type && resource.key.instance == instance) {
            resource = dbpf::storeResource(resource.key, body);
            return;
        }
    }
    hood.resources.push_back(dbpf::storeResource({type, 0xFFFFFFFF, instance, 0}, body));
    hood.dataOrder.push_back(hood.resources.size() - 1);
}

// Writes the changed lines of the neighborhood's table of group names. A table that can't be read stays
// as it is and this is false, so the rest of the save goes on.
bool saveGroupNames(dbpf::PackageImage& hood, const std::set<int>& lines, const std::vector<std::string>& names) {
    constexpr std::uint32_t kGroupNames = 0x1F4;
    str::StringTable table;
    try {
        std::vector<std::uint8_t> body;
        for (const dbpf::StoredResource& resource : hood.resources) {
            if (resource.key.type == types::kStringTable && resource.key.instance == kGroupNames) {
                body = bodyOf(resource);
            }
        }
        if (!body.empty()) {
            table = str::parse(body);
        }
    } catch (const std::exception& ex) {
        diag::warning(std::string("save: the table of group names can't be read, so changed names aren't saved: ") + ex.what());
        return false;
    }
    for (const int line : lines) {
        const auto place = static_cast<std::size_t>(line - 1);
        auto record = str::withText(table, str::textLanguage(), place, names.at(place));
        table.entries = std::move(record.entries);
    }
    putHoodResource(hood, types::kStringTable, kGroupNames, str::writeRecord({table.name, table.entries}));
    return true;
}

} // namespace

int saveGroups(dbpf::PackageImage& hood, const World& world) {
    const SavedNeighborhood* saved = world.savedNeighborhood();
    if (saved == nullptr) {
        return 0;
    }
    const auto& lines = world.changedGroupNames();
    const bool written = !lines.empty() && saveGroupNames(hood, lines, saved->groupNames);
    if (world.groupNumberChanged()) {
        putHoodResource(hood, lotrecords::kGroupCounterType, 0, lotrecords::writeGroupCounter(saved->nextGroupNumber.value_or(1)));
    }
    return written ? static_cast<int>(lines.size()) : 0;
}

namespace {

// Puts `inventory` in at `id`, keeping the list in ascending id order.
void putInventory(std::vector<std::pair<std::int16_t, ngbh::Inventory>>& list, std::int16_t id, const Inventory& inventory) {
    auto at = std::lower_bound(list.begin(), list.end(), id, [](const auto& entry, std::int16_t key) { return entry.first < key; });
    if (at == list.end() || at->first != id) {
        at = list.insert(at, {id, ngbh::Inventory{ngbh::kInventoryVersion, {}, {}}});
    }
    at->second.counted = toSavedTokens(inventory.counted);
    at->second.singular = toSavedTokens(inventory.singular);
}

bool belongsIn(HoodPart part, bool playedLot, std::int16_t home, std::int16_t place) {
    if (part == HoodPart::Place) {
        return playedLot || (home < 0 && home == place);
    }
    return playedLot ? part != HoodPart::Sims : home >= 0;
}

} // namespace

int saveInventories(dbpf::StoredResource& resource, const World& world, const std::set<std::int16_t>& leftOut,
                    HoodPart part, std::uint32_t lotId, std::int16_t place) {
    std::optional<ngbh::Record> record = ngbh::readAnyRecord(bodyOf(resource));
    if (!record) {
        return 0;
    }
    int written = 0;
    for (const auto& [key, inventory] : world.usedInventories()) {
        const auto [kind, id] = key;
        const bool playedLot = kind == InventoryKind::Lot && static_cast<std::uint32_t>(id) == lotId;
        const std::int16_t home = kind == InventoryKind::Lot ? world.archiveOwner(kind, id) : std::int16_t{0};
        if (!belongsIn(part, playedLot, home, place)) {
            continue;
        }
        if (kind == InventoryKind::Global) {
            record->global.counted = toSavedTokens(inventory.counted);
            record->global.singular = toSavedTokens(inventory.singular);
            ++written;
            continue;
        }
        // Keys are 16-bit in the record. The game-wide inventory isn't saved with the neighborhood.
        if (kind == InventoryKind::GameWide || id <= 0 || id > std::numeric_limits<std::int16_t>::max()) {
            continue;
        }
        const auto key16 = static_cast<std::int16_t>(id);
        if (kind == InventoryKind::Neighbor && leftOut.contains(key16)) {
            continue;
        }
        auto& list = kind == InventoryKind::Lot ? record->lots : kind == InventoryKind::Family ? record->families : record->neighbors;
        putInventory(list, key16, inventory);
        ++written;
    }
    if (written > 0) {
        resource = dbpf::storeResource(resource.key, ngbh::writeRecord(*record));
    }
    return written;
}

namespace {

// The wants and fears of a list that fill a place, in place order.
std::vector<swaf::Want> filledPlaces(std::vector<swaf::Want> list) {
    std::erase_if(list, [](const swaf::Want& w) { return w.guid == 0; });
    return list;
}

} // namespace

std::pair<int, int> saveNeighborDataTables(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut) {
    // The game keys a neighbor's tables by the neighbor id and the description's type.
    constexpr std::uint32_t kInstanceHigh = 0xAACE2EFB;
    const auto isTables = [](const dbpf::ResourceKey& key) {
        return key.type == types::kDataTables && key.group == 0xFFFFFFFF && key.instanceHigh == kInstanceHigh;
    };
    std::unordered_map<std::uint32_t, std::size_t> loaded;
    for (std::size_t i = 0; i < hood.resources.size(); ++i) {
        if (isTables(hood.resources[i].key)) {
            loaded.emplace(hood.resources[i].key.instance, i);
        }
    }
    int written = 0;
    std::unordered_set<std::uint32_t> emptied;
    for (const auto& [id, tables] : world.neighborDataTablesInUse()) {
        if (leftOut.contains(id)) {
            continue;
        }
        const auto instance = static_cast<std::uint32_t>(static_cast<std::uint16_t>(id));
        const auto at = loaded.find(instance);
        if (tables.empty()) {
            // A record that can't be read is kept, its tables never having reached the neighbor.
            if (at != loaded.end()) {
                try {
                    datatables::parse(bodyOf(hood.resources[at->second]));
                    emptied.insert(instance);
                } catch (const std::exception&) {
                }
            }
            continue;
        }
        if (!world.neighborDataTablesChanged(id)) {
            continue;
        }
        const dbpf::ResourceKey key{types::kDataTables, 0xFFFFFFFF, instance, kInstanceHigh};
        const std::vector<std::uint8_t> body = datatables::write(savedDataTables(tables));
        if (at != loaded.end()) {
            hood.resources[at->second] = dbpf::storeResource(key, body);
        } else {
            append(hood, key, body);
        }
        ++written;
    }
    if (!emptied.empty()) {
        dbpf::removeResources(hood, [&](const dbpf::ResourceKey& key) { return isTables(key) && emptied.contains(key.instance); });
    }
    return {written, static_cast<int>(emptied.size())};
}

int saveWants(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut) {
    std::unordered_map<std::uint32_t, std::size_t> records;
    for (std::size_t i = 0; i < hood.resources.size(); ++i) {
        if (hood.resources[i].key.type == swaf::kType) {
            records.emplace(hood.resources[i].key.instance, i);
        }
    }
    int written = 0;
    for (const auto& [id, history] : world.wantsState().histories) {
        if (id <= 0 || leftOut.contains(id)) {
            continue;
        }
        const auto instance = static_cast<std::uint32_t>(id);
        const auto at = records.find(instance);
        std::vector<std::uint8_t> old;
        std::optional<swaf::Record> loaded;
        // A record an older game wrote is written anew at the current version from what the Sim
        // holds, as the game does. Its wants were brought up to date as the neighborhood loaded.
        bool older = false;
        if (at != records.end()) {
            old = bodyOf(hood.resources[at->second]);
            std::size_t leftOver = 0;
            loaded = swaf::readRecord(old, &leftOver);
            older = !loaded && old.size() >= 4 &&
                    (old[0] | old[1] << 8 | old[2] << 16 | static_cast<std::uint32_t>(old[3]) << 24) < swaf::kWrittenVersion;
            if (!loaded && !older) {
                continue;
            }
        }
        swaf::Record record;
        const swaf::Slots slots = world.wantSlots(id);
        const swaf::Want* lifetime = world.lifetimeWant(id);
        if (world.lifetimeWantChanged(id) || older) {
            record.extra = lifetime != nullptr ? std::optional(*lifetime) : std::nullopt;
        } else if (loaded) {
            record.extra = loaded->extra;
        }
        // Slots a script set this run are written as they are now. Others keep the record's own.
        const bool keep = loaded && !world.wantSlotsChanged(id);
        record.maxWants = keep ? loaded->maxWants : slots.wants;
        record.maxFears = keep ? loaded->maxFears : slots.fears;
        // The game keeps the number of extra holds here, one fewer than the holds.
        record.lastValue = keep                        ? loaded->lastValue
                           : older || world.wantSlotsChanged(id) ? static_cast<std::int16_t>(slots.holds - 1)
                                                                 : 0;
        record.wants = filledPlaces(world.wantsNow(id, false));
        record.fears = filledPlaces(world.wantsNow(id, true));
        record.historyValue = history.time;
        record.history.assign(history.records.begin(), history.records.end());
        std::vector<std::uint8_t> body;
        try {
            body = swaf::writeRecord(record);
        } catch (const std::runtime_error&) {
            // A want loaded from an older record lacks the numbers the game writes now.
            continue;
        }
        if (!older && old.size() > body.size()) {
            body.insert(body.end(), old.begin() + static_cast<std::ptrdiff_t>(body.size()), old.end());
        }
        const dbpf::ResourceKey key{swaf::kType, 0xFFFFFFFF, instance, 0};
        if (at != records.end()) {
            hood.resources[at->second] = dbpf::storeResource(key, body);
        } else {
            append(hood, key, body);
        }
        ++written;
    }
    return written;
}

} // namespace ts2::sim::hoodsave
