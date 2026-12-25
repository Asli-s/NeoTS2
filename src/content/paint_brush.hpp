#pragma once

#include "content/ground_paints.hpp"
#include "content/lot.hpp"
#include "content/terrain_brush.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace ts2::content {

// How the terrain paint brush works, from the [PaintBrushParameters] of the install's Terrain.ini.
struct PaintBrushRules {
    float strength = 1;    // what the brush picture's pixels are multiplied by
    float interval = 100;  // milliseconds between two dabs while the button is held
};
PaintBrushRules readPaintBrushRules(std::string_view ini);

// The paint points a stroke changed, each once with its paints before and after, for undo.
class PaintChanges {
public:
    bool empty() const { return points_.empty(); }
    // Gives every point its other paints and swaps them: the first call undoes, the next redoes.
    void toggle(Lot& lot);
    void note(std::int32_t x, std::int32_t y, const GroundPaints::Point& before, const GroundPaints::Point& after);

private:
    std::map<std::pair<std::int32_t, std::int32_t>, std::pair<GroundPaints::Point, GroundPaints::Point>> points_;
};

// One dab of the terrain paint brush.
struct PaintDab {
    // The paint's texture name. An empty one weakens every paint but the ground's own cliff.
    std::string paint;
    float width = 1;              // of the whole brush picture, in paint points
    std::int32_t x = 0, y = 0;    // the middle in paint points, four to a tile, on the lot's own axes
    float strength = 1;           // see PaintBrushRules
};
struct PaintDabResult {
    bool changed = false;
    bool affordable = true;
    // The first tile that takes no paint because it is off the lot, wholly under a floor or under water.
    std::optional<std::pair<std::int32_t, std::int32_t>> refused;
};
// Paints the ground and notes the points in `changes`. `pay` is asked before each point, and the dab
// stops when it says no.
PaintDabResult dabPaint(Lot& lot, const BrushImage& image, const PaintDab& dab, const std::function<bool()>& pay, PaintChanges& changes);

} // namespace ts2::content
