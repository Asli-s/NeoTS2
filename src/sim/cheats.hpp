#pragma once

#include "content/storeys.hpp"
#include "sim/cheat_history.hpp"
#include "sim/cheat_script.hpp"
#include "sim/family_funds.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace ts2::sim {

class CodeSource;
class World;

// The lot the cheats act on: its objects and the simulator globals (the clock, the funds...).
struct CheatLot {
    World& world;
    std::span<std::int16_t> globals;
    // Runs a tree by its name on the first object with the GUID (see LotSimulation::runNamedTree).
    std::function<void(std::uint32_t guid, const std::string& tree)> runTree = {};
    CodeSource* code = nullptr;
    enum class Mode { Other, Buy, Build };
    Mode mode = Mode::Other;  // the panel's
    // Runs a tree by its name there and then and gives its temp 0: object type `type`'s, or with 0 the object's
    // own. Without an object, the one that runs the global scripts.
    std::function<std::optional<std::int16_t>(std::int16_t object, std::uint32_t type, const std::string& tree)> askTree = {};
};

// Names are compared without case. An on/off property never set is off, except snapObjectsToGrid and ShowHeadlines.
class CheatProperties {
public:
    using Value = std::variant<bool, std::int32_t, std::uint32_t, float>;

    [[nodiscard]] bool get(std::string_view name) const;
    [[nodiscard]] bool isSet(std::string_view name) const;
    void set(std::string_view name, bool value);
    bool setValue(std::string_view name, Value value);
    [[nodiscard]] std::optional<Value> value(std::string_view name) const;

    // testingCheatsEnabled: with it on, a Shift-click opens an object's menu of debug lines (interaction
    // table flag 0x80) instead of its usual menu. The game reads it each time, so it takes effect at once.
    [[nodiscard]] bool testingCheats() const { return get("testingCheatsEnabled"); }
    [[nodiscard]] bool snapObjectsToGrid() const { return get("snapObjectsToGrid"); }
    // Set by showHeadlines too. When off, Sims show no speech or thought balloons.
    [[nodiscard]] bool showHeadlines() const { return get("ShowHeadlines"); }
    // Set by AgeSimsCheat and addNeighborToFamilyCheat too. They add choices to a Sim's menu, see World::menuCheats.
    [[nodiscard]] bool ageSims() const { return get("bAgeSimsCheat"); }
    [[nodiscard]] bool addNeighborToFamily() const { return get("bAddNeighborToFamilyCheat"); }
    // With it on, a click on a queue icon cancels what a pet does too.
    [[nodiscard]] bool petActionCancel() const { return get("petActionCancel"); }
    [[nodiscard]] bool controlPets() const { return get("controlPets"); }
    // Set by setQuarterTilePlacement too.
    [[nodiscard]] bool quarterTilePlacement() const { return get("quarterTilePlacementEnabled"); }
    // With it on, "," and "." turn the object in hand by 45 degrees instead of 90.
    [[nodiscard]] bool eighthTurns() const { return get("allow45DegreeAngleOfRotation"); }

    // lockTiles, on until it is set. With it off, floors can be laid and taken up on road and sidewalk tiles and
    // in the lot's outer ring.
    [[nodiscard]] bool tileLocks() const;

    // Not a boolProp property. With it on, Buy mode's hand lifts objects in use or not movable (all but
    // those with bit 0x20 of data 0x2B) and Sims, and puts them anywhere and in any slot. The
    // sledgehammer then smashes objects with Sims in their slots.
    bool moveObjects = false;
    bool modifyNeighborhoodTerrain = false;

    // With it off, the seams of a child's face may lie further apart than FaceInfo allows.
    bool faceBlendLimits = true;

    // enablePostProcessing: with it on, the view goes through the filming cheats' effects below.
    [[nodiscard]] bool postProcessing() const { return get(kPostProcessing); }
    static constexpr std::string_view kPostProcessing = "enablePostProcessing";
    // What bloom, vignette, letterBox and filmGrain were last given. They take values only with enablePostProcessing
    // on, and turning it off puts them back.
    struct Film {
        std::array<float, 4> bloom{0, 0, 0, 1};
        std::array<float, 3> vignette{0.5f, 0.5f, 0};
        float letterBox = 0;
        float grain = 0;
    };
    Film film;
    // slowMotion: the real ms the game's clock takes in each time it updates, 200 for normal speed.
    int slowMotionStepMs = 200;
    // The highest storey that building opens, 0 for the ground's.
    std::int32_t highestLevel = content::kHighestOpenedLevel;
    std::string gameVersion;

    CheatScript script;

private:
    std::map<std::string, Value, NoCaseLess> values_;
};

// What a cheat asks of the lot's view, which has the walls, the roofs and the undo history.
struct LotRequest {
    enum class What { DeleteWalls, DeleteFences, DeleteHalfWalls, DeleteAwnings, DeleteObjects, AllRoofSlopes, PickedRoofSlope, StretchSkeleton, LightingFile };
    What what{};
    float number = 0;               // the slope in degrees, or the stretch
    std::uint32_t objectType = 0;  // what DeleteObjects sells, by object definition field 0x09
    std::string file;              // LightingFile's, or empty for the game's own light
};

// What a line typed into the cheat window did.
struct CheatResult {
    // False for an unknown command or bad arguments. Then, and after help, the game opens the window's
    // output part. After any other line the window closes unless its output part is open.
    bool ok = false;
    std::vector<std::string> output;  // lines for the output part
    enum class Window { None, Expand, Clear, Hide };
    Window window = Window::None;  // what the line asks of the window itself
    // familyFunds outside a lot: what to change in the open neighborhood.
    std::optional<FundsChange> familyFunds;
    std::optional<LotRequest> request;
    // A name in NeighborhoodTerrain.ini.
    std::optional<std::string> terrainType;
    std::optional<HistoryRequest> history;
    std::vector<CheatResult> lines;  // run and include: the file's lines that ask something
    std::string unknown;    // the command, when NeoTS2 doesn't have it
    bool reported = false;  // the log already has the error
};

// `lot` is null outside a lot, and then the lot's commands do nothing.
CheatResult runCheat(CheatProperties& properties, CheatLot* lot, std::string_view line);

// The order the game goes through its commands in is not known yet.
class CheatCompletion {
public:
    // The first call gathers the matches of `typed`, and later ones go on through them until clear.
    std::optional<std::string_view> next(std::string_view typed, bool back, const CheatScript& script = {});
    void clear() { matches_.clear(); }

private:
    std::vector<std::string> matches_;
    std::size_t at_ = 0;
};

} // namespace ts2::sim
