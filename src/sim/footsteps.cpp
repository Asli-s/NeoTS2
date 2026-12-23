#include "sim/footsteps.hpp"

#include "formats/objd.hpp"
#include "sim/code_source.hpp"
#include "sim/snow_depth.hpp"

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

enum class Gait { None, Walk, Run };

// How a Sim moves by the sound event of its step.
Gait gaitOf(std::string_view sound) {
    if (sound == "foot_step" || sound == "foot_shuffle") {
        return Gait::Walk;
    }
    for (const std::string_view part : {"foot_stomp", "foot_slide", "foot_drag", "foot_creak", "foot_crawl", "foot_turn"}) {
        if (sound.find(part) != std::string_view::npos) {
            return Gait::Walk;
        }
    }
    return sound.find("foot_run") != std::string_view::npos ? Gait::Run : Gait::None;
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

std::optional<StepEffect> stepEffect(const World& world, const SimObject& walker, std::string_view sound, bool rightFoot) {
    constexpr std::int32_t kSnow = 1, kRain = 2, kMuch = 2;
    constexpr std::size_t kHiddenFlags = 0x22, kAge = 0x3A, kSpecies = 0xBA;
    constexpr std::int16_t kHidden = 0x5, kLargeDog = 1, kSmallDog = 2;
    constexpr std::int16_t kLastBabyAge = 1, kLastToddlerAge = 2, kLastChildAge = 15, kLastYoungAge = 18, kLastAdultAge = 50;
    const Gait gait = walker.isPerson() ? gaitOf(sound) : Gait::None;
    const auto& now = world.weather().values;
    const std::int32_t lies = now[weather::Weather::kAccumulationType];
    if (gait == Gait::None || (walker.data[kHiddenFlags] & kHidden) != 0 || now[weather::Weather::kAccumulationLevel] < kMuch) {
        return std::nullopt;
    }
    const std::int16_t age = walker.personData[kAge], species = walker.personData[kSpecies];
    const bool dog = species == kLargeDog || species == kSmallDog;
    if (species != 0 && !(dog && age > kLastYoungAge && lies == kSnow)) {
        return std::nullopt;
    }
    // A position's x and y run along the grid's y and x.
    const float x = tiles(walker.y), y = tiles(walker.x);
    if (!(lies == kSnow && walker.level == 1 && snowDepth(world, x, y) == kMuch) && !(lies == kRain && world.outside().open(walker.level - 1, x, y).value_or(false))) {
        return std::nullopt;
    }
    const std::string weather = lies == kSnow ? "snow" : "rain";
    if (dog) {
        return StepEffect{"ep5_route" + weather + (species == kLargeDog ? "largedog" : "smalldog"), "neck0"};
    }
    const char* who = age > kLastAdultAge     ? "elder"
                      : age > kLastYoungAge   ? "adult"
                      : age > kLastChildAge   ? "teen"
                      : age > kLastToddlerAge ? "child"
                      : age > kLastBabyAge    ? "toddler"
                                              : "baby";
    const bool toddler = age > kLastBabyAge && age <= kLastToddlerAge;
    return StepEffect{(gait == Gait::Run ? "ep5_run" : "ep5_walk") + weather + who + (rightFoot ? "right" : "left"),
                      toddler ? "neck" : rightFoot ? "r_foot" : "l_foot"};
}

} // namespace ts2::sim
