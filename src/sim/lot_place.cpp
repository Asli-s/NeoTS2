#include "sim/lot_place.hpp"

#include "formats/business.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "formats/str.hpp"
#include "sim/beach_shape.hpp"
#include "sim/lot_move_detail.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace ts2::sim {

using movedetail::Ground;

namespace {

// The bin's empty lot sizes, by index.
constexpr std::array<std::int32_t, 20> kWidths{2, 3, 4, 3, 4, 5, 3, 5, 4, 5, 2, 5, 1, 4, 3, 2, 5, 5, 5, 5};
constexpr std::array<std::int32_t, 20> kDepths{3, 3, 3, 4, 4, 3, 5, 4, 5, 5, 2, 6, 3, 2, 2, 5, 3, 4, 5, 6};
constexpr int kFirstBeachSize = 16;

// A new empty lot's flags.
constexpr std::uint32_t kEmptyLotFlags = 0x2020;
// How much of a drop past the talus slope one smoothing step moves.
constexpr float kSmoothingShare = 0.2f;
constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
constexpr std::uint32_t kLotStringsBase = 0x8000;
constexpr std::uint32_t kInstalledPacksType = 0xEBFEE342, kSignatureType = 0x45585069;
constexpr std::array<std::uint8_t, 3> kSignature{'s', 'i', 'g'};
// A lot not yet on the map stands this far past its edge.
constexpr std::uint32_t kOffMap = 100000;
constexpr std::int32_t kHighestLotId = 0x7FFF;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

TileRect ownTiles(const EmptyLotSize& size, const LotSpot& spot) {
    const bool turned = spot.facing % 2 != 0;
    return {spot.x, spot.y, spot.x + (turned ? size.depth : size.width), spot.y + (turned ? size.width : size.depth)};
}

std::vector<std::size_t> roadsIn(const Ground& ground, const TileRect& r) {
    std::vector<std::size_t> out;
    for (const auto& o : ground.objectsIn(r, movedetail::kRoad)) {
        out.push_back(o.index);
    }
    return out;
}

// Rects that overlap or touch, edges and corners included.
bool touch(const TileRect& a, const TileRect& b) { return b.x0 <= a.x1 && a.x0 <= b.x1 && b.y0 <= a.y1 && a.y0 <= b.y1; }

// The roads in each row just outside a new empty lot go flat: at the lot's elevation where the row
// touches the lot's front row, else at the height their group finds (see groupElevation).
void flattenRoadsOutside(Ground& ground, const TileRect& r, int front, float elevation) {
    const TileRect frontRow = movedetail::edgeRow(front, r);
    const TileRect around{r.x0 - 1, r.y0 - 1, r.x1 + 1, r.y1 + 1};
    const auto onMap = [&](std::int32_t x, std::int32_t y) { return x >= 0 && y >= 0 && x <= ground.width() && y <= ground.height(); };
    for (int side = 0; side < 4; ++side) {
        const TileRect row = movedetail::edgeRow(side, around);
        if (!onMap(row.x0, row.y0) || !onMap(row.x1, row.y1)) {
            continue;
        }
        const auto roads = roadsIn(ground, row);
        if (roads.empty()) {
            continue;
        }
        const bool given = touch(row, frontRow);
        float h = elevation;
        if (movedetail::groupElevation(ground, roads, h, given)) {
            movedetail::flattenRoads(ground, roads, movedetail::roundElevation(h));
        }
    }
}

void roundHeights(Ground& ground, const TileRect& r) {
    for (std::int32_t y = r.y0; y <= r.y1; ++y) {
        for (std::int32_t x = r.x0; x <= r.x1; ++x) {
            ground.setHeight(x, y, movedetail::roundElevation(ground.heightAt(x, y)));
        }
    }
}

void putFloat(std::array<std::uint8_t, 22>& bytes, float value) {
    const auto bits = std::bit_cast<std::uint32_t>(value);
    for (std::size_t i = 0; i < 4; ++i) {
        bytes[i] = static_cast<std::uint8_t>(bits >> (8 * i));
    }
}

dbpf::StoredResource* find(dbpf::PackageImage& package, const dbpf::ResourceKey& key) {
    const auto it = std::find_if(package.resources.begin(), package.resources.end(), [&](const dbpf::StoredResource& r) { return r.key == key; });
    return it == package.resources.end() ? nullptr : &*it;
}

void put(dbpf::PackageImage& package, const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
    if (dbpf::StoredResource* there = find(package, key)) {
        *there = dbpf::storeResource(key, body);
        return;
    }
    package.dataOrder.push_back(package.resources.size());
    package.resources.push_back(dbpf::storeResource(key, body));
}

// Puts `texts` first among the table's texts in `language`, replacing or adding.
void setTexts(str::Record& strings, std::uint8_t language, const std::array<std::string, 2>& texts) {
    const auto order = str::languageOrder(language);
    auto at = std::find_if(strings.entries.begin(), strings.entries.end(), [&](const str::Entry& e) { return str::languageOrder(e.language) >= order; });
    for (const std::string& text : texts) {
        if (at != strings.entries.end() && at->language == language) {
            at->value = text;
        } else {
            at = strings.entries.insert(at, {language, text, {}});
        }
        ++at;
    }
}

// The game writes a text the player gave in US English too.
void setPlayerTexts(str::Record& strings, std::uint8_t language, const std::array<std::string, 2>& texts) {
    constexpr std::uint8_t kUsEnglish = 1;
    setTexts(strings, language, texts);
    if (language != kUsEnglish) {
        setTexts(strings, kUsEnglish, texts);
    }
}

std::optional<str::Record> readTexts(dbpf::PackageImage& package, const dbpf::ResourceKey& key) {
    const dbpf::StoredResource* there = find(package, key);
    return there != nullptr ? str::readRecord(bodyOf(*there)) : std::optional<str::Record>(std::in_place);
}

bool setLotTexts(nhood::LotDescriptionRecord& lot, dbpf::PackageImage& package, std::int32_t id, const std::array<std::string, 2>& texts,
                 std::uint8_t language) {
    if (id <= 0 || id > kHighestLotId) {
        return false;
    }
    const auto number = static_cast<std::uint32_t>(id);
    const dbpf::ResourceKey stringsKey{types::kStringTable, kLocalGroup, kLotStringsBase + number, 0};
    auto strings = readTexts(package, stringsKey);
    if (!strings) {
        return false;
    }
    auto changed = lot;
    changed.own.name = texts[0];
    changed.own.description = texts[1];
    setPlayerTexts(*strings, language, texts);
    const auto description = nhood::writeLotDescriptionRecord(changed);
    const auto table = str::writeRecord(*strings);
    put(package, {nhood::kLotDescriptionType, kLocalGroup, number, 0}, description);
    put(package, stringsKey, table);
    lot = std::move(changed);
    return true;
}

} // namespace

void movedetail::smoothCorners(Ground& ground, const TileRect& r, float talusAngle, int passes, float share, bool keepNearThings) {
    const std::int32_t columns = r.x1 - r.x0 + 1, rows = r.y1 - r.y0 + 1;
    if (columns <= 0 || rows <= 0) {
        return;
    }
    std::vector<bool> locked(static_cast<std::size_t>(columns) * static_cast<std::size_t>(rows));
    const auto clampX = [&](std::int32_t x) { return std::clamp(x, 0, std::max(ground.width() - 1, 0)); };
    const auto clampY = [&](std::int32_t y) { return std::clamp(y, 0, std::max(ground.height() - 1, 0)); };
    for (std::int32_t y = r.y0; keepNearThings && y <= r.y1; ++y) {
        for (std::int32_t x = r.x0; x <= r.x1; ++x) {
            const TileRect near{clampX(x - 1), clampY(y - 1), clampX(x + 1), clampY(y + 1)};
            const bool held = ground.anyObjectIn(near, movedetail::kFlora | movedetail::kRoad | movedetail::kBridge | movedetail::kDecoration) ||
                              ground.lotAt(near) != 0;
            locked[static_cast<std::size_t>(y - r.y0) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(x - r.x0)] = held;
        }
    }
    // The talus slope between neighbouring corners, in height units, longer on a diagonal.
    constexpr float kPi = 3.14f, kPerDegree = 1.0f / 180.0f, kTileLength = 10.0f, kDiagonal = 1.414f;
    const auto slope = static_cast<float>(std::tan(static_cast<double>(talusAngle) * static_cast<double>(kPi) * static_cast<double>(kPerDegree)) *
                                          static_cast<double>(kTileLength));
    const float diagonalSlope = slope * kDiagonal;
    constexpr std::array<std::int32_t, 8> kDx{1, 1, 0, -1, -1, -1, 0, 1};
    constexpr std::array<std::int32_t, 8> kDy{0, -1, -1, -1, 0, 1, 1, 1};
    for (int pass = 0; pass < passes; ++pass) {
        for (std::int32_t y = r.y0; y <= r.y1; ++y) {
            for (std::int32_t x = r.x0; x <= r.x1; ++x) {
                float h = ground.heightAt(x, y);
                const bool heldHere = locked[static_cast<std::size_t>(y - r.y0) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(x - r.x0)];
                for (std::size_t n = 0; n < 8; ++n) {
                    const std::int32_t nx = x + kDx[n], ny = y + kDy[n];
                    if (nx < r.x0 || ny < r.y0 || nx > r.x1 || ny > r.y1) {
                        continue;
                    }
                    const float hn = ground.heightAt(nx, ny);
                    const float talus = n % 2 != 0 ? diagonalSlope : slope;
                    const double drop = static_cast<double>(h) - static_cast<double>(hn) - static_cast<double>(talus);
                    if (!(drop > 0.0)) {
                        continue;
                    }
                    const auto excess = static_cast<float>(drop * static_cast<double>(share));
                    if (!heldHere) {
                        h -= excess;
                        ground.setHeight(x, y, h);
                    }
                    if (!locked[static_cast<std::size_t>(ny - r.y0) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(nx - r.x0)]) {
                        ground.setHeight(nx, ny, excess + hn);
                    }
                }
            }
        }
    }
}

std::optional<EmptyLotSize> emptyLotSize(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= kWidths.size()) {
        return std::nullopt;
    }
    return EmptyLotSize{kWidths[static_cast<std::size_t>(index)], kDepths[static_cast<std::size_t>(index)], index >= kFirstBeachSize};
}

TileRect emptyLotRect(const EmptyLotSize& size, const LotSpot& spot) {
    TileRect r = ownTiles(size, spot);
    switch (spot.facing % 4) {
    case 0: --r.x0; break;
    case 1: ++r.y1; break;
    case 2: ++r.x1; break;
    default: --r.y0; break;
    }
    return r;
}

SpotCheck checkEmptyLotSpot(const MoveHood& hood, const EmptyLotSize& size, const LotSpot& spot, const CatalogRules& catalog, float maxSlope) {
    SpotCheck out;
    MoveHood copy = hood;
    Ground ground(copy);
    const TileRect r = emptyLotRect(size, spot);
    std::array<bool, 4> sides{};
    if (!movedetail::spotFits(ground, 0, r, size.beach, catalog, maxSlope, sides)) {
        return out;
    }
    std::array<float, 4> elevations{};
    if (!movedetail::roadElevations(ground, r, sides, elevations, false)) {
        return out;
    }
    if (ground.anyObjectIn(ownTiles(size, spot), movedetail::kRoad)) {
        return out;
    }
    if (size.beach && !movedetail::beachFits(ground, r, sides, elevations, std::nullopt)) {
        return out;
    }
    out.ok = true;
    out.roadSides = sides;
    return out;
}

bool placeEmptyLot(MoveHood& hood, std::int32_t id, const EmptyLotSize& size, const LotSpot& spot, const std::string& name, std::uint8_t type,
                   const CatalogRules& catalog, const LotSmoothing& smoothing) {
    Ground ground(hood);
    const TileRect r = emptyLotRect(size, spot);
    // The road sides as the last check found them, before anything changes.
    std::array<bool, 4> sides{};
    if (!movedetail::spotFits(ground, 0, r, size.beach, catalog, std::numeric_limits<float>::max(), sides)) {
        return false;
    }
    const auto first = std::find(sides.begin(), sides.end(), true);
    if (first == sides.end()) {
        return false;
    }
    const int front = static_cast<int>(first - sides.begin());
    movedetail::clearPlants(ground, r, catalog);
    std::array<float, 4> elevations{};
    movedetail::roadElevations(ground, r, sides, elevations, true);
    const float elevation = elevations[static_cast<std::size_t>(front)];
    flattenRoadsOutside(ground, r, front, elevation);
    if (size.beach) {
        movedetail::shapeBeachUnder(ground, r, front);
    }
    movedetail::gradeRoadsAround(ground, r);
    movedetail::smoothCorners(ground, r, smoothing.talusAngle, smoothing.passes, kSmoothingShare, true);
    roundHeights(ground, r);

    nhood::LotDescriptionRecord d;
    d.own.width = static_cast<std::uint32_t>(r.x1 - r.x0);
    d.own.depth = static_cast<std::uint32_t>(r.y1 - r.y0);
    d.own.type = type;
    for (std::size_t side = 0; side < 4; ++side) {
        d.own.roadSides |= static_cast<std::uint8_t>(sides[side] ? 1u << side : 0u);
    }
    d.own.ownFacing = static_cast<std::uint8_t>(front);
    d.own.flags = kEmptyLotFlags | (size.beach ? kBeachLotFlag : 0);
    d.own.name = name;
    // The lot info keeps the elevation too, in the first of its last bytes.
    putFloat(d.own.rest, elevation);
    d.x = static_cast<std::uint32_t>(r.x0);
    d.y = static_cast<std::uint32_t>(r.y0);
    d.elevation = std::bit_cast<std::uint32_t>(elevation);
    d.id = id;
    d.facing = static_cast<std::uint8_t>(front);
    hood.lots[id] = std::move(d);
    hood.newLots.insert(id);
    ground.refitChanged();
    ground.dropRemoved();
    return true;
}

void addCatalogLot(MoveHood& hood, std::int32_t id, const nhood::LotInfoRecord& info) {
    nhood::LotDescriptionRecord d;
    d.own = info;
    d.id = id;
    d.x = kOffMap;
    d.y = kOffMap;
    hood.lots[id] = std::move(d);
    hood.newLots.insert(id);
}

std::optional<std::int32_t> newLotId(std::int32_t& next, const std::function<bool(std::int32_t)>& lotFileExists) {
    for (std::int32_t id = std::max(next, 1); id <= kHighestLotId; ++id) {
        if (!lotFileExists(id)) {
            next = id + 1;
            return id;
        }
    }
    return std::nullopt;
}

std::vector<std::uint8_t> emptyLotPackage() {
    std::vector<std::uint8_t> file(96, 0);
    const auto put32 = [&](std::size_t at, std::uint32_t value) {
        for (std::size_t i = 0; i < 4; ++i) {
            file[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
        }
    };
    put32(0x00, 0x46504244);  // DBPF
    put32(0x04, 1);
    put32(0x08, 2);
    put32(0x20, 7);  // index version 7.1
    put32(0x3C, 1);
    return file;
}

void putInstalledPacks(dbpf::PackageImage& lot, std::span<const std::uint8_t> installedPacks) {
    put(lot, {kInstalledPacksType, kLocalGroup, 1, 0}, installedPacks);
}

dbpf::PackageImage catalogLotPackage(dbpf::PackageImage catalog, std::span<const std::uint8_t> installedPacks) {
    putInstalledPacks(catalog, installedPacks);
    put(catalog, {kSignatureType, kLocalGroup, 1, 0}, kSignature);
    // The game writes 0x00010000 in the header's word at 0x40 of a lot it saves.
    constexpr std::uint32_t kWord40 = 0x00010000;
    for (std::size_t i = 0; i < 4; ++i) {
        catalog.header[0x40 + i] = static_cast<std::uint8_t>(kWord40 >> (8 * i));
    }
    return catalog;
}

bool lotNameTaken(const MoveHood& hood, const std::string& name, std::int32_t except) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    return std::any_of(hood.lots.begin(), hood.lots.end(), [&](const auto& entry) {
        const std::string& other = entry.second.own.name;
        return entry.first != except && std::equal(other.begin(), other.end(), name.begin(), name.end(), [&](char a, char b) { return lower(a) == lower(b); });
    });
}

bool renameLot(MoveHood& hood, dbpf::PackageImage& package, std::int32_t id, const std::string& name, std::uint8_t language) {
    const auto lot = hood.lots.find(id);
    return lot != hood.lots.end() && setLotTexts(lot->second, package, id, {name, lot->second.own.description}, language);
}

bool describeLot(MoveHood& hood, dbpf::PackageImage& package, std::int32_t id, const std::string& description, std::uint8_t language) {
    const auto lot = hood.lots.find(id);
    return lot != hood.lots.end() && setLotTexts(lot->second, package, id, {lot->second.own.name, description}, language);
}

bool setHouseholdBio(dbpf::PackageImage& package, std::uint32_t family, const std::string& bio, std::uint8_t language) {
    constexpr std::uint32_t kHighestFamilyId = 0x7FFF;
    if (family == 0 || family > kHighestFamilyId) {
        return false;
    }
    const dbpf::ResourceKey key{types::kStringTable, kLocalGroup, family, 0};
    auto strings = readTexts(package, key);
    if (!strings) {
        return false;
    }
    str::StringTable shown;
    shown.entries = strings->entries;
    const auto texts = shown.inLanguage(language);
    setPlayerTexts(*strings, language, {texts.empty() || texts[0] == nullptr ? std::string() : texts[0]->value, bio});
    put(package, key, str::writeRecord(*strings));
    return true;
}

bool setNeighborhoodTexts(dbpf::PackageImage& package, const std::array<std::string, 2>& texts, std::uint8_t language) {
    const dbpf::ResourceKey key{types::kCatalogString, kLocalGroup, 1, 0};
    auto strings = readTexts(package, key);
    if (!strings) {
        return false;
    }
    setPlayerTexts(*strings, language, texts);
    put(package, key, str::writeRecord(*strings));
    return true;
}

int giveAspirations(dbpf::PackageImage& package, const std::map<std::uint32_t, std::int16_t>& aspirations) {
    constexpr std::size_t kAspiration = 0x2E;
    // A Sim is the neighbor of its GUID with the highest id.
    std::map<std::uint32_t, std::pair<dbpf::StoredResource*, sdsc::Record>> sims;
    for (dbpf::StoredResource& resource : package.resources) {
        if (resource.key.type != sdsc::kType) {
            continue;
        }
        auto record = sdsc::readUpgradedRecord(bodyOf(resource));
        if (!record || !aspirations.contains(record->guid)) {
            continue;
        }
        const auto known = sims.find(record->guid);
        if (known == sims.end() || known->second.second.neighborId < record->neighborId) {
            const std::uint32_t guid = record->guid;
            sims.insert_or_assign(guid, std::pair{&resource, std::move(*record)});
        }
    }
    for (auto& [guid, sim] : sims) {
        auto& [resource, record] = sim;
        record.personData[kAspiration] = aspirations.at(guid);
        *resource = dbpf::storeResource(resource->key, sdsc::writeRecord(record));
    }
    return static_cast<int>(sims.size());
}

std::string prepareLotForPack(const MoveHood& hood, const dbpf::PackageImage& hoodPackage, std::int32_t id, std::uint8_t language, dbpf::PackageImage& lot) {
    const auto description = hood.lots.find(id);
    if (description == hood.lots.end() || id > kHighestLotId) {
        return "it is not in the neighborhood";
    }
    // Flag 0x20 marks a lot changed since the neighborhood was loaded. Loading clears it, so the
    // game's pack never has it.
    constexpr std::uint32_t kChangedMark = 0x20;
    auto own = description->second.own;
    own.flags &= ~kChangedMark;
    put(lot, {nhood::kLotInfoType, kLocalGroup, 0, 0}, nhood::writeLotInfo(own));

    const dbpf::ResourceKey textsKey{types::kStringTable, kLocalGroup, 0xA46, 0};
    str::Record texts;
    if (const dbpf::StoredResource* there = find(lot, textsKey)) {
        auto read = str::readRecord(bodyOf(*there));
        if (!read) {
            return "its name table can't be read";
        }
        texts = std::move(*read);
    }
    setTexts(texts, language, {description->second.own.name, description->second.own.description});
    put(lot, textsKey, str::writeRecord(texts));

    for (const auto& r : hoodPackage.resources) {
        if (r.key.type != ngbh::kType) {
            continue;
        }
        const auto body = bodyOf(r);
        auto record = ngbh::readRecord(body);
        if (!record) {
            record = ngbh::readOlderRecord(body);
        }
        if (!record) {
            return "the neighborhood's inventories can't be read";
        }
        for (const auto& [owner, inventory] : record->lots) {
            if (owner == id) {
                put(lot, {ngbh::kPackedLotInventoryType, kLocalGroup, 1, 0}, ngbh::writePackedLotInventory(inventory));
            }
        }
    }
    return {};
}

std::string writeNewLots(const MoveHood& hood, dbpf::PackageImage& package) {
    if (hood.newLots.empty()) {
        return {};
    }
    dbpf::StoredResource* record = nullptr;
    for (auto& r : package.resources) {
        if (r.key.type == ngbh::kType) {
            record = &r;
        }
    }
    if (record == nullptr) {
        return "the neighborhood's package has no neighborhood record";
    }
    std::optional<ngbh::Record> read = ngbh::readRecord(bodyOf(*record));
    if (!read) {
        return "the neighborhood record is of a version the game has not saved yet (a neighborhood as shipped), which NeoTS2 can't write";
    }
    for (const std::int32_t id : hood.newLots) {
        const auto lot = hood.lots.find(id);
        if (lot == hood.lots.end() || id <= 0 || id > kHighestLotId) {
            return "a new lot is missing or has an id the neighborhood can't keep";
        }
        if (std::none_of(read->lots.begin(), read->lots.end(), [&](const auto& e) { return e.first == id; })) {
            ngbh::Inventory empty;
            empty.version = ngbh::kInventoryVersion;
            read->lots.emplace_back(static_cast<std::int16_t>(id), std::move(empty));
        }
    }
    const dbpf::ResourceKey recordKey = record->key;
    *record = dbpf::storeResource(recordKey, ngbh::writeRecord(*read));
    // A business of an old lot with the same id doesn't come with the new one.
    dbpf::removeResources(package, [&](const dbpf::ResourceKey& key) {
        return key.type == business::kType && hood.newLots.contains(static_cast<std::int32_t>(key.instance));
    });
    for (const std::int32_t id : hood.newLots) {
        const auto& d = hood.lots.at(id);
        put(package, {nhood::kLotDescriptionType, kLocalGroup, static_cast<std::uint32_t>(id), 0}, nhood::writeLotDescriptionRecord(d));
        str::Record strings;
        strings.entries.push_back({1, d.own.name, {}});
        strings.entries.push_back({1, d.own.description, {}});
        put(package, {types::kStringTable, kLocalGroup, kLotStringsBase + static_cast<std::uint32_t>(id), 0}, str::writeRecord(strings));
    }
    return {};
}

} // namespace ts2::sim
