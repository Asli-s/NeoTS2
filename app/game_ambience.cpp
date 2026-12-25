// The sounds of the lot itself: what lies where on it, and the time, weather and view they follow.
#include "game.hpp"

#include "content/lighting_state.hpp"
#include "sim/clock.hpp"
#include "sim/code_source.hpp"
#include "sim/ground_click.hpp"
#include "sim/rooms.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

namespace {

using ts2::audio::AmbienceConditions;
using ts2::audio::AmbienceSquares;
using ts2::audio::Vec3;

// Whether objects of this group are plants birds sing in, by their sound strings (STR# 0x94), else by those
// of their semi-global.
bool isFlora(ts2::sim::CodeSource& code, std::uint32_t group) {
    constexpr std::uint16_t kSoundInfo = 0x94;
    constexpr std::size_t kAmbienceWords = 3;
    auto words = code.dataName(group, kSoundInfo, kAmbienceWords);
    if (!words || words->empty()) {
        words = code.dataName(code.semiGlobalGroup(group), kSoundInfo, kAmbienceWords);
    }
    return words && *words == "flora";
}

// Whether a pond covers any corner of the tile. x and y run along an object's.
bool underPond(const ts2::sim::World& world, int x, int y) {
    if (!world.waterHeight() || !world.terrainHeight()) {
        return false;
    }
    for (const auto& [dx, dy] : {std::pair{0, 0}, std::pair{1, 0}, std::pair{0, 1}, std::pair{1, 1}}) {
        const auto water = world.waterHeight()(y + dy, x + dx), ground = world.terrainHeight()(y + dy, x + dx);
        if (water && ground && std::isfinite(*water) && *ground < *water) {
            return true;
        }
    }
    return false;
}

AmbienceConditions::Falling falling(std::int32_t kind) {
    using Falling = AmbienceConditions::Falling;
    return kind == 1 ? Falling::Snow : kind == 2 ? Falling::Rain : kind == 3 ? Falling::Hail : Falling::Nothing;
}

// 0 at the first, farthest zoom level to 1 at the last.
float zoomShare(const ts2::camera::Config* camera, float distance) {
    if (camera == nullptr || camera->levels.size() < 2) {
        return 0;
    }
    const float far = camera->levels.front().distance, near = camera->levels.back().distance;
    return far > near ? std::clamp((far - distance) / (far - near), 0.0f, 1.0f) : 0.0f;
}

// The plants, the sea and the dry ground of a neighborhood. None for a flat one or one all under water.
std::shared_ptr<const AmbienceSquares> neighborhoodSquares(const ts2::scene::NeighborhoodSceneStats& hood) {
    constexpr float kTile = 10;
    const std::size_t columns = std::size_t{hood.width} + 1;
    if (hood.cornerHeights.empty()) {
        return nullptr;
    }
    const auto [lowest, highest] = std::ranges::minmax(hood.cornerHeights);
    if (highest <= lowest || highest <= hood.seaLevel) {
        return nullptr;
    }
    std::vector<AmbienceSquares::Marked> marks;
    for (const auto& plant : hood.plantPlaces) {
        if (plant[2] > hood.seaLevel) {
            marks.push_back({ts2::audio::kFloraMark, plant});
        }
    }
    for (std::size_t y = 0; y < hood.height; ++y) {
        for (std::size_t x = 0; x < hood.width; ++x) {
            // A tile is as high as its first corner.
            const float height = hood.cornerHeights[y * columns + x];
            const float midX = (static_cast<float>(x) + 0.5f) * kTile, midY = (static_cast<float>(y) + 0.5f) * kTile;
            if (height > hood.seaLevel) {
                marks.push_back({ts2::audio::kGroundMark, {midX, midY, height}});
            } else if (height < hood.seaLevel) {
                marks.push_back({ts2::audio::kWaterMark, {midX, midY, hood.seaLevel}});
            }
        }
    }
    const Vec3 low{0, 0, hood.seaLevel};
    const Vec3 high{static_cast<float>(hood.width) * kTile, static_cast<float>(hood.height) * kTile, highest};
    return std::make_shared<const AmbienceSquares>(low, high, AmbienceSquares::kNeighborhoodSize, marks, [](const Vec3& at) { return at; });
}

void takeWeather(AmbienceConditions& now, const ts2::weather::Weather& weather, std::uint32_t installedPacks, int neighborhoodType) {
    using Weather = ts2::weather::Weather;
    constexpr std::uint32_t kSeasonsPack = 0x80;
    constexpr int kTropics = 7;
    now.season = ts2::content::lightingConditions(weather, (installedPacks & kSeasonsPack) != 0, neighborhoodType).season;
    now.falling = falling(weather.values[Weather::kPrecipitationType]);
    now.strength = weather.values[Weather::kPrecipitationIntensity];
    now.pondFrozen = weather.values[Weather::kPondFrozenState] == 1;
    now.tropical = neighborhoodType == kTropics;
}

void takeView(ts2::audio::AmbienceScene& scene, const ts2::render::Camera& camera) {
    scene.target = {camera.target[0], camera.target[1], camera.target[2]};
    scene.eye = {camera.eye[0], camera.eye[1], camera.eye[2]};
    const auto forward = ts2::render::normalize(ts2::render::sub(camera.target, camera.eye));
    scene.forward = {forward[0], forward[1], forward[2]};
}

} // namespace

std::shared_ptr<const AmbienceSquares> Game::ambienceSquares() const {
    using Marked = AmbienceSquares::Marked;
    constexpr float kStoreyHeight = 3;
    auto& simulation = lotLife_->simulation();
    const ts2::sim::World& world = simulation.world();
    const auto& bounds = world.tileBounds();
    if (!bounds || !lot_.floorHeight) {
        return nullptr;
    }
    // The game tells indoors by this region layer, where a fenced garden is outdoors.
    ts2::sim::RoomMap indoors;
    if (lotContent_) {
        if (const auto graph = lotContent_->layerGraphs.find(ts2::content::kLayerGraphInstances[0]); graph != lotContent_->layerGraphs.end()) {
            indoors = ts2::sim::RoomMap(graph->second);
        }
    }
    std::vector<Marked> marks;
    float lowest = std::numeric_limits<float>::max(), highest = std::numeric_limits<float>::lowest();
    // An object's x runs along the lot's y.
    for (int level = bounds->minLevel; level <= bounds->maxLevel; ++level) {
        for (int x = bounds->minY; x <= bounds->maxY; ++x) {
            for (int y = bounds->minX; y <= bounds->maxX; ++y) {
                const float midX = static_cast<float>(x) + 0.5f, midY = static_cast<float>(y) + 0.5f;
                const float floor = lot_.floorHeight(level + 1, midX, midY);
                lowest = std::min(lowest, floor);
                highest = std::max(highest, floor);
                if (indoors.roomAtPosition(level, midX, midY) > 0) {
                    marks.push_back({ts2::audio::kInsideMark, {midX, midY, floor}});
                }
                if (level != 0) {
                    continue;
                }
                if (underPond(world, x, y)) {
                    marks.push_back({ts2::audio::kWaterMark, {midX, midY, world.waterHeight()(y, x).value_or(floor)}});
                }
                constexpr int kSurf = 1;
                if (ts2::sim::isBeachPoint(world, midX, midY, kSurf)) {
                    marks.push_back({ts2::audio::kBeachMark, {midX, midY, 0}});
                }
            }
        }
    }
    std::map<std::uint32_t, bool> flora;  // by object group
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const ts2::sim::SimObject& object) {
        if (object.isPerson() || object.removed || object.x == ts2::sim::kOffLot) {
            return false;
        }
        const auto [known, added] = flora.try_emplace(object.group, false);
        if (added) {
            known->second = isFlora(simulation.code(), object.group);
        }
        if (known->second) {
            // The lot's x and y are the position's y and x.
            const float x = static_cast<float>(object.y) / 65536.0f, y = static_cast<float>(object.x) / 65536.0f;
            marks.push_back({ts2::audio::kFloraMark, {x, y, lot_.floorHeight(object.level, x, y)}});
        }
        return false;
    });
    const Vec3 low{static_cast<float>(bounds->minY) - 0.5f, static_cast<float>(bounds->minX) - 0.5f, lowest};
    const Vec3 high{static_cast<float>(bounds->maxY) + 0.5f, static_cast<float>(bounds->maxX) + 0.5f, highest + kStoreyHeight};
    return std::make_shared<const AmbienceSquares>(low, high, AmbienceSquares::kLotSize, marks, [this](const Vec3& at) {
        float moved[3] = {at[0], at[1], at[2]};
        lotPlace_.apply(moved, true);
        return Vec3{moved[0], moved[1], moved[2]};
    });
}

std::optional<ts2::audio::AmbienceScene> Game::neighborhoodAmbience() {
    if (!inNeighborhood_ || createSim_) {
        return std::nullopt;
    }
    if (!hoodSquares_) {
        hoodSquares_ = neighborhoodSquares(hood_.stats);
    }
    if (!*hoodSquares_) {
        return std::nullopt;
    }
    ts2::audio::AmbienceScene scene;
    scene.now.view = AmbienceConditions::View::Neighborhood;
    scene.now.day = !hood_.times.atNight;
    // No layer of the neighborhood asks for its type.
    takeWeather(scene.now, hood_.stats.weather, installedPacks_, 0);
    scene.now.zoom = zoomShare(orbit_.rig ? &*orbit_.rig : nullptr, orbit_.distance);
    scene.squares = *hoodSquares_;
    takeView(scene, viewCamera());
    return scene;
}

void Game::updateAmbience() {
    if (!inLot_ || !lotLife_ || createSim_) {
        audio_->setAmbience(neighborhoodAmbience());
        if (!inLot_) {
            ambienceSquares_.reset();
            ambienceLot_.reset();
        }
        return;
    }
    const bool building = lotUi_.buyOrBuild();
    // Built on entering the lot in any mode, then again after Buy and Build mode.
    if (building && ambienceSquares_) {
        ambienceLot_.reset();
    } else if (ambienceLot_ != lotContent_) {
        ambienceLot_ = lotContent_;
        ambienceSquares_ = ambienceSquares();
    }

    auto& simulation = lotLife_->simulation();
    const auto globals = simulation.globals();
    constexpr std::size_t kNeighborhoodTypeGlobal = 0x36;
    constexpr int kDayStarts = 7, kDayEnds = 19;
    const int neighborhoodType = globals.size() > kNeighborhoodTypeGlobal ? globals[kNeighborhoodTypeGlobal] : 0;

    ts2::audio::AmbienceScene scene;
    if (globals.size() > ts2::sim::global::kHour) {
        const int hour = globals[ts2::sim::global::kHour];
        scene.now.day = hour >= kDayStarts && hour < kDayEnds;
    }
    takeWeather(scene.now, simulation.world().weather(), simulation.installedPacks(), neighborhoodType);
    scene.now.zoom = zoomShare(orbit_.rig ? &*orbit_.rig : nullptr, orbit_.distance);
    scene.squares = ambienceSquares_;
    takeView(scene, viewCamera());
    audio_->setAmbience(std::move(scene));
}

} // namespace app
