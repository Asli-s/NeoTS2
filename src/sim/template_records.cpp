#include "sim/template_records.hpp"

#include "formats/famt.hpp"
#include "formats/lot_records.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "formats/xobj.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <stdexcept>

namespace ts2::sim {

namespace {

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

dbpf::StoredResource* findType(dbpf::PackageImage& image, std::uint32_t type) {
    const auto it = std::find_if(image.resources.begin(), image.resources.end(), [&](const dbpf::StoredResource& r) { return r.key.type == type; });
    return it == image.resources.end() ? nullptr : &*it;
}

const dbpf::StoredResource* findType(const dbpf::PackageImage& image, std::uint32_t type) {
    const auto it = std::find_if(image.resources.begin(), image.resources.end(), [&](const dbpf::StoredResource& r) { return r.key.type == type; });
    return it == image.resources.end() ? nullptr : &*it;
}

ngbh::Record readNeighborhood(std::span<const std::uint8_t> body) {
    auto record = ngbh::readRecord(body);
    if (!record) {
        record = ngbh::readOlderRecord(body);
    }
    if (!record) {
        throw std::runtime_error("template records: a neighborhood record can't be read");
    }
    return *record;
}

// Token GUIDs whose values hold ids the game maps when an inventory joins the neighborhood.
constexpr std::uint32_t kPregnancyToken = 0xED4CB1A4;       // value 1: the other parent's Sim id
constexpr std::uint32_t kLotExportPrimary = 0x4DD398A5;     // every value: a Sim id
constexpr std::uint32_t kLotExportSecondary = 0xEDD39930;   // every value: a Sim id
constexpr std::uint16_t kTokenMemory = 0x2;                 // token flag: a memory
constexpr std::uint16_t kTokenLeftOut = 0x4;                // token flag: not kept in a Sim's list of memories
constexpr std::size_t kMemoryValues = 12;
constexpr std::size_t kMemorySim = 4, kMemoryGuidLow = 5, kMemoryGuidHigh = 6, kMemorySecondSim = 13;
constexpr std::size_t kPregnancyValues = 4, kPregnancyParent = 1;
constexpr std::int16_t kNoSim = -1;
constexpr std::int16_t kFirstSpecialHousehold = 32000;

class InventoryMerge {
public:
    InventoryMerge(const TemplateSims& sims, const ObjectExists& objectExists) : sims_(sims), objectExists_(objectExists) {}

    // A template Sim's inventory as it joins the neighborhood as Sim `to`.
    ngbh::Inventory neighbor(const ngbh::Inventory& from, std::int16_t to, const std::map<std::uint32_t, std::uint32_t>& guids) const {
        ngbh::Inventory out;
        out.version = ngbh::kInventoryVersion;
        for (xobj::Token token : from.singular) {
            mapGuid(token, guids);
            if (!kept(token.guid)) {
                continue;
            }
            mapSimValues(token, to, guids);
            if ((token.flags & kTokenLeftOut) == 0) {
                out.singular.push_back(std::move(token));
            }
        }
        for (xobj::Token token : from.counted) {
            mapGuid(token, guids);
            if (kept(token.guid)) {
                out.counted.push_back(std::move(token));
            }
        }
        return out;
    }

    // A template household's inventory as it joins the neighborhood.
    ngbh::Inventory household(const ngbh::Inventory& from, const std::map<std::uint32_t, std::uint32_t>& guids) const {
        ngbh::Inventory out;
        out.version = ngbh::kInventoryVersion;
        for (xobj::Token token : from.singular) {
            mapGuid(token, guids);
            if (token.guid == 0) {
                if (objectExists_(0)) {
                    out.singular.push_back(std::move(token));
                }
                continue;
            }
            if (token.guid == kLotExportPrimary || token.guid == kLotExportSecondary) {
                for (std::int16_t& value : token.properties) {
                    value = mapped(value).value_or(kNoSim);
                }
            }
            out.singular.push_back(std::move(token));
        }
        for (xobj::Token token : from.counted) {
            if (kept(token.guid)) {
                out.counted.push_back(std::move(token));
            }
        }
        return out;
    }

private:
    // A token is kept when it names no object or one the game has.
    bool kept(std::uint32_t guid) const {
        return guid == 0 || objectExists_(guid);
    }

    std::optional<std::int16_t> mapped(std::int16_t id) const {
        const auto it = sims_.ids.find(id);
        return it == sims_.ids.end() ? std::nullopt : std::optional<std::int16_t>(it->second);
    }

    static void mapGuid(xobj::Token& token, const std::map<std::uint32_t, std::uint32_t>& guids) {
        if (const auto it = guids.find(token.guid); it != guids.end()) {
            token.guid = it->second;
        }
    }

    // The Sim ids and GUIDs inside a token, each mapped when the template's Sims map it. Not known
    // yet: how the door key, hotel key and college tokens map the lot id in their value 0, which no
    // shipped template holds, so they stay as they are.
    void mapSimValues(xobj::Token& token, std::int16_t owner, const std::map<std::uint32_t, std::uint32_t>& guids) const {
        auto& v = token.properties;
        const auto mapAt = [&](std::size_t at) {
            if (const auto to = mapped(v[at])) {
                v[at] = *to;
            }
        };
        if ((token.flags & kTokenMemory) != 0 && v.size() >= kMemoryValues) {
            mapAt(kMemorySim);
            const std::uint32_t guid = static_cast<std::uint16_t>(v[kMemoryGuidLow]) | static_cast<std::uint32_t>(static_cast<std::uint16_t>(v[kMemoryGuidHigh])) << 16;
            if (const auto it = guids.find(guid); it != guids.end()) {
                v[kMemoryGuidLow] = static_cast<std::int16_t>(it->second & 0xFFFF);
                v[kMemoryGuidHigh] = static_cast<std::int16_t>(it->second >> 16);
            }
            if (v.size() > kMemorySecondSim) {
                mapAt(kMemorySecondSim);
            }
        } else if (token.guid == kPregnancyToken && v.size() >= kPregnancyValues) {
            // A parent the neighborhood does not get becomes the Sim itself.
            v[kPregnancyParent] = mapped(v[kPregnancyParent]).value_or(owner);
        }
    }

    const TemplateSims& sims_;
    const ObjectExists& objectExists_;
};

template <typename Entry>
void putInventory(std::vector<std::pair<std::int16_t, ngbh::Inventory>>& list, std::int16_t key, Entry inventory) {
    const auto at = std::lower_bound(list.begin(), list.end(), key, [](const auto& e, std::int16_t k) { return e.first < k; });
    if (at != list.end() && at->first == key) {
        at->second = std::move(inventory);
    } else {
        list.insert(at, {key, std::move(inventory)});
    }
}

// The neighborhood record is written at its newest version. Each template household and Sim the
// neighborhood gets that has an inventory in the template takes it, with the ids inside mapped, in
// place of any it had. The lists stay in id order.
void mergeNeighborhood(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl, const TemplateSims& sims, const ObjectExists& objectExists) {
    dbpf::StoredResource* own = findType(hood, ngbh::kType);
    const dbpf::StoredResource* theirs = findType(tmpl, ngbh::kType);
    if (own == nullptr || theirs == nullptr) {
        throw std::runtime_error("template records: a neighborhood record is missing");
    }
    ngbh::Record record = readNeighborhood(bodyOf(*own));
    const ngbh::Record from = readNeighborhood(bodyOf(*theirs));
    std::map<std::uint32_t, std::uint32_t> guids;
    std::map<std::int16_t, std::uint32_t> templateGuids;
    for (const dbpf::StoredResource& r : tmpl.resources) {
        if (r.key.type == sdsc::kType) {
            const sdsc::SimDescription d = sdsc::parse(bodyOf(r));
            templateGuids[d.neighborId] = d.guid;
        }
    }
    for (const auto& [id, guid] : sims.guids) {
        if (const auto old = templateGuids.find(id); old != templateGuids.end()) {
            guids[old->second] = guid;
        }
    }
    const auto find = [](const std::vector<std::pair<std::int16_t, ngbh::Inventory>>& list, std::int16_t key) -> const ngbh::Inventory* {
        const auto it = std::find_if(list.begin(), list.end(), [&](const auto& e) { return e.first == key; });
        return it == list.end() ? nullptr : &it->second;
    };
    const InventoryMerge merge(sims, objectExists);
    std::sort(record.families.begin(), record.families.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::sort(record.neighbors.begin(), record.neighbors.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [fromId, toId] : sims.families) {
        // An ordinary household (made under a new id) always has one, empty when the template has none.
        const ngbh::Inventory* inventory = find(from.families, fromId);
        const bool ordinary = fromId >= 1 && fromId < kFirstSpecialHousehold;
        if (inventory != nullptr && fromId != 0) {
            putInventory(record.families, toId, merge.household(*inventory, guids));
        } else if (ordinary) {
            putInventory(record.families, toId, ngbh::Inventory{ngbh::kInventoryVersion, {}, {}});
        }
    }
    for (const auto& [fromId, toId] : sims.ids) {
        if (const ngbh::Inventory* inventory = find(from.neighbors, fromId)) {
            putInventory(record.neighbors, toId, merge.neighbor(*inventory, toId, guids));
        }
    }
    *own = dbpf::storeResource(own->key, ngbh::writeRecord(record));
}

void mergeTies(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl, const TemplateSims& sims) {
    const dbpf::StoredResource* theirs = findType(tmpl, famt::kType);
    dbpf::StoredResource* own = findType(hood, famt::kType);
    if (theirs == nullptr) {
        return;
    }
    if (own == nullptr) {
        throw std::runtime_error("template records: the neighborhood has no family ties");
    }
    famt::FamilyTies ties = famt::parse(bodyOf(*own));
    for (const famt::SimTies& sim : famt::parse(bodyOf(*theirs)).sims) {
        if (!sims.guids.contains(sim.sim)) {
            continue;
        }
        famt::SimTies copy{sims.ids.at(sim.sim), sim.value, {}};
        for (const famt::Tie& tie : sim.ties) {
            if (const auto other = sims.ids.find(tie.other); other != sims.ids.end()) {
                copy.ties.push_back({tie.type, other->second});
            }
        }
        std::erase_if(ties.sims, [&](const famt::SimTies& s) { return s.sim == copy.sim; });
        ties.sims.push_back(std::move(copy));
    }
    std::sort(ties.sims.begin(), ties.sims.end(), [](const famt::SimTies& a, const famt::SimTies& b) { return a.sim < b.sim; });
    *own = dbpf::storeResource(own->key, famt::write(ties));
}

void updateIndexes(dbpf::PackageImage& hood, const TemplateSims& sims) {
    // The DNA index keeps the ids it lists, which are not every DNA record's, and gains the copies'.
    if (dbpf::StoredResource* index = findType(hood, lotrecords::kDnaIndexType)) {
        auto dna = lotrecords::readDnaIndex(bodyOf(*index));
        if (!dna) {
            throw std::runtime_error("template records: the DNA index can't be read");
        }
        for (const auto& [id, guid] : sims.guids) {
            dna->push_back(static_cast<std::uint16_t>(sims.ids.at(id)));
        }
        std::sort(dna->begin(), dna->end());
        dna->erase(std::unique(dna->begin(), dna->end()), dna->end());
        *index = dbpf::storeResource(index->key, lotrecords::writeDnaIndex(*dna));
    }
    dbpf::StoredResource* counter = findType(hood, lotrecords::kShortRecordType);
    if (counter == nullptr) {
        return;
    }
    const auto body = bodyOf(*counter);
    // The shipped neighborhoods' counter is of an older version, laid out the same, with its value last.
    if (body.size() < 2) {
        throw std::runtime_error("template records: the neighbor id counter is cut short");
    }
    std::uint16_t next = static_cast<std::uint16_t>(body[body.size() - 2] | body[body.size() - 1] << 8);
    for (const auto& [id, guid] : sims.guids) {
        next = std::max<std::uint16_t>(next, static_cast<std::uint16_t>(sims.ids.at(id) + 1));
    }
    *counter = dbpf::storeResource(counter->key, lotrecords::writeShortRecord(next));
}

} // namespace

void mergeTemplateRecords(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl, const TemplateSims& sims, const ObjectExists& objectExists) {
    mergeNeighborhood(hood, tmpl, sims, objectExists);
    mergeTies(hood, tmpl, sims);
    updateIndexes(hood, sims);
}

} // namespace ts2::sim
