// Laying out a lot's imposter from the lot itself, as the game does when it draws one: which flat
// panels stand for its walls, how they are packed into textures, at which heights its floors are cut,
// and which objects it carries. The pictures are drawn on this layout afterwards (see imposter_bake.hpp).
#pragma once

#include "content/lot.hpp"
#include "scene/imposters.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ts2::scene {

class Assets;
class RoofHeights;

// Rectangles in a square texture. Each takes the first free space it fits into, which is cut in two
// so that the larger part left over stays whole.
class RectPacker {
public:
    explicit RectPacker(int side);
    // The top left corner of a rectangle's place, nullopt when none is left for it.
    std::optional<std::array<int, 2>> add(int width, int height);

private:
    struct Space {
        std::array<int, 4> rect{};    // x0, y0, x1, y1
        int first = -1, second = -1;  // the two parts it is cut into
        bool taken = false;
    };
    std::vector<Space> spaces_;
};

// What a wall's style means for its panel.
struct ImposterWallStyle {
    bool fence = false;  // a fence, half wall or fence arch, `height` high
    bool halfWall = false;
    bool stageSide = false;
    bool bearsLoad = true;
    float height = 0;
};
// Nullopt for a style that isn't installed.
using ImposterWallStyles = std::function<std::optional<ImposterWallStyle>(std::uint32_t)>;

// Straight wall sections in a row, shown as one flat rectangle that is seen from one side. Its picture
// runs from `from` to `to`.
struct ImposterPanel {
    std::array<float, 2> from{}, to{};
    float bottom = 0, top = 0;
    int sections = 1;
    std::int32_t level = 0;
    int page = 0;                    // its texture, walls_<page>
    std::array<float, 4> picture{};  // its place there: u0, v0, u1, v1
};

// The panels of a lot's walls and its stages' sides, both sides of each, packed into textures. A panel
// reaches from the lowest floor under it to the highest top over it.
std::vector<ImposterPanel> imposterPanels(const content::Lot& lot, const RoofHeights& roofs, const ImposterWallStyles& styles);
// The panels as parts, one for each texture.
std::vector<LotImposter::Part> imposterWallParts(const std::vector<ImposterPanel>& panels);

// The heights a lot's floors are cut at, lowest first: every panel's bottom and top and every tile up from
// the lowest ground, leaving out those within half a tile of another. `roadSides` as in LotDescription.
std::vector<float> imposterCuts(const content::Lot& lot, std::uint8_t roadSides, const std::vector<ImposterPanel>& panels);

// A floor cut's picture, seen from above over a square of 64 tiles, kImposterSide texels a side.
struct ImposterCut {
    float height = 0;
    Image picture;
};
// The parts for the squares of 4 by 4 tiles where a cut's picture shows anything, packed into textures
// of their own.
std::vector<LotImposter::Part> imposterSlices(const std::vector<ImposterCut>& cuts);

// The lot's objects its imposter carries as models: those whose model lists a level of detail for 90, each
// as its far model ("<name>LOD90") or, without one, its own. `scene` is the lot as addLot made it.
std::vector<ImposterObject> imposterObjects(Assets& assets, const Scene& scene);

// A lot's imposter as far as it is known before its floor cuts are drawn: everything but the slices.
struct ImposterPlan {
    LotImposter imposter;
    std::vector<ImposterObject> objects;
    std::vector<float> cuts;  // see imposterCuts
};
ImposterPlan planImposter(Assets& assets, const content::Lot& lot, const Scene& scene, std::uint8_t roadSides);

} // namespace ts2::scene
