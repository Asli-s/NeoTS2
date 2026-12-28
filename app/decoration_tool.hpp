#pragma once

#include "content/nhood_catalog.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/nhood_objects.hpp"
#include "scene/pick.hpp"
#include "scene/scene.hpp"
#include "sim/decoration_place.hpp"
#include "sim/lot_move.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace app {

// The decorations bin's tool. With a decoration from the bin it holds a copy in the neighborhood,
// which follows the mouse over the ground, turns with a press and drag, and is placed by a release
// where it may stand, a new copy held after each. With no decoration (the Hand Tool) a click picks up
// a placed plant or decoration, which moves the same way until it is dropped, and Delete removes the
// held one. The Eyedropper's click on a placed one holds a new copy of it, as its tile would. Placing
// and moving can be undone and redone.
struct DecorationTool {
    // A decoration's model in the neighborhood's scene: the instance each copy starts as, and its
    // x and y extents (x0, y0, x1, y1), which give a placed one's bounds.
    struct Model {
        ts2::scene::Instance look;
        // With Tree Detail at High, the looks a placed plant takes one of (see scene::plantLooks).
        std::vector<int> looks;
        std::array<float, 4> extents{};
        // The box its shapes take, shadows included, which its catalog picture is fitted to.
        std::optional<std::pair<std::array<float, 3>, std::array<float, 3>>> box;
        bool effectsList = false;
    };
    std::uint32_t guid = 0;  // the bin's decoration placed again after each, 0 for the Hand Tool
    bool eyedropper = false;
    ts2::content::NeighborhoodObjectType type;  // the held one's catalog entry
    std::optional<ts2::sim::MoveHood> hood;  // the neighborhood as read when the tool started, with its changes
    ts2::dbpf::PackageImage package;         // its package
    ts2::nhood::PlacedRecord held;           // the held decoration as it would be saved
    // The turn a drag gives, in degrees counter-clockwise. The game keeps it from one decoration to
    // the next and starts new copies at it. A picked-up one keeps its own turn until dragged.
    float angle = 0;
    std::array<float, 2> at{};                    // the last ground point under the mouse (world x, y)
    std::optional<std::array<float, 2>> turnFrom;  // the press's ground point, while the button is held
    int instance = -1;                            // the held decoration's instance, -1 for none
    bool ok = false;
    // The held one was picked up by the Hand Tool: where it was (`original`), and in which list.
    bool picked = false;
    bool pickedFlora = false;
    ts2::nhood::PlacedRecord original;
    int hovered = -1;      // the Hand Tool's placed plant or decoration under the mouse, -1 for none
    bool pressed = false;  // the left button went down over it
    std::uint32_t cursor = 0;
    ts2::scene::Picker picker;
    std::size_t pickerInstances = 0;  // the scene's instance count when the picker was prepared
    std::map<std::uint32_t, Model> models;  // by guid, made the first time each is held
    std::vector<std::size_t> spare;          // instances of held copies that went with the tool, hidden
    // The changes since the neighborhood was last saved. The game writes them when a lot is left,
    // whether its lot was saved or not, and not when another neighborhood opens.
    std::vector<ts2::sim::DecorationChange> unsaved;
    // The neighborhood package whose save of `unsaved` failed. They are kept and written by its next
    // save, and dropped only when another neighborhood opens.
    std::filesystem::path failedSave;
    // A step of the history the bin's Undo and Redo walk: the change and the instance that draws it,
    // which stays the decoration's while a step names it.
    struct Step {
        ts2::sim::DecorationChange change;
        std::size_t instance = 0;
    };
    std::vector<Step> done, undone;
    bool holding() const { return instance >= 0; }
};

// The rules a catalog entry gives the placing checks.
inline ts2::sim::DecorationRules decorationRules(const ts2::content::NeighborhoodObjectType& type) {
    return {type.allowedOnLot, type.removedByLot, type.allowedOnRoad, type.surface};
}

} // namespace app
