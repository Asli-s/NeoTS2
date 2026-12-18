#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace ts2::scene {

// The rings a splash sends over the lot's pools: a grid of water heights, four points a tile, that
// moves the pool surface's vertices. All pools of a lot share one grid, whose outermost points stay still.
class PoolRipples {
public:
    // `positions` is the resting surface, x, y and z per vertex, with every vertex on a quarter tile
    // (see poolwater::surface).
    explicit PoolRipples(std::span<const float> positions);

    // Pushes the water at a point. `strength` is how far, up or down, and `size` how many rings of
    // points around it move. The middle moves the most.
    void splash(float x, float y, float strength, float size);

    // Moves the ripples on by real seconds. Whether the surface changed and must be written again, as it
    // also does when the water comes to rest.
    bool update(float seconds);

    // Ends the ripples at once.
    void settle();

    bool moving() const { return moving_; }
    float height(int column, int row) const;
    std::size_t vertexCount() const { return points_.size(); }

    // Writes the surface's heights and normals, for the same vertices it was made from.
    void apply(std::span<float> positions, std::span<float> normals) const;

private:
    void step();

    float lowX_ = 0, lowY_ = 0;
    int width_ = 0, depth_ = 0;
    std::vector<float> now_, before_;
    std::vector<std::uint8_t> water_;    // the points under a vertex
    std::vector<std::uint32_t> points_;  // each vertex's point
    std::vector<float> rest_;            // each vertex's resting height
    float clock_ = 0;
    bool moving_ = false;
    bool changed_ = false;  // since the last update
};

} // namespace ts2::scene
