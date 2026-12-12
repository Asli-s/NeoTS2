#pragma once

#include "content/lighting.hpp"
#include "scene/light_source.hpp"
#include "scene/object_lights.hpp"
#include "scene/portal_records.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace ts2::content {
struct Lot;
}

namespace ts2::scene {
class Assets;
}

namespace ts2::scene::lotlightobjects {

// The objects of a lot that light it: its lamps (anything with lights that is not a door or a
// window) as floor and wall light sources, and its windows, doors and arches as portals.
struct Queries {
    // The room at a point on a level, 0 outdoors.
    std::function<std::int16_t(int level, float x, float y)> roomAt;
    // How strongly an object's lights shine now (the Change Light primitive, 1 when never set), by
    // its id and type GUID as saved.
    std::function<float(std::uint32_t object, std::uint32_t guid)> strength;
    // Whether a room's light is at 100 percent (the game skips lamps in, and portals into, rooms
    // dimmed below that).
    std::function<bool(std::int16_t room)> roomLit;
    // Spot lamps light the floor only inside their beams.
    bool beams = false;
};

struct Found {
    std::vector<LightSource> lamps;
    std::vector<portalrecords::Built> portals;
    std::vector<objectlights::LampLight> lampLights;  // their light on things
};

// The lot's objects with lights and where their lights stand, read once from the game's files.
// `lotPackage` is the lot's file (its objects' scene records).
struct Objects;
std::shared_ptr<const Objects> read(Assets& assets, const content::Lot& lot, const std::filesystem::path& lotPackage);

// `state` is the lighting state now. `objects` was read from `lot`.
Found gather(Assets& assets, const content::Lot& lot, const Objects& objects, const content::Lighting::State& state,
             const Queries& queries);
// Reads the objects and gathers them in one step.
Found gather(Assets& assets, const content::Lot& lot, const std::filesystem::path& lotPackage, const content::Lighting::State& state,
             const Queries& queries);

} // namespace ts2::scene::lotlightobjects
