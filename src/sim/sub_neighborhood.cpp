#include "sim/sub_neighborhood.hpp"

#include "formats/lot_description.hpp"
#include "formats/lot_records.hpp"
#include "formats/nhood_terrain.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "formats/str.hpp"
#include "formats/resource_types.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <stdexcept>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kObjectsType = 0xABD0DC63;
constexpr std::uint32_t kInstalledPacksType = 0xEBFEE342;

// The neighborhood record keeps lot ids in 16 bits.
bool validLotId(std::int32_t id) {
    return id >= 0 && id <= std::numeric_limits<std::int16_t>::max();
}
constexpr std::uint32_t kObjectsVersion = 0xCB;
constexpr std::uint32_t kSuburbType = 4;
// The season of each quarter a sub-neighborhood made from a template starts with.
constexpr std::array<std::uint8_t, 4> kTemplateSeasons{1, 2, 3, 0};

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

dbpf::StoredResource* find(dbpf::PackageImage& image, std::uint32_t type) {
    const auto it = std::find_if(image.resources.begin(), image.resources.end(), [&](const dbpf::StoredResource& r) { return r.key.type == type; });
    return it == image.resources.end() ? nullptr : &*it;
}

void rewrite(dbpf::StoredResource& resource, std::vector<std::uint8_t> body) {
    resource = dbpf::storeResource(resource.key, body);
}

// The neighborhood record keeps its global inventory and its lots' (under their new ids, in id
// order). Its households' and Sims' inventories go to the neighborhood it joins.
void moveNeighborhoodRecord(dbpf::StoredResource& resource, const SubNeighborhoodPlace& place) {
    auto record = ngbh::readRecord(bodyOf(resource));
    if (!record) {
        throw std::runtime_error("sub-neighborhood: the template's neighborhood record can't be read");
    }
    std::vector<std::pair<std::int16_t, ngbh::Inventory>> lots;
    for (auto& [id, inventory] : record->lots) {
        const auto to = place.lotIds.find(id);
        if (to == place.lotIds.end()) {
            throw std::runtime_error("sub-neighborhood: a lot inventory names a lot the template has no new id for");
        }
        if (!validLotId(to->second)) {
            throw std::runtime_error("sub-neighborhood: a new lot id is out of range");
        }
        lots.emplace_back(static_cast<std::int16_t>(to->second), std::move(inventory));
    }
    std::sort(lots.begin(), lots.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    record->lots = std::move(lots);
    record->families.clear();
    record->neighbors.clear();
    rewrite(resource, ngbh::writeRecord(*record));
}

// The objects record of the older Pets template (0xC2) is laid out as the newest one.
void upgradeObjects(dbpf::StoredResource& resource) {
    auto body = bodyOf(resource);
    if (body.size() < 4) {
        throw std::runtime_error("sub-neighborhood: the template's objects record is cut short");
    }
    const std::uint32_t version = body[0] | body[1] << 8 | body[2] << 16 | static_cast<std::uint32_t>(body[3]) << 24;
    if (version == kObjectsVersion) {
        return;
    }
    if (version != ngbh::kSameLayoutVersion) {
        throw std::runtime_error("sub-neighborhood: the template's objects record is of a version not known yet");
    }
    body[0] = static_cast<std::uint8_t>(kObjectsVersion);
    rewrite(resource, std::move(body));
}

// The type attributes hold every object type the game holds them for, in GUID order: the
// template's own values, zeros for the rest.
void fillTypeAttributes(dbpf::StoredResource& resource, const SubNeighborhoodPlace& place) {
    auto lists = lotrecords::readKeyedLists(bodyOf(resource));
    if (!lists) {
        throw std::runtime_error("sub-neighborhood: the template's type attributes can't be read");
    }
    std::map<std::uint32_t, std::vector<std::uint16_t>> byType;
    for (auto& [type, values] : lists->lists) {
        byType[type] = std::move(values);
    }
    for (const auto& [type, count] : place.typeAttributes) {
        byType.try_emplace(type, std::vector<std::uint16_t>(count, 0));
    }
    lists->lists.assign(byType.begin(), byType.end());
    rewrite(resource, lotrecords::writeKeyedLists(*lists));
}

void nameNeighborhood(dbpf::StoredResource& resource, const SubNeighborhoodPlace& place) {
    auto info = lotrecords::readNeighborhoodInfo(bodyOf(resource));
    if (!info) {
        throw std::runtime_error("sub-neighborhood: the template's info record can't be read");
    }
    info->linked = info->id;
    info->id = place.mainId;
    info->value1 = place.number;
    info->value2 = kSuburbType;
    info->products = place.newestPack;
    info->bytes = kTemplateSeasons;
    rewrite(resource, lotrecords::writeNeighborhoodInfo(*info));
}

// The terrain's byte per tile corner is written zero, as the game writes it (see nhood::Terrain).
void clearTerrainBytes(dbpf::StoredResource& resource, const SubNeighborhoodPlace&) {
    auto terrain = nhood::readTerrainRecord(bodyOf(resource));
    if (!terrain) {
        throw std::runtime_error("sub-neighborhood: the template's terrain can't be read");
    }
    terrain->extraColumns = terrain->heightColumns;
    terrain->extraRows = terrain->heightRows;
    terrain->extra.assign(terrain->heights.size(), 0);
    rewrite(resource, nhood::writeTerrainRecord(*terrain));
}

constexpr std::uint8_t kThai = 0x13;

// The game's text reader turns each bullet (U+2022) in a Thai text, which marks where a line may
// break, into a zero-width space (U+200B).
void thaiBreaks(std::string& text) {
    const std::string bullet = "\xE2\x80\xA2", zeroWidthSpace = "\xE2\x80\x8B";
    for (std::size_t at = text.find(bullet); at != std::string::npos; at = text.find(bullet, at + zeroWidthSpace.size())) {
        text.replace(at, bullet.size(), zeroWidthSpace);
    }
}

// The neighborhood's name and description (its catalog strings) are written again, read as the
// game's text reader reads them.
void rewriteName(dbpf::StoredResource& resource) {
    auto record = str::readRecord(bodyOf(resource));
    if (!record) {
        throw std::runtime_error("sub-neighborhood: the template's name can't be read");
    }
    for (str::Entry& entry : record->entries) {
        if (entry.language == kThai) {
            thaiBreaks(entry.value);
        }
    }
    rewrite(resource, str::writeRecord(*record));
}

constexpr std::uint32_t kLotStringsBase = 0x8000;  // a lot's name and description: string table 0x8000 + its id
constexpr std::uint8_t kLanguages = 0x2C;

// A lot's string table, written again under its new id. The game copies only the texts: every
// language from 1 to 0x2C, those the table lacks with language 1's, Thai bullets turned into
// zero-width spaces. The name and the descriptions are those of the table already at the new id,
// when the template has one there that no lot moves away from, and empty when it has none.
std::vector<std::uint8_t> lotStrings(std::span<const std::uint8_t> body, const str::StringTable* existing) {
    const auto byLanguage = [](const str::StringTable& table) {
        std::map<std::uint8_t, std::vector<const str::Entry*>> out;
        for (const str::Entry& e : table.entries) {
            out[e.language].push_back(&e);
        }
        return out;
    };
    const str::StringTable table = str::parse(body);
    const auto texts = byLanguage(table);
    const auto notes = existing != nullptr ? byLanguage(*existing) : decltype(texts){};
    const auto inLanguage = [](const auto& lists, std::uint8_t language) {
        const auto own = lists.find(language);
        const auto first = lists.find(1);
        return own != lists.end() ? own->second : first != lists.end() ? first->second : std::vector<const str::Entry*>{};
    };
    str::Record out;
    if (existing != nullptr) {
        out.name = existing->name;
    }
    for (std::uint8_t language = 1; language <= kLanguages; ++language) {
        const auto from = inLanguage(texts, language);
        const auto described = inLanguage(notes, language);
        for (std::size_t i = 0; i < from.size(); ++i) {
            str::Entry e{language, from[i]->value, i < described.size() ? described[i]->description : std::string{}};
            if (language == kThai) {
                thaiBreaks(e.value);
            }
            out.entries.push_back(std::move(e));
        }
    }
    return str::writeRecord(out);
}

// Each lot's string table moves to its new id. A table at an id no lot takes stays.
void moveLotStrings(dbpf::PackageImage& image, const SubNeighborhoodPlace& place) {
    const auto stringsKey = [](std::int32_t lot) {
        return dbpf::ResourceKey{types::kStringTable, 0xFFFFFFFF, kLotStringsBase + static_cast<std::uint32_t>(lot), 0};
    };
    const auto findTable = [&](std::int32_t lot) {
        const auto it = std::find_if(image.resources.begin(), image.resources.end(),
                                     [&](const dbpf::StoredResource& r) { return r.key == stringsKey(lot); });
        return it == image.resources.end() ? nullptr : &*it;
    };
    const auto movesAway = [&](std::int32_t lot) { return place.lotIds.contains(lot); };
    std::vector<dbpf::StoredResource> moved;
    for (const auto& [from, to] : place.lotIds) {
        const dbpf::StoredResource* source = findTable(from);
        if (source == nullptr) {
            continue;
        }
        const dbpf::StoredResource* there = movesAway(to) ? nullptr : findTable(to);
        std::optional<str::StringTable> existing;
        if (there != nullptr) {
            existing = str::parse(bodyOf(*there));
        }
        moved.push_back(dbpf::storeResource(stringsKey(to), lotStrings(bodyOf(*source), existing ? &*existing : nullptr)));
    }
    dbpf::removeResources(image, [&](const dbpf::ResourceKey& key) {
        return std::any_of(place.lotIds.begin(), place.lotIds.end(), [&](const auto& ids) { return key == stringsKey(ids.first) || key == stringsKey(ids.second); });
    });
    for (dbpf::StoredResource& r : moved) {
        image.dataOrder.push_back(image.resources.size());
        image.resources.push_back(std::move(r));
    }
}

// A lot description takes the lot's new id, as its key's instance and inside, and is written at the
// newest version.
void renumberLot(dbpf::StoredResource& resource, const SubNeighborhoodPlace& place) {
    const auto body = bodyOf(resource);
    auto lot = nhood::readLotDescriptionRecord(body);
    if (!lot) {
        lot = nhood::readOlderLotDescriptionRecord(body);
    }
    if (!lot) {
        throw std::runtime_error("sub-neighborhood: a lot description of the template can't be read");
    }
    const auto to = place.lotIds.find(lot->id);
    if (to == place.lotIds.end() || resource.key.instance != static_cast<std::uint32_t>(lot->id)) {
        throw std::runtime_error("sub-neighborhood: a lot of the template has no new id");
    }
    if (!validLotId(to->second)) {
        throw std::runtime_error("sub-neighborhood: a new lot id is out of range");
    }
    lot->id = to->second;
    dbpf::ResourceKey key = resource.key;
    key.instance = static_cast<std::uint32_t>(to->second);
    resource = dbpf::storeResource(key, nhood::writeLotDescriptionRecord(*lot));
}

} // namespace

dbpf::PackageImage makeSubNeighborhood(const dbpf::PackageImage& tmpl, const SubNeighborhoodPlace& place) {
    dbpf::PackageImage out = tmpl;
    for (dbpf::StoredResource& resource : out.resources) {
        if (resource.key.type == nhood::kLotDescriptionType) {
            renumberLot(resource, place);
        }
    }
    moveLotStrings(out, place);
    const std::pair<std::uint32_t, void (*)(dbpf::StoredResource&, const SubNeighborhoodPlace&)> steps[] = {
        {ngbh::kType, moveNeighborhoodRecord},
        {kObjectsType, [](dbpf::StoredResource& r, const SubNeighborhoodPlace&) { upgradeObjects(r); }},
        {lotrecords::kKeyedListsType, fillTypeAttributes},
        {lotrecords::kNeighborhoodInfoType, nameNeighborhood},
        {nhood::kTerrainType, clearTerrainBytes},
    };
    for (const auto& [type, step] : steps) {
        dbpf::StoredResource* resource = find(out, type);
        if (resource == nullptr) {
            throw std::runtime_error("sub-neighborhood: the template lacks a record every template has");
        }
        step(*resource, place);
    }
    if (dbpf::StoredResource* name = find(out, types::kCatalogString)) {
        rewriteName(*name);
    }
    if (dbpf::StoredResource* packs = find(out, kInstalledPacksType)) {
        rewrite(*packs, place.installedPacks);
    }
    return out;
}

} // namespace ts2::sim
