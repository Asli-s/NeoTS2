#pragma once

#include "scene/mesh_parts.hpp"
#include "scene/part_patches.hpp"
#include "scene/scene.hpp"
#include "scene/texel_colour.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ts2::scene {

[[nodiscard]] PartMap scaledMap(const PartMap& map, std::uint32_t width, std::uint32_t height);

class PartRecolourer {
public:
    // A dirty or lit texture takes the colours of the `usual` one. When that is another design, `there` has its colours.
    PartRecolourer(Image original, const PartMap& map, PartColours colours = {}, const Image* usual = nullptr, const PartColours* there = nullptr);

    const PartColours& references() const { return colours_; }

    // Nullopt leaves a colour as it is.
    void paint(std::uint8_t part, std::span<const std::optional<Rgb>> colours, Image& out) const;

private:
    struct Texel {
        std::uint32_t place;
        float share;
        float a, b;
        std::uint16_t light;
        std::uint8_t kept;    // 255 for a further colour, which stays as it is
        std::uint8_t weight;  // 255 unless the texel is a mix of two of the part's colours
    };
    struct Part {
        std::vector<std::uint32_t> places;
        std::vector<std::vector<Texel>> patches;
    };
    struct Seen {
        std::uint32_t place;
        std::uint8_t weight;
        Lab colour;
    };
    struct Sum {
        Lab colour;
        bool changed = false;
    };

    std::vector<Texel> texelsOf(const std::vector<Seen>& seen, const std::vector<std::uint32_t>& places, const Rgb& reference) const;
    // Evens out which texels stay, as compressed textures store colour in coarse 4 x 4 blocks.
    void softenKept(std::vector<Texel>& texels, const std::vector<std::uint32_t>& places) const;
    void addPatch(const std::vector<Texel>& texels, const Rgb& reference, const Rgb& colour, std::vector<Sum>& sums) const;
    void restore(const std::vector<std::uint32_t>& places, Image& out) const;

    Image original_;
    PartColours colours_;
    std::vector<Part> parts_;
};

} // namespace ts2::scene
