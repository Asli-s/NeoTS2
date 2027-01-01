#pragma once

#include "scene/lot_lighting.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <vector>

namespace ts2::scene::objectlights {

// A room's lights for one group as the game's object shaders take them: its ambient, and its
// directional lights pointing toward where the light comes from.
ObjectLighting fromRoom(const roomlight::Lights& lights);

// How bright the lot's floor is at a point (scene x and y, storeys from 0 for the ground), from its
// light map: 0 dark, 1 full light and more in strong sun. None off the map.
std::optional<float> floorBrightness(const Scene& scene, int storey, float x, float y);

// A lamp's light on things (its "practical" light): a point light at its light node, or a spot
// light along the node's +z. It lights things in the lamp's own room.
struct LampLight {
    std::int16_t room = 0;
    std::array<float, 3> position{0, 0, 0};
    std::array<float, 3> axis{0, 0, 1};
    std::array<float, 3> color{0, 0, 0};
    float falloff = 1;
    bool spot = false;
    float coneAngle = 0, conePenumbra = 0;  // radians
    std::uint32_t object = 0;
    std::uint32_t node = 0;    // which of its lights
    float above = 0;           // its height over the floor of its storey, in tiles
    std::array<float, 3> floorColor{0, 0, 0};  // its light on the floor under it
    float floorFalloff = 0, floorReach = 0;    // how fast that fades, and from how far around it (tiles)
};

using Corners = std::array<std::array<float, 3>, 8>;

// A cutscene's own lamps, which no wall or floor stops. `corners` are in lot coordinates.
struct SceneLamps {
    std::vector<LampLight> lamps;
    Corners corners{};
};

// The room a point is in, 0 outdoors. `level` counts from the ground storey.
using RoomAt = std::function<std::int16_t(int level, float x, float y)>;

// A point light a lamp, window or door gives the room it lights (0 outdoors), as things there take
// it, with what the game scores it by: its strength (a quarter of its colour's length) and, for a
// window's or door's spill, the plane through the spill point facing into the room (nothing behind
// it scores).
struct PointLight {
    std::int16_t room = 0;
    ObjectLighting::Light light;
    float strength = 0;
    bool plane = false;
    std::array<float, 3> planePoint{0, 0, 0};
    std::array<float, 2> planeNormal{0, 0};
    // A thing none of whose box the light reaches past these floors doesn't take it, nor past these
    // walls for a lamp.
    std::shared_ptr<const LightBlockers> blockers;
    bool stoppedByWalls = false;
};

// The point lights of the lamps and of the windows and doors (`portals`), their reach ending where
// their light falls to `rangeCutoff`. Lights too weak to reach anything are left out.
std::vector<PointLight> pointLights(const std::vector<lotlighting::PortalLight>& portals, const std::vector<LampLight>& lamps, float rangeCutoff,
                                    const std::shared_ptr<const LightBlockers>& blockers = {});

// The lamps as Lamp Shadows takes them, in the lot's own coordinates. `floorThreshold` is what their
// falloff on floors is multiplied by, the ambients the light a floor has without lamps, which floors outdoors leave out.
std::vector<ShadowLamp> shadowLamps(const std::vector<LampLight>& lamps, float rangeCutoff, float floorThreshold, float insideAmbient, float outsideAmbient);

// Whether a spot lamp lights the floor by its beam as it lights things, only inside its cone (not in
// the original game, which lights the floor around every lamp evenly, so a garden light's beam on a
// bush leaves the bush dark in a round pool of light). Off by default. Point lamps and doors' and
// windows' light keep the game's spread on the floor. With it on, walls also stand in a lamp's way.
void setLightsByType(bool on);
bool lightsByType();

// Gives every lot object in a room the lights the room gives its group in place of daylight, doors' and
// windows' parts by the room their node stands in (Instance::partLightSets). Each part also gets the
// point lights of the windows and doors lighting its room (`portals`) and of its lamps, reaching to where
// they fall to `rangeCutoff`, up to eight by the game's scores. Outdoors (room 0) a part picks from
// `outdoor` and the lights reaching outdoors, else keeps plain daylight. `groundLevel` is the ground storey's grid level.
void light(Scene& scene, const std::map<std::int16_t, lotlighting::Room>& rooms, const ObjectLighting& outdoor,
           const std::vector<lotlighting::PortalLight>& portals, const std::vector<LampLight>& lamps, float rangeCutoff, const RoomAt& roomAt,
           int groundLevel, const std::shared_ptr<const LightBlockers>& blockers = {});

// The lights of a door's or window's parts standing at `inLot` (in lot coordinates, `storey` from the
// ground storey) as light() gives them: none for a part that keeps the daylight, and empty when every
// part does. `points` comes from pointLights(), made once for all the things lit again.
std::vector<std::optional<ObjectLighting>> portalLights(const Scene& scene, const Instance& inLot, int storey,
                                                        const std::map<std::int16_t, lotlighting::Room>& rooms, const ObjectLighting& outdoor,
                                                        const std::vector<PointLight>& points, const RoomAt& roomAt);

// The lights of a thing's parts (not a door's or window's) standing at `inLot` as light() gives them:
// empty when it keeps the daylight.
std::vector<ObjectLighting> propLights(const Scene& scene, const Instance& inLot, int storey, const std::map<std::int16_t, lotlighting::Room>& rooms,
                                       const ObjectLighting& outdoor, const std::vector<PointLight>& points, const RoomAt& roomAt);

// The storey whose room lights a thing at `inLot` (lot coordinates) on `storey` (from the ground
// storey): the highest one whose floor under it is at or below it. The pieces of a stacked chimney
// keep their stack's storey but take the lights of the storey each reaches. `floorHeight` is
// Scene::floorHeight.
int lightStorey(const std::function<float(int, float, float)>& floorHeight, const Transform& inLot, int storey);

// The same for one thing (not a door or window) or Sim wherever it stands (see Scene::thingLights),
// for objects created or moved after the lot was lit and for Sims as they move. A Sim in a room gets
// its "sim:" lights and the same windows and lamps. A Sim outdoors also picks from the daylight's
// Sim-only lights. `roomAt` is kept, so it must hold what it uses.
ThingLights thingLights(std::map<std::int16_t, lotlighting::Room> rooms, ObjectLighting outdoor, const std::vector<lotlighting::PortalLight>& portals,
                        const std::vector<LampLight>& lamps, float rangeCutoff, RoomAt roomAt,
                        const std::shared_ptr<const LightBlockers>& blockers = {});

OpeningLights openingLights(std::map<std::int16_t, lotlighting::Room> rooms, ObjectLighting outdoor, const std::vector<lotlighting::PortalLight>& portals,
                            const std::vector<LampLight>& lamps, float rangeCutoff, RoomAt roomAt,
                            const std::shared_ptr<const LightBlockers>& blockers = {});

// The light part way along a fade from `from` to `to` (0 .. 1). A light both have fades from one colour and
// reach to the other, one only one of them has fades out or in. Of more lights than are drawn, the ones
// strongest at `at` are kept.
ObjectLighting between(const ObjectLighting& from, const ObjectLighting& to, float t, const std::array<float, 3>& at = {});

// What each instance is lit with, to fade from after everything is lit again. A fade still running has to
// end (fadeTo with 1) in between, so nothing takes a set that is still changing.
struct LightsBefore {
    std::vector<ObjectLighting> sets;
    std::vector<std::pair<int, std::vector<int>>> instances;  // Instance::lightSet and partLightSets
};
LightsBefore lightsNow(const Scene& scene);

// Lets everything lit otherwise than `before` fade into its new light (Scene::lightSetFades), as the
// original fades the lights of every room together with the daylight. The daylights are for what has no
// set of its own. At most `mostSets` light sets are made, what is left changes at once.
void startFades(Scene& scene, const LightsBefore& before, const ObjectLighting& daylightBefore, const ObjectLighting& daylight, std::size_t mostSets);
// Brings the fading sets to `t` (0 .. 1). At 1 the fades end.
void fadeTo(Scene& scene, float t);

// Drops the light sets no instance uses and renumbers the instances' sets. A number past the sets
// becomes -1, which draws the same daylight. Sets are only added as things are lit again, so without
// this they fill up. False when every set is in use.
bool dropUnusedLightSets(Scene& scene);

} // namespace ts2::scene::objectlights
