#pragma once

#include "render/math.hpp"
#include "scene/censor.hpp"
#include "scene/particle_quads.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace ts2::render {

// The part of the picture a world box covers, in whole pixels from the top left, and the depth of the
// box's point nearest the camera (1 at the near plane, 0 at the far one).
struct CensorArea {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float depth = 0;
};
std::optional<CensorArea> censorArea(const Mat4& viewProjection, const std::array<float, 3>& low, const std::array<float, 3>& high, unsigned width,
                                     unsigned height);

// How many blocks an area is cut into, each way.
constexpr int kCensorBlocks = 8;

// The size of the game's copy of the view the blocks show, as a share of the view.
constexpr float kCensorCopyScale = 0.1f;

// Adds the triangles of an area's blocks, in clip space. Each block has one colour, that of the
// picture a tenth of the size at its middle. `within` is the part of the picture there is something to read from. `rowsUp` is for a
// picture whose first row is its lowest.
void appendCensorCells(const CensorArea& area, const CensorArea& within, unsigned width, unsigned height, bool rowsUp, std::vector<scene::ParticleVertex>& out);

// The blocks of every box whose instance is shown (`visible`, all when empty) in this view.
void collectCensorCells(const std::vector<scene::CensorBox>& boxes, const std::vector<std::uint8_t>& visible, const Mat4& viewProjection,
                        unsigned width, unsigned height, const CensorArea& within, bool rowsUp, std::vector<scene::ParticleVertex>& out);

} // namespace ts2::render
