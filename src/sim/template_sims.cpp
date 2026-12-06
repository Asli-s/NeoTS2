#include "sim/template_sims.hpp"

#include "formats/binary_reader.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "formats/srel.hpp"
#include "formats/swaf.hpp"
#include "sim/relationship_table.hpp"

#include <algorithm>
#include <optional>
#include <stdexcept>
#include <vector>

namespace ts2::sim {

namespace {

constexpr std::size_t kHouseholdNumber = 0x3D;  // person data: the Sim's household id
constexpr std::uint32_t kRelationshipListVersion = 3;
constexpr std::uint32_t kLastVersionWithoutValues = 0x70;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

std::uint32_t neighborInstance(std::int16_t id) {
    return static_cast<std::uint16_t>(id);
}

// A description of any version the templates or an older neighborhood hold, read into the newest
// layout. Values its person-data version lacks are 0, and so are the two numbers versions up to
// 0x70 lack. With `listOnly` it stops after the relationship list, for a description whose other
// values are replaced: some older neighborhoods' records hold a byte and numbers after the list
// whose layout is not known yet.
sdsc::Record readDescription(std::span<const std::uint8_t> body, bool listOnly = false) {
    const sdsc::SimDescription old = sdsc::parse(body);
    if (old.personData.size() > sdsc::kWrittenPersonDataCount) {
        throw std::runtime_error("template Sims: a description holds more person data than the game writes");
    }
    sdsc::Record out;
    std::copy(old.personData.begin(), old.personData.end(), out.personData.begin());
    out.neighborId = old.neighborId;
    out.guid = old.guid;
    BinaryReader r(old.rest);
    if (r.u32() != kRelationshipListVersion) {
        throw std::runtime_error("template Sims: a description's relationship list is of a version not known yet");
    }
    const std::uint32_t count = r.u32();
    if (count > r.remaining() / 4) {
        throw std::runtime_error("template Sims: a description's relationship list is cut short");
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        out.relationships.push_back(r.u32());
    }
    if (listOnly) {
        return out;
    }
    // The byte after the list. The game writes it as 0, and a version 0x70 description (the
    // University templates' hold 1) loses its value as the game upgrades it.
    if (const std::uint8_t dropped = r.u8(); dropped != 0 && old.version > kLastVersionWithoutValues) {
        throw std::runtime_error("template Sims: a description's byte the game writes as 0 is not");
    }
    if (old.version > kLastVersionWithoutValues) {
        out.value1 = r.u32();
        out.value2 = r.u32();
    }
    if (r.remaining() != 0) {
        throw std::runtime_error("template Sims: a description has bytes left over");
    }
    return out;
}

class Merge {
public:
    Merge(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl, const TemplateSims& sims) : hood_(hood), tmpl_(tmpl), sims_(sims) {}

    void run() {
        std::map<std::int16_t, sdsc::Record> descriptions;
        for (const dbpf::StoredResource& r : tmpl_.resources) {
            if (r.key.type == sdsc::kType) {
                sdsc::Record d = readDescription(bodyOf(r));
                descriptions.emplace(d.neighborId, std::move(d));
            }
        }
        for (const auto& [from, to] : sims_.ids) {
            const auto it = descriptions.find(from);
            if (it == descriptions.end()) {
                throw std::runtime_error("template Sims: a Sim to merge has no description in the template");
            }
            if (sims_.guids.contains(from)) {
                copySim(it->second, to);
            } else {
                updateSim(it->second, to);
            }
        }
        copyRelationships(descriptions);
    }

private:
    dbpf::StoredResource* findInHood(const dbpf::ResourceKey& key) {
        const auto it = std::find_if(hood_.resources.begin(), hood_.resources.end(), [&](const dbpf::StoredResource& r) { return r.key == key; });
        return it == hood_.resources.end() ? nullptr : &*it;
    }

    // Writes a resource into the neighborhood, over the one at its key or as a new one at the end.
    void put(const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
        if (dbpf::StoredResource* old = findInHood(key)) {
            *old = dbpf::storeResource(key, body);
            return;
        }
        hood_.resources.push_back(dbpf::storeResource(key, body));
        hood_.dataOrder.push_back(hood_.resources.size() - 1);
    }

    const dbpf::StoredResource* findInTemplate(std::uint32_t type, std::uint32_t instance) const {
        const auto it = std::find_if(tmpl_.resources.begin(), tmpl_.resources.end(),
                                     [&](const dbpf::StoredResource& r) { return r.key.type == type && r.key.instance == instance; });
        return it == tmpl_.resources.end() ? nullptr : &*it;
    }

    std::optional<std::int16_t> mapped(std::uint32_t templateId) const {
        const auto it = sims_.ids.find(static_cast<std::int16_t>(templateId));
        if (templateId > 0xFFFF || it == sims_.ids.end()) {
            return std::nullopt;
        }
        return it->second;
    }

    // The template's list in the neighborhood's ids, without the Sims the neighborhood does not get.
    std::vector<std::uint32_t> mappedList(const std::vector<std::uint32_t>& list) const {
        std::vector<std::uint32_t> out;
        for (const std::uint32_t id : list) {
            if (const auto to = mapped(id)) {
                out.push_back(neighborInstance(*to));
            }
        }
        return out;
    }

    // A per-Sim record of the template (DNA, data tables) put at the Sim's id in the neighborhood.
    void copyRecord(std::uint32_t type, std::int16_t from, std::int16_t to) {
        if (const dbpf::StoredResource* r = findInTemplate(type, neighborInstance(from))) {
            dbpf::ResourceKey key = r->key;
            key.instance = neighborInstance(to);
            put(key, bodyOf(*r));
        }
    }

    // The template's wants and fears with the Sim ids in them mapped. A want naming a Sim the
    // neighborhood does not get keeps the template's id.
    void copyWants(std::int16_t from, std::int16_t to) {
        const dbpf::StoredResource* r = findInTemplate(swaf::kType, neighborInstance(from));
        if (r == nullptr) {
            return;
        }
        const swaf::WantsAndFears old = swaf::parse(bodyOf(*r));
        const auto remap = [&](swaf::Want w) {
            w.id = static_cast<std::uint16_t>(to);
            if (w.type == static_cast<std::uint8_t>(1)) {
                if (const auto other = mapped(static_cast<std::uint16_t>(w.argument))) {
                    w.argument = *other;
                }
            }
            return w;
        };
        swaf::Record out;
        if (old.extra) {
            out.extra = remap(*old.extra);
        }
        out.maxWants = old.maxWants;
        out.maxFears = old.maxFears;
        for (const swaf::Want& w : old.wants) {
            out.wants.push_back(remap(w));
        }
        for (const swaf::Want& w : old.fears) {
            out.fears.push_back(remap(w));
        }
        out.lastValue = static_cast<std::int16_t>(old.lastValue);
        out.historyValue = old.historyValue;
        for (const auto& [guid, list] : old.history) {
            std::vector<swaf::Want> wants;
            for (const swaf::Want& w : list) {
                wants.push_back(remap(w));
            }
            out.history.emplace_back(guid, std::move(wants));
        }
        dbpf::ResourceKey key = r->key;
        key.instance = neighborInstance(to);
        std::vector<std::uint8_t> body = swaf::writeRecord(out);
        // Written over a longer record of the neighborhood, even an older version, the old bytes past
        // the new end stay. The game's reader stops before them.
        if (const dbpf::StoredResource* own = findInHood(key)) {
            const std::vector<std::uint8_t> previous = bodyOf(*own);
            if (previous.size() > body.size()) {
                body.insert(body.end(), previous.begin() + static_cast<std::ptrdiff_t>(body.size()), previous.end());
            }
        }
        put(key, body);
    }

    void copySim(sdsc::Record d, std::int16_t to) {
        const std::int16_t from = d.neighborId;
        if (const auto family = sims_.families.find(d.personData[kHouseholdNumber]); family != sims_.families.end()) {
            d.personData[kHouseholdNumber] = family->second;
        }
        d.neighborId = to;
        d.guid = sims_.guids.at(from);
        d.relationships = loadedRelationshipTable(mappedList(d.relationships));
        put({sdsc::kType, 0xFFFFFFFF, neighborInstance(to), 0}, sdsc::writeRecord(d));
        copyRecord(types::kSimDna, from, to);
        copyRecord(types::kDataTables, from, to);
        copyWants(from, to);
    }

    // A Sim the neighborhood already has takes the template's person data and adds the template's
    // relationships: the game loads the neighborhood's list (see loadedRelationshipTable) and adds
    // each one to the front of its bucket.
    void updateSim(const sdsc::Record& d, std::int16_t to) {
        const dbpf::ResourceKey key{sdsc::kType, 0xFFFFFFFF, neighborInstance(to), 0};
        const dbpf::StoredResource* own = findInHood(key);
        if (own == nullptr) {
            throw std::runtime_error("template Sims: a Sim the neighborhood should have has no description");
        }
        sdsc::Record out = readDescription(bodyOf(*own), true);
        out.personData = d.personData;
        out.value1 = d.value1;
        out.value2 = d.value2;
        const std::vector<std::uint32_t> table = loadedRelationshipTable(out.relationships);
        out.relationships = savedRelationshipList(table, table, mappedList(d.relationships));
        put(key, sdsc::writeRecord(out));
        copyRecord(types::kDataTables, d.neighborId, to);
        copyWants(d.neighborId, to);
    }

    void copyRelationships(const std::map<std::int16_t, sdsc::Record>& descriptions) {
        for (const dbpf::StoredResource& r : tmpl_.resources) {
            if (r.key.type != srel::kType) {
                continue;
            }
            const std::uint32_t a = r.key.instance >> 16, b = r.key.instance & 0xFFFF;
            const auto ma = mapped(a), mb = mapped(b);
            const auto first = descriptions.find(static_cast<std::int16_t>(a));
            if (!ma || !mb || first == descriptions.end()) {
                continue;
            }
            const auto& list = first->second.relationships;
            if (std::find(list.begin(), list.end(), b) == list.end()) {
                continue;
            }
            dbpf::ResourceKey key = r.key;
            key.instance = neighborInstance(*ma) << 16 | neighborInstance(*mb);
            put(key, bodyOf(r));
        }
    }

    dbpf::PackageImage& hood_;
    const dbpf::PackageImage& tmpl_;
    const TemplateSims& sims_;
};

} // namespace

void mergeTemplateSims(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl, const TemplateSims& sims) {
    Merge(hood, tmpl, sims).run();
}

} // namespace ts2::sim
