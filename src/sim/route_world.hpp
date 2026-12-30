#pragma once

#include "content/lot.hpp"
#include "formats/scenegraph.hpp"
#include "sim/code_source.hpp"
#include "sim/placement_ground.hpp"
#include "sim/route_grid.hpp"
#include "sim/route_items.hpp"
#include "sim/world.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace ts2::sim {

// What routing needs from an object's model. The scene's assets read models, routing doesn't.
struct RouteModel {
    std::optional<scenegraph::DataValue> footprint;  // the model's "footprint" data list
    std::optional<RouteRect> extent;                 // its x/y extent over all meshes, model coordinates
    std::map<std::string, ModelBone> bones;          // its named joints at rest, by lower-case name
    // Its tree, each node after its parent: the lower-case name (empty for none), the parent's index
    // (-1 for a root) and the place relative to it at rest.
    struct Node {
        std::string name;
        int parent = -1;
        std::array<float, 3> translation{};
        std::array<float, 4> rotation{0, 0, 0, 1};
    };
    std::vector<Node> nodes;
};
// The joint `name` (lower case) of `model` placed in the model with an object's saved joints, each
// replacing the place of the node it names, none when the model has no such joint. Without saved
// joints this is `model.bones`.
std::optional<ModelBone> posedModelBone(const RouteModel& model, const std::string& name, std::span<const cobject::SavedJoint> saved);
// The model named `name` (a resource node name without "_cres"), or null when there is none. What it
// returns must stay valid as long as the route world is used.
using RouteModelLookup = std::function<const RouteModel*(const std::string& name)>;

// What routing reads from the game's models and build catalog.
struct RouteSources {
    FenceBlocks fenceBlocks;
    PostFootprint postFootprint;
    RouteModelLookup models;
};

// The footprint of `object` standing at (x, y) in tiles facing `direction` (object data 1), as
// routing builds it. `lead` and `model` are as for objectRouteItems.
std::vector<RouteRect> objectFootprintAt(const SimObject& object, const SimObject& lead, const ObjectType& type,
                                         const RouteModel* model, float x, float y, std::int16_t direction);
// The same as the placement test reads it: snapped in the object's own frame and then turned and
// moved into place (see placeFootprintTurned).
std::vector<RouteRect> objectPlacementFootprintAt(const SimObject& object, const SimObject& lead, const ObjectType& type,
                                                  const RouteModel* model, float x, float y, std::int16_t direction);
std::vector<RouteRect> spanningFootprintAt(const SimObject& object, const ObjectType& type, const RouteModel* model, float x, float y,
                                           std::int16_t direction);

// The route items of one object: each footprint rectangle as a blocking core with a padded copy, or
// one walk-through rectangle. None for Sims, objects off the lot or held, windows, and walk-through
// objects without a cost. `lead` is a multi-tile object's lead part (else the object) and `model` its
// model. A door's lead makes all its items, swing areas and a doorway per `doorWays` (see doorPortals).
std::vector<RouteItem> objectRouteItems(const SimObject& object, const SimObject& lead, const ObjectType& type, CodeSource& code,
                                        const RouteModel* model, std::span<const RouteDoor> doorWays = {});

FloorStandIn floorStandIns(World& world);

// A lot's route grids, one per level: walls, fences and their posts, floors, and the objects' footprints.
class RouteWorld {
public:
    // `floorCosts`, `rooms` and `groundCost` are as for floorRouteItems, `standIn` as in FloorSurroundings.
    RouteWorld(const content::Lot& lot, const FenceBlocks& fenceBlocks, const PostFootprint& postFootprint,
               const std::map<std::string, float>& floorCosts, const RouteRooms& rooms = {}, float groundCost = kGroundCost,
               const FloorStandIn& standIn = {});

    // Adds every object's footprint, from the objects' current data (their flags are set by their
    // scripts while the lot loads, so this comes after). `objectModels` is the lot's model name of each
    // object id.
    void addObjects(World& world, CodeSource& code, const std::map<std::uint32_t, std::string>& objectModels, const RouteModelLookup& models);
    // Drops the lot's model name of a removed object, so a new object given its id doesn't take it.
    void forgetModel(std::uint32_t id) { objectModels_.erase(id); }
    // The model name of an object made after the lot loaded.
    void setModel(std::uint32_t id, std::string name) { objectModels_[id] = std::move(name); }
    bool knowsModel(std::uint32_t id) const { return objectModels_.contains(id); }
    const std::map<std::uint32_t, std::string>& objectModels() const { return objectModels_; }
    // Brings the items of `objects` up to date, as the game does before routing work: each object's
    // footprint, and a door's swing areas and doorways, are replaced by its current ones (none once
    // it is gone or held), so a door put down, moved or sold changes where Sims can go through walls.
    // Returns the levels whose grid changed.
    std::vector<int> updateObjects(World& world, CodeSource& code, const RouteModelLookup& models, const std::set<std::int16_t>& objects);

    // Whether snow lies on the ground. A ground tile open to the sky then costs 10 more. True when that changed.
    bool setSnow(bool lies, const OutsideGrid& outside);

    // Where a Sim's rings go (see simRingItems): its level (0 = ground, -1 below it), its square there
    // and whether it is the target of the route being planned.
    struct SimRings {
        int level = 0;
        RouteRect square;
        bool target = false;
        bool operator==(const SimRings&) const = default;
    };
    // Puts Sim `sim`'s rings where `rings` says, or takes them away with none. Returns the levels
    // whose grid changed.
    std::vector<int> ringSim(std::int16_t sim, const std::optional<SimRings>& rings);
    // The Sims that have rings now.
    std::vector<std::int16_t> ringedSims() const;

    // The lowest level with a grid: -1 on lots with a level below the ground (pools), else 0.
    int lowest() const { return lowest_; }
    // How many levels have a grid, from the lowest up.
    int levels() const { return static_cast<int>(grids_.size()); }
    // Level `level` (0 = ground, -1 below it), or null when it has no grid.
    const RouteGrid* level(int level) const;

private:
    RouteGrid* grid(int level);

    int lowest_ = 0;
    std::vector<RouteGrid> grids_;
    bool snow_ = false;
    std::map<std::tuple<int, int, std::uint8_t>, float> dryCosts_;
    std::map<std::uint32_t, std::string> objectModels_;  // the lot's model name of each object id
    std::map<std::int16_t, SimRings> rings_;              // each ringed Sim's rings
};

} // namespace ts2::sim
