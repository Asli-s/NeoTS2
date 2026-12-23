#include "sim/footsteps.hpp"

#include "formats/objd.hpp"
#include "sim/code_source.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace ts2::sim {

namespace {

float tiles(std::int32_t position) {
    return static_cast<float>(position) / 65536.0f;
}

// The surface an object on the walker's tile gives, or nothing. A rug is told by its object data 0x3B,
// and any other object counts only with bit 1 of object data 0x62.
std::optional<std::string> objectSurface(CodeSource& code, const SimObject& object) {
    constexpr std::uint16_t kRugType = 0x13, kSoundInfo = 0x94;
    constexpr std::size_t kCategory = 0x3B, kFlags = 0x62;
    constexpr std::int16_t kHardRug = 0x68, kSmoothRug = 0x6D, kGivesSurface = 0x01;
    if (object.definition.field(objd::field::kType) == kRugType) {
        switch (object.data[kCategory]) {
        case kHardRug: return "cment";
        case kSmoothRug: return "lino";
        default: return "cpet";
        }
    }
    if ((object.data[kFlags] & kGivesSurface) == 0) {
        return std::nullopt;
    }
    auto name = code.dataName(object.group, kSoundInfo, 0);
    return name && !name->empty() ? name : std::nullopt;
}

} // namespace

bool snowUnder(const World& world, const SimObject& object) {
    constexpr std::int32_t kSnow = 1;
    const auto& now = world.weather().values;
    // A position's x and y run along the grid's y and x.
    return now[weather::Weather::kAccumulationType] == kSnow && now[weather::Weather::kAccumulationLevel] != 0 &&
           world.outside().open(object.level - 1, tiles(object.y), tiles(object.x)).value_or(false);
}

std::string footstepSurface(const World& world, CodeSource& code, const SimObject& walker, const SteppedFloors& floors,
                            const SteppedGround& ground) {
    if (snowUnder(world, walker)) {
        return "snow";
    }
    if (walker.tile) {
        std::optional<std::string> found;
        world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
            const bool here = !o.isPerson() && o.tile && o.tile->x == walker.tile->x && o.tile->y == walker.tile->y && o.tile->level == walker.tile->level;
            if (here) {
                found = objectSurface(code, o);
            }
            return found.has_value();
        });
        if (found) {
            return *found;
        }
    }
    const float x = tiles(walker.y), y = tiles(walker.x);
    if (floors && world.floorPattern() && x >= 0 && y >= 0) {
        const auto pattern = world.floorPattern()(walker.level - 1, static_cast<int>(x), static_cast<int>(y),
                                                  World::pointQuarter(x - std::floor(x), y - std::floor(y)));
        if (pattern && *pattern != 0) {
            SteppedFloor floor = floors(*pattern);
            if (!floor.surface.empty()) {
                return std::move(floor.surface);
            }
            if (floor.name.starts_with("road_")) {
                return "cment";
            }
        }
    }
    return (ground ? ground(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y))) : std::nullopt).value_or("grass");
}

std::optional<std::string> footstepShoe(const World& world, const SimObject& walker, std::uint32_t shoe) {
    constexpr std::array<const char*, 9> kShoes{"bare", "leath", "heel", "rub", "sand", "slip", "metal", "robot", "paw"};
    constexpr std::uint32_t kBare = 1, kPaw = 9;
    constexpr std::size_t kSpecies = 0xBA;
    if (snowUnder(world, walker)) {
        return std::nullopt;
    }
    if (shoe == 0) {
        shoe = walker.personData[kSpecies] != 0 ? kPaw : kBare;
    }
    return shoe <= kShoes.size() ? std::optional<std::string>(kShoes[shoe - 1]) : std::nullopt;
}

} // namespace ts2::sim
