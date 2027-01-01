#pragma once

#include "content/lighting.hpp"
#include "scene/light_source.hpp"
#include "scene/object_lights.hpp"
#include "scene/portal_records.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ts2::content {
struct Lot;
}

namespace ts2::scenegraph {
struct LightResource;
struct ResourceNode;
}

namespace ts2::scene {
class Assets;

// By their names in lowercase.
std::map<std::string, scenegraph::LightResource> lightResources(Assets& assets, const scenegraph::ResourceNode& model);
}

namespace ts2::scene::lotlightobjects {

// An object with lights as it stands on the played lot now.
struct LiveObject {
    std::uint32_t id = 0;
    std::uint32_t guid = 0;
    int kind = -1;    // the object definition's type
    int level = 0;    // 1 at the ground
    int facing = 0;
    float x = 0, y = 0;  // the tile point it stands at
    std::array<float, 3> position{0, 0, 0};  // where its model stands, in tiles
    std::string model;
};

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
    // The names of the materials an object's model wears now, by its id.
    std::function<std::vector<std::string>(std::uint32_t object)> materials;
    // One the saved lot doesn't have, or has elsewhere, shines from where it stands now.
    const std::vector<LiveObject>* live = nullptr;
    // The lot's lighting settings, or null for the install's.
    const content::Lighting* lighting = nullptr;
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

bool hasLights(Assets& assets, const std::string& model);

} // namespace ts2::scene::lotlightobjects
