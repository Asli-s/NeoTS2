// A Sim's composite texture made as the game makes it: kept as DXT1 4 x 4 blocks, each one copied
// from a layer while it can be and opened to pixels only when a layer blends into it, then stored as
// one DXT1 level. Blocks never opened keep the bytes they were copied from.
#pragma once

#include "scene/assets.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace ts2::scene {

// Whether composites keep how much of the skin shows in their alpha, for the soft skin light option
// (not in the original game). Those are made in 8-bit colour instead of DXT1. Set once at start,
// before any Sim is built. Off by default.
void setSkinInComposites(bool on);
bool skinInComposites();

class BlockComposite {
public:
    // Starts from the bottom layer. False when its sides aren't whole blocks or the game doesn't
    // start a composite from its format (32-bit, 24-bit, DXT1, DXT3 and DXT5 only).
    bool start(const StoredLevel& base);
    // Draws a layer over it by its own alpha. The game draws only 32-bit and DXT layers this way,
    // a layer of another format changes nothing. Ignored when its size differs.
    void draw(const StoredLevel& layer);
    // Draws a layer through a mask's green channel, scaled by `amount` (0 to 255). Formats as for
    // start. Ignored when a size or format doesn't fit.
    void drawThroughMask(const StoredLevel& layer, const StoredLevel& mask, std::uint8_t amount);
    // Makes the composite as see-through as the mask's alpha, for a pet's fur. Ignored when a size or
    // format doesn't fit. As in the game, a DXT5 mask counts as solid.
    void cutByAlpha(const StoredLevel& mask);
    std::vector<std::uint8_t> rgba() const;
    // The finished composite as one DXT1 level. Opened blocks are compressed again.
    std::vector<std::uint8_t> dxt1() const;

    std::uint32_t width() const { return blocksX_ * 4; }
    std::uint32_t height() const { return blocksY_ * 4; }

private:
    using Pixels = std::array<std::uint32_t, 16>;  // 0xAARRGGBB, rows from the top

    bool fits(const StoredLevel& level) const;
    void open(std::size_t block);
    void close(std::size_t block) { opened_[block] = 0; }
    // A layer block's pixels for the masked draw, false for a format it doesn't take.
    bool fetch(const StoredLevel& level, std::size_t bx, std::size_t by, Pixels& out) const;
    void drawThroughDxt1Mask(const StoredLevel& layer, const StoredLevel& mask);

    std::uint32_t blocksX_ = 0, blocksY_ = 0;
    std::vector<std::array<std::uint8_t, 8>> blocks_;
    std::vector<Pixels> pixels_;
    std::vector<std::uint8_t> opened_;
};

} // namespace ts2::scene
