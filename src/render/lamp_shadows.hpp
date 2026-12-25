#pragma once

#include "render/math.hpp"
#include "render/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace ts2::render {

// Lamp Shadows, not in the original game: a lot's lamps cast the shadows of things and Sims, those that
// light most of what is in view if there are too many. Each is drawn as a cube of six views from the lamp.

using scene::ShadowLamp;
constexpr std::size_t kShadowLamps = 48;
constexpr float kLampReach = 7;      // the farthest a lamp's shadows go, in tiles

// How the lamps' views share one texture: `blocks` side by side, each a column of `rows` lamps. A lamp has
// six views of the building in a row, then six of everything else, then six at half the size of the
// building with its windows open. A lot with many lamps gets smaller views. Below them are the views of
// single Sims.
constexpr std::size_t kShadowSims = 16, kSimLamps = 4;  // the Sims with views of their own, and from how many lamps each
struct LampLayout {
    static constexpr std::size_t kViews = 18;
    static constexpr float kAcross = 13.5f;  // how many whole views wide a block is

    static constexpr unsigned kSimTile = 328, kSimColumns = 24;
    static constexpr unsigned kSimRows = (kShadowSims * kSimLamps + kSimColumns - 1) / kSimColumns;

    unsigned tile = 0;  // the texels a side of a view
    unsigned rows = 0, blocks = 0;

    struct Place {
        unsigned x, y, side;
    };

    [[nodiscard]] std::size_t lamps() const { return std::size_t{rows} * blocks; }
    [[nodiscard]] unsigned width() const;
    [[nodiscard]] unsigned height() const { return tile * rows + kSimTile * kSimRows; }
    [[nodiscard]] Place place(std::size_t lamp, std::size_t view) const;
    [[nodiscard]] Place simPlace(std::size_t view) const;
};
LampLayout lampLayout(std::size_t lamps);

// The lamps casting shadows now. One keeps its place, also out of view, until another needs it more. One
// that comes in or goes out fades, so its shadows don't pop.
class LampPicks {
public:
    struct Slot {
        ShadowLamp lamp;
        float weight = 0;  // how much of its shadows show, 0 for an empty slot
        bool used = false;
        bool ready = false;  // its views are drawn, until then nothing of it shows
        bool inView = false;
        bool close = false;  // among the few that matter most
    };
    // `viewProjection` and `eye` are the camera's, looking along `ahead`. `seconds` have passed since the last call.
    void update(std::span<const ShadowLamp> lamps, const Mat4& viewProjection, const Vec3& eye, const Vec3& ahead, float seconds);
    // A lamp's views are drawn. One out of view shows fully at once.
    void setReady(std::size_t slot);
    void clear() { slots_ = {}; }
    [[nodiscard]] const std::array<Slot, kShadowLamps>& slots() const { return slots_; }
    [[nodiscard]] bool any() const;
    // How many slots the map must have room for. A lamp fading out keeps its own, so this can be more than
    // the lamps that are lit.
    [[nodiscard]] std::size_t slotsNeeded() const;

private:
    std::array<Slot, kShadowLamps> slots_{};
};

// The Sims seen from their lamps closely enough for the shadows of hair on a face. Each keeps its place
// until it is gone, or out of view when one in view has none.
class ShadowSims {
public:
    struct Sim {
        std::uint32_t key = 0;  // its first part's place among the scene's instances plus 1, 0 for an empty place
        Vec3 low{}, high{};
        int lightSet = -1;
        bool inView = false;
    };
    void update(std::span<const Sim> sims);
    void clear() { places_ = {}; }
    [[nodiscard]] const std::array<Sim, kShadowSims>& places() const { return places_; }
    [[nodiscard]] int placeOf(std::uint32_t key) const;  // -1 for none

private:
    std::array<Sim, kShadowSims> places_{};
};

// Nearer the lamp than this nothing casts, as that is mostly the lamp's own bulb and shade.
constexpr float kLampNear = 0.12f;
// A view reaches past its side of the cube by this much, for the soft edges' texels.
constexpr float kLampViewScale = 0.88f;

// Side `face` of the cube: along x, y or z (face / 2), toward the low end for even ones. A point's
// clip x and y are its offsets along the next two axes. The scene shader finds its texel the same way.
Mat4 lampView(const ShadowLamp& lamp, int face);
// A view from the lamp that a box just fits in, none for one too near it. The rows are its right and up,
// scaled to the view's edges, and its way ahead.
struct CloseView {
    Mat4 clip;
    std::array<Vec3, 3> rows{};
};
std::optional<CloseView> closeView(const ShadowLamp& lamp, const Vec3& low, const Vec3& high);
// Whether a box can reach into that side's view. It may say so of one that just misses it.
bool lampFaces(const ShadowLamp& lamp, int face, const Vec3& low, const Vec3& high);

constexpr std::size_t kWindowViews = 5;  // a lamp's views but the one up
// Widens the part of a view with windows in it by a wall's box. A byte each from the lowest: its left, top,
// right and bottom edge of the view's 255, 0 while there is none.
std::uint32_t windowsInView(std::uint32_t part, const ShadowLamp& lamp, int face, const Vec3& low, const Vec3& high);

} // namespace ts2::render
