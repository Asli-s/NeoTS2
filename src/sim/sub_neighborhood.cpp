#include "sim/sub_neighborhood.hpp"

#include "formats/business.hpp"
#include "formats/lot_description.hpp"
#include "formats/lot_records.hpp"
#include "formats/nhood_terrain.hpp"
#include "formats/ngbh.hpp"
#include "formats/objd.hpp"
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
constexpr std::uint32_t kDowntown = 3;

// The season of each quarter a sub-neighborhood made from a template starts with. The three kinds of
// vacation place have their own.
std::array<std::uint8_t, 4> templateSeasons(std::uint32_t type) {
    switch (type) {
    case 5: return {0, 0, 2, 2};
    case 6: return {2, 2, 3, 3};
    case 7: return {1, 1, 1, 1};
    default: return {1, 2, 3, 0};
    }
}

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
    const auto body = bodyOf(resource);
    auto record = ngbh::readRecord(body);
    if (!record) {
        record = ngbh::readOlderRecord(body);  // the University templates' version 0x70
    }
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

// The objects record of the older Pets (0xC2), Nightlife (0xBE) and University (0x70) templates is laid
// out as the newest one.
void upgradeObjects(dbpf::StoredResource& resource) {
    auto body = bodyOf(resource);
    if (body.size() < 4) {
        throw std::runtime_error("sub-neighborhood: the template's objects record is cut short");
    }
    const std::uint32_t version = body[0] | body[1] << 8 | body[2] << 16 | static_cast<std::uint32_t>(body[3]) << 24;
    if (version == kObjectsVersion) {
        return;
    }
    constexpr std::uint32_t kUniversityObjectsVersion = 0x70, kNightlifeObjectsVersion = 0xBE;
    if (version != ngbh::kSameLayoutVersion && version != kUniversityObjectsVersion && version != kNightlifeObjectsVersion) {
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
    info->linked = place.templateId;
    info->id = place.mainId;
    info->value1 = place.number;
    info->value2 = place.type;
    info->value3 = place.type == kDowntown ? 1 : 0;
    info->products = place.newestPack;
    if (place.pack != 0) {
        info->value4 = place.pack;
    }
    info->bytes = templateSeasons(place.type);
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
// language from 1 to 0x2C, those the table lacks and empty texts with language 1's, Thai bullets
// turned into zero-width spaces. The name and the descriptions are those of the table already at
// the new id, when the template has one there that no lot moves away from, and empty when it has none.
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
    const auto english = inLanguage(texts, 1);
    for (std::uint8_t language = 1; language <= kLanguages; ++language) {
        const auto from = inLanguage(texts, language);
        const auto described = inLanguage(notes, language);
        for (std::size_t i = 0; i < from.size(); ++i) {
            const std::string& value = from[i]->value.empty() && i < english.size() ? english[i]->value : from[i]->value;
            str::Entry e{language, value, i < described.size() ? described[i]->description : std::string{}};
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

constexpr std::size_t kFirstNameText = 0, kSurnameText = 2;

// A copied Sim's catalog strings (first name, description, surname), written again with no table
// name and every text's description from language 1. A Sim of family 0x7FFF, 0x7FFE or 0x7FFC gets
// every language with as many texts as language 1, an empty or missing text filled from language 1,
// and its first name and surname from `newNames` when it has them.
std::vector<std::uint8_t> characterStrings(const str::StringTable& table, bool everyLanguage,
                                           const std::vector<std::pair<std::string, std::string>>& newNames) {
    std::map<std::uint8_t, std::vector<const str::Entry*>> byLanguage;
    for (const str::Entry& e : table.entries) {
        byLanguage[e.language].push_back(&e);
    }
    const std::vector<const str::Entry*> english = byLanguage[1];
    str::Record out;
    const auto add = [&](std::uint8_t language, std::size_t i, const std::string& value) {
        str::Entry e{language, value, i < english.size() ? english[i]->description : std::string{}};
        if (language == kThai) {
            thaiBreaks(e.value);
        }
        out.entries.push_back(std::move(e));
    };
    if (everyLanguage) {
        for (std::uint8_t language = 1; language <= kLanguages; ++language) {
            const auto own = byLanguage.find(language);
            for (std::size_t i = 0; i < english.size(); ++i) {
                const bool hasOwn = own != byLanguage.end() && i < own->second.size() && !own->second[i]->value.empty();
                const std::string* value = hasOwn ? &own->second[i]->value : &english[i]->value;
                if (!newNames.empty() && i == kFirstNameText) {
                    value = &newNames[language - 1].first;
                } else if (!newNames.empty() && i == kSurnameText) {
                    value = &newNames[language - 1].second;
                }
                add(language, i, *value);
            }
        }
    } else {
        // In the order the writer wants (see str::writeRecord).
        std::vector<std::uint8_t> languages;
        for (const auto& [language, texts] : byLanguage) {
            if (!texts.empty()) {
                languages.push_back(language);
            }
        }
        std::stable_sort(languages.begin(), languages.end(), [](std::uint8_t a, std::uint8_t b) {
            return static_cast<std::int8_t>(a - 1) < static_cast<std::int8_t>(b - 1);
        });
        for (const std::uint8_t language : languages) {
            const auto& texts = byLanguage[language];
            for (std::size_t i = 0; i < texts.size(); ++i) {
                add(language, i, texts[i]->value);
            }
        }
    }
    return str::writeRecord(out);
}

// A Sim's definition: its name in 64 bytes, its fields from 0x40, then its name again as a text. The
// templates' version 0x8C has the layout of the newest, 0x8D.
constexpr std::size_t kDefinitionNameSize = 64;
constexpr std::size_t kDefinitionVersionAt = 0x40;
constexpr std::size_t kDefinitionGuidAt = 0x40 + 2 * objd::field::kGuid1;
constexpr std::size_t kDefinitionSecondGuidAt = 0x40 + 2 * 0x1D;  // object data 0x1D, a Sim's GUID again
constexpr std::size_t kDefinitionTextAt = 0x118;
constexpr std::uint32_t kDefinitionVersion = 0x8D;
constexpr std::uint32_t kOlderDefinitionVersion = 0x8C;

std::uint32_t readU32(std::span<const std::uint8_t> bytes, std::size_t at) {
    return bytes[at] | bytes[at + 1] << 8 | bytes[at + 2] << 16 | static_cast<std::uint32_t>(bytes[at + 3]) << 24;
}

void writeU32(std::vector<std::uint8_t>& bytes, std::size_t at, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

std::vector<std::uint8_t> characterDefinition(std::span<const std::uint8_t> body, const std::string& name, std::uint32_t guid) {
    if (body.size() < kDefinitionTextAt + 4 || readU32(body, kDefinitionTextAt) != body.size() - kDefinitionTextAt - 4) {
        throw std::runtime_error("template Sim: the definition is not laid out as a Sim's");
    }
    const std::uint32_t version = readU32(body, kDefinitionVersionAt);
    if (version != kDefinitionVersion && version != kOlderDefinitionVersion) {
        throw std::runtime_error("template Sim: the definition is of a version not known yet");
    }
    if (name.size() >= kDefinitionNameSize || name.find('\0') != std::string::npos) {
        throw std::runtime_error("template Sim: the new name does not fit the definition");
    }
    std::vector<std::uint8_t> out(body.begin(), body.begin() + kDefinitionTextAt + 4);
    std::fill(out.begin(), out.begin() + kDefinitionNameSize, std::uint8_t{0});
    std::copy(name.begin(), name.end(), out.begin());
    writeU32(out, kDefinitionVersionAt, kDefinitionVersion);
    writeU32(out, kDefinitionGuidAt, guid);
    writeU32(out, kDefinitionSecondGuidAt, guid);
    writeU32(out, kDefinitionTextAt, static_cast<std::uint32_t>(name.size()));
    out.insert(out.end(), name.begin(), name.end());
    return out;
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
    // The game sets each lot's corner heights as it places the template's lots, and setting them
    // marks the lot info with flag 0x20.
    constexpr std::uint32_t kHeightsSet = 0x20;
    lot->own.flags |= kHeightsSet;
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

void moveLotOwners(dbpf::PackageImage& made, const std::map<std::int32_t, std::int32_t>& lotIds,
                   const std::map<std::int16_t, std::int16_t>& neighborIds) {
    const auto newId = [&](std::int32_t neighbor) -> std::int16_t {
        const auto to = neighbor > 0 && neighbor <= std::numeric_limits<std::int16_t>::max() ? neighborIds.find(static_cast<std::int16_t>(neighbor))
                                                                                             : neighborIds.end();
        return to == neighborIds.end() ? std::int16_t{0} : to->second;
    };
    const auto moved = [&](const auto& people) {
        std::remove_cvref_t<decltype(people)> out;
        for (const auto& [neighbor, person] : people) {
            if (const std::int16_t to = newId(neighbor); to != 0) {
                out[to] = person;
            }
        }
        return out;
    };
    const auto newLot = [&](std::uint32_t lot) { return lotIds.find(static_cast<std::int32_t>(lot)); };
    dbpf::removeResources(made, [&](const dbpf::ResourceKey& key) { return key.type == business::kType && newLot(key.instance) == lotIds.end(); });
    for (dbpf::StoredResource& resource : made.resources) {
        if (resource.key.type == nhood::kLotDescriptionType) {
            auto lot = nhood::readLotDescriptionRecord(bodyOf(resource));
            if (!lot) {
                throw std::runtime_error("sub-neighborhood: a lot description can't be read");
            }
            if (lot->owner != 0) {
                lot->owner = newId(lot->owner);
                rewrite(resource, nhood::writeLotDescriptionRecord(*lot));
            }
        } else if (resource.key.type == business::kType) {
            business::Business business = business::parse(bodyOf(resource));
            business.customers = moved(business.customers);
            business.employees = moved(business.employees);
            dbpf::ResourceKey key = resource.key;
            key.instance = static_cast<std::uint32_t>(newLot(key.instance)->second);
            resource = dbpf::storeResource(key, business::write(business));
        }
    }
}

bool getsRandomName(const dbpf::PackageImage& file) {
    constexpr std::size_t kKeepsName = 0x30, kTemplateGuidLow = 0x46, kTemplateGuidHigh = 0x47;
    constexpr std::uint32_t kProfessorTemplate = 0x8EA1056C, kCountTemplate = 0xCF99CB2E;
    const auto definition = std::find_if(file.resources.begin(), file.resources.end(),
                                         [](const dbpf::StoredResource& r) { return r.key.type == types::kObjectDefinition; });
    if (definition == file.resources.end()) {
        throw std::runtime_error("template Sim: the character file lacks its definition");
    }
    const auto body = bodyOf(*definition);
    const auto field = [&](std::size_t n) -> std::uint16_t {
        const std::size_t at = kDefinitionVersionAt + 2 * n;
        if (at + 2 > body.size()) {
            throw std::runtime_error("template Sim: the definition is not laid out as a Sim's");
        }
        return static_cast<std::uint16_t>(body[at] | body[at + 1] << 8);
    };
    const std::uint32_t templateGuid = field(kTemplateGuidLow) | static_cast<std::uint32_t>(field(kTemplateGuidHigh)) << 16;
    return field(kKeepsName) == 0 && templateGuid != kProfessorTemplate && templateGuid != kCountTemplate;
}

dbpf::PackageImage copyTemplateCharacter(const dbpf::PackageImage& file, const TemplateSimCopy& copy,
                                         std::span<const std::uint8_t> installedPacks) {
    dbpf::PackageImage out = file;
    dbpf::StoredResource* strings = find(out, types::kCatalogString);
    dbpf::StoredResource* definition = find(out, types::kObjectDefinition);
    if (strings == nullptr || definition == nullptr) {
        throw std::runtime_error("template Sim: the character file lacks its definition or strings");
    }
    const str::StringTable table = str::parse(bodyOf(*strings));
    const auto firstNames = table.forLanguage(1);
    if (!copy.newNames.empty() && (!copy.specialFamily || copy.newNames.size() != kLanguages || firstNames.size() <= kSurnameText)) {
        throw std::runtime_error("template Sim: new names for a Sim that can't take them");
    }
    rewrite(*strings, characterStrings(table, copy.specialFamily, copy.newNames));
    const std::string firstName = !copy.newNames.empty() ? copy.newNames.front().first
                                  : firstNames.empty()   ? std::string{}
                                                         : firstNames.front()->value;
    rewrite(*definition, characterDefinition(bodyOf(*definition), copy.fileName + " - " + firstName, copy.guid));
    for (dbpf::StoredResource& resource : out.resources) {
        if (resource.key.type == kInstalledPacksType) {
            rewrite(resource, std::vector<std::uint8_t>(installedPacks.begin(), installedPacks.end()));
        }
    }
    return out;
}

} // namespace ts2::sim
