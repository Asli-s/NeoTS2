#include "formats/city_file.hpp"

#include "formats/binary_reader.hpp"
#include "formats/dbpf.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace ts2::city {

namespace {

constexpr std::uint32_t kRegionViewType = 0x8A91E7E3;
constexpr std::uint32_t kGroundType = 0xA9DD6FF4;
constexpr std::uint32_t kGroundGroup = 0xE98F9525;
constexpr std::uint32_t kRoadsType = 0xC9C05C6E;
constexpr std::uint32_t kPrebuiltType = 0x49CC1BCD;
constexpr std::uint32_t kBridgesType = 0x8A4BD52B;
constexpr std::uint32_t kTreesType = 0xA9C05C85;
constexpr std::uint32_t kRecordsGroup = 0x299B2D1B;
constexpr std::uint32_t kTextProperty = 0xA9BEE9AC;

// A city's 16 m tile is 16 units there and 20, two tiles, in a neighborhood.
constexpr float kScale = 1.25f;

// Roads lie this far above the ground.
constexpr float kRoadLift = 0.4f;

// A record starts with its size, which counts these 12 bytes (size, checksum, memory address).
constexpr std::size_t kRecordHeader = 12;

float finite(float value) {
    if (!std::isfinite(value)) {
        throw std::runtime_error("city file: a value that is no number");
    }
    return value;
}

// A length of the city's in the neighborhood's scale. Far outside any map, later sums would lose their meaning.
float onMap(float value) {
    constexpr float kFarthest = 1e6f;
    const float scaled = finite(value * kScale);
    if (std::abs(scaled) > kFarthest) {
        throw std::runtime_error("city file: a place far off the map");
    }
    return scaled;
}

void require(bool fits) {
    if (!fits) {
        throw std::runtime_error("city file: a record of another version");
    }
}

// City positions have y up.
std::array<float, 3> position(BinaryReader& in) {
    const float x = onMap(in.f32()), z = onMap(in.f32()), y = onMap(in.f32());
    return {x, y, z};
}

std::array<float, 3> roadPosition(BinaryReader& in) {
    auto at = position(in);
    at[2] += kRoadLift;
    return at;
}

// What every placed thing of a city starts with: flags and a list of named values, all unused here.
void skipOccupant(BinaryReader& in) {
    require(in.u16() == 4);
    in.skip(12);
    require(in.u16() == 2);
    require(in.u16() == 2);
    const std::uint32_t count = in.u32();
    for (std::uint32_t i = 0; i < count; ++i) {
        in.skip(8);
        if (in.u32() == kTextProperty) {
            if (in.u32() != 0) {
                in.skip(4);
            }
            continue;
        }
        constexpr std::uint32_t kUnsigned = 3, kFloat = 9;
        const std::uint32_t type = in.u32();
        require(type == kUnsigned || type == kFloat);
        in.skip(4);
    }
    in.skip(12);
}

RoadTile roadTile(BinaryReader& in) {
    const std::uint16_t version = in.u16();
    require(version >= 4 && version <= 8);
    skipOccupant(in);
    constexpr std::size_t kMatrix = 9 * 4, kPosition = 3 * 4;
    if (version < 5) {
        in.skip(kMatrix + kPosition + 4 + 4);
    } else {
        const std::uint8_t has = in.u8();
        in.skip((has & 4 ? kMatrix : 0) + (has & 1 ? kPosition : 0) + (has & 2 ? 4 : 0));
    }
    RoadTile tile;
    for (auto& corner : tile.corners) {
        const auto at = roadPosition(in);
        const float u = finite(in.f32()), v = finite(in.f32());
        in.skip(4);
        corner = {at[0], at[1], at[2], u, v};
    }
    tile.piece = in.u32();
    in.skip(1);
    tile.value = in.u32();
    tile.rotation = in.u8();
    require(in.u16() == 2);
    in.skip(1);
    const std::uint8_t more = in.u8();
    tile.sides = in.u32();
    for (std::uint8_t i = 0; i < more; ++i) {
        in.skip(1);
        tile.sides |= in.u32();
    }
    constexpr std::size_t kPart = 4 + 3 * 24;
    in.skip(in.u32Count(kPart) * kPart);
    in.skip(24 + 5 * 4 + 8);
    return tile;
}

BridgeTile prebuiltTile(BinaryReader& in) {
    const std::uint16_t version = in.u16();
    require(version >= 3 && version <= 4);
    BridgeTile tile;
    tile.road = roadTile(in);
    tile.start = position(in);
    if (version < 4) {
        in.skip(24);
    }
    in.skip(5);
    if (in.u32() != 0) {
        in.skip(4 * 4);
    }
    return tile;
}

BridgeTile bridgeTile(BinaryReader& in) {
    require(in.u16() == 2);
    BridgeTile tile = prebuiltTile(in);
    in.skip(in.u8() * std::size_t{12});
    return tile;
}

TreeGroup treeGroup(BinaryReader& in) {
    require(in.u16() == 3);
    skipOccupant(in);
    TreeGroup group;
    group.kind = in.u32();
    group.position = position(in);
    in.skip(8 + 1 + 5);
    return group;
}

// Reads the records that lie one after the other in a resource. One that can't be read is left out
// and the next is found by its size.
template <typename T>
std::vector<T> records(std::span<const std::uint8_t> body, T (*read)(BinaryReader&)) {
    // Far more than a small city holds. A broken file's others are left out.
    constexpr std::size_t kMostRecords = 1u << 17;
    std::vector<T> out;
    while (body.size() >= kRecordHeader && out.size() < kMostRecords) {
        const std::uint32_t size = BinaryReader(body).u32();
        if (size < kRecordHeader || size > body.size()) {
            break;
        }
        try {
            BinaryReader in(body.subspan(kRecordHeader, size - kRecordHeader));
            out.push_back(read(in));
        } catch (const std::runtime_error&) {
        }
        body = body.subspan(size);
    }
    return out;
}

std::vector<std::uint8_t> resource(dbpf::Package& package, std::uint32_t type, std::uint32_t group, std::uint32_t instance) {
    const dbpf::ResourceKey key{type, group, instance, 0};
    const auto& entries = package.entries();
    const auto found = std::find_if(entries.begin(), entries.end(), [&](const dbpf::IndexEntry& e) { return e.key == key; });
    return found == entries.end() ? std::vector<std::uint8_t>{} : package.read(*found);
}

// Throws when the package has no region view.
std::pair<std::uint32_t, std::uint32_t> cornersOf(dbpf::Package& package) {
    const auto body = resource(package, kRegionViewType, kGroundGroup, 3);
    BinaryReader in(body);
    in.skip(2);
    const std::uint32_t columns = in.u32();
    return {columns, in.u32()};
}

bool small(std::pair<std::uint32_t, std::uint32_t> corners) {
    return corners == std::pair{kSmallCityCorners, kSmallCityCorners};
}

} // namespace

std::vector<RoadTile> readRoadTiles(std::span<const std::uint8_t> body) {
    return records<RoadTile>(body, roadTile);
}

std::vector<BridgeTile> readBridgeTiles(std::span<const std::uint8_t> body) {
    return records<BridgeTile>(body, prebuiltTile);
}

std::vector<TreeGroup> readTreeGroups(std::span<const std::uint8_t> body) {
    return records<TreeGroup>(body, treeGroup);
}

std::optional<Problem> checkCity(std::span<const std::uint8_t> file) {
    try {
        dbpf::Package package(file);
        return small(cornersOf(package)) ? std::nullopt : std::optional(Problem::NotSmall);
    } catch (const std::exception&) {
        return Problem::Unreadable;
    }
}

std::variant<City, Problem> readCity(std::span<const std::uint8_t> file) {
    try {
        dbpf::Package package(file);
        const auto corners = cornersOf(package);
        if (!small(corners)) {
            return Problem::NotSmall;
        }
        City city;
        city.columns = corners.first;
        city.rows = corners.second;
        const auto ground = resource(package, kGroundType, kGroundGroup, 1);
        BinaryReader in(ground);
        in.skip(2);
        city.heights.reserve(std::size_t{city.columns} * city.rows);
        for (std::size_t i = 0; i < std::size_t{city.columns} * city.rows; ++i) {
            city.heights.push_back(onMap(in.f32()));
        }
        city.roads = readRoadTiles(resource(package, kRoadsType, kRecordsGroup, 0));
        city.bridges = readBridgeTiles(resource(package, kPrebuiltType, kRecordsGroup, 0));
        for (auto& tile : records<BridgeTile>(resource(package, kBridgesType, kRecordsGroup, 0), bridgeTile)) {
            city.bridges.push_back(std::move(tile));
        }
        city.trees = readTreeGroups(resource(package, kTreesType, kRecordsGroup, 0));
        return city;
    } catch (const std::exception&) {
        return Problem::Unreadable;
    }
}

} // namespace ts2::city
