#pragma once

#include "sim/family_funds.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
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

// The game's on/off properties that cheats set with boolProp. Names are compared without case, so
// "testingcheatsenabled" is the same property as "testingCheatsEnabled". A property never set is off,
// except snapObjectsToGrid and ShowHeadlines, which start on.
class CheatProperties {
public:
    [[nodiscard]] bool get(std::string_view name) const;
    void set(std::string_view name, bool value);

    // testingCheatsEnabled: with it on, a Shift-click opens an object's menu of debug lines (interaction
    // table flag 0x80) instead of its usual menu. The game reads it each time, so it takes effect at once.
    [[nodiscard]] bool testingCheats() const { return get("testingCheatsEnabled"); }
    [[nodiscard]] bool snapObjectsToGrid() const { return get("snapObjectsToGrid"); }
    // Set by showHeadlines too. When off, Sims show no speech or thought balloons.
    [[nodiscard]] bool showHeadlines() const { return get("ShowHeadlines"); }
    // Set by AgeSimsCheat and addNeighborToFamilyCheat too. They add choices to a Sim's menu, see World::menuCheats.
    [[nodiscard]] bool ageSims() const { return get("bAgeSimsCheat"); }
    [[nodiscard]] bool addNeighborToFamily() const { return get("bAddNeighborToFamilyCheat"); }
    // Set by setQuarterTilePlacement too.
    [[nodiscard]] bool quarterTilePlacement() const { return get("quarterTilePlacementEnabled"); }

    // Not a boolProp property. With it on, Buy mode's hand lifts objects in use or not movable (all but
    // those with bit 0x20 of data 0x2B) and Sims, and puts them anywhere and in any slot. The
    // sledgehammer then smashes objects with Sims in their slots.
    bool moveObjects = false;

    // enablePostProcessing: with it on, the view goes through the filming cheats' effects below.
    [[nodiscard]] bool postProcessing() const { return get(kPostProcessing); }
    static constexpr std::string_view kPostProcessing = "enablePostProcessing";
    // What bloom, vignette and letterBox were last given. They take values only with enablePostProcessing
    // on, and turning it off puts them back.
    struct Film {
        std::array<float, 4> bloom{0, 0, 0, 1};
        std::array<float, 3> vignette{0.5f, 0.5f, 0};
        float letterBox = 0;
    };
    Film film;
    // slowMotion: the real ms the game's clock takes in each time it updates, 200 for normal speed.
    int slowMotionStepMs = 200;

private:
    struct NoCase {
        using is_transparent = void;
        bool operator()(std::string_view a, std::string_view b) const;
    };
    std::map<std::string, bool, NoCase> values_;
};

// What a line typed into the cheat window did.
// What a cheat asks of the lot's view, which has the walls, the roofs and the undo history.
struct LotRequest {
    enum class What { DeleteWalls, DeleteFences, DeleteHalfWalls, DeleteAwnings, DeleteObjects, AllRoofSlopes, PickedRoofSlope, StretchSkeleton };
    What what{};
    float number = 0;               // the slope in degrees, or the stretch
    std::uint32_t objectType = 0;  // what DeleteObjects sells, by object definition field 0x09
};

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
};

// Runs one line of the cheat window as the game's cheat system does. Command names are compared
// without case. The commands kept so far: boolProp <name> <on|off>, help, the window's own expand,
// clear and hide, setQuarterTilePlacement <on|off>, showHeadlines <on|off>, AgeSimsCheat
// and addNeighborToFamilyCheat <on|off>, those of runSimCheat and runBuildCheat, and on a lot maxMotives, motiveDecay <on|off>,
// lockAspiration <on|off>, moveObjects <on|off>, setHour <0-23>, PlumbBobToggle, and kaChing and motherLode,
// which give the household 1,000 and 50,000. familyFunds <name> <amount> works in the neighborhood too. For filming there are
// slowMotion <0-8>, bloom <r g b x>, vignette <x y amount> and letterBox <0-0.4>. help lists every
// command, as its pattern and -all aren't kept yet. `lot` is null outside a lot, and then the lot's commands do nothing.
CheatResult runCheat(CheatProperties& properties, CheatLot* lot, std::string_view line);

} // namespace ts2::sim
