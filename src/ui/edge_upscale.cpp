#include "ui/edge_upscale.hpp"

#include "content/ui_meters.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include <vector>

namespace ts2::ui {

namespace {

// Pictures larger than this on a side aren't enlarged, which keeps a broken file's copy to 256 MB.
constexpr std::uint32_t kMostSide = 4096;
// The texels read around a texel reach this far, so the measures keep this margin of edge texels.
constexpr int kReach = 2;
// A picture with more texels than this is split into bands of rows enlarged at the same time.
constexpr std::size_t kSplitTexels = 65536;
constexpr int kLeastBandRows = 32;

// What a texel looks like for comparing: brightness and two colour axes of its colour weighed by
// its alpha (times 1000), and the alpha itself. Fully clear texels all look alike.
struct Look {
    int y = 0, u = 0, v = 0, a = 0;
};

Look lookOf(const std::uint8_t* p) {
    const int a = p[3];
    const int r = p[0] * a / 255, g = p[1] * a / 255, b = p[2] * a / 255;
    return {299 * r + 587 * g + 114 * b, -169 * r - 331 * g + 500 * b, 500 * r - 419 * g - 81 * b, a};
}

// How different two texels look: brightness counts most, then the colour axes and alpha.
int difference(const Look& p, const Look& q) {
    return (48 * std::abs(p.y - q.y) + 7 * std::abs(p.u - q.u) + 6 * std::abs(p.v - q.v)) / 1000 + 16 * std::abs(p.a - q.a);
}

// Halfway between two texels, their colours weighed by their alpha so a clear texel adds no colour.
void halfway(const std::uint8_t* p, const std::uint8_t* q, std::uint8_t* out) {
    const int pa = p[3], qa = q[3], weight = pa + qa;
    for (int c = 0; c < 3; ++c) {
        out[c] = static_cast<std::uint8_t>(weight == 0 ? (p[c] + q[c]) / 2 : (p[c] * pa + q[c] * qa + weight / 2) / weight);
    }
    out[3] = static_cast<std::uint8_t>((pa + qa + 1) / 2);
}

} // namespace

tga::Pixels edgeUpscale2x(const tga::Pixels& in) {
    const std::uint32_t w = in.width, h = in.height;
    if (w == 0 || h == 0 || w > kMostSide || h > kMostSide || in.rgba.size() != static_cast<std::size_t>(w) * h * 4) {
        return {};
    }
    // Each texel's look and where its pixels are, with a margin of the nearest edge texels standing
    // in past the picture's sides, so no read needs a bounds check.
    const int pw = static_cast<int>(w) + 2 * kReach, ph = static_cast<int>(h) + 2 * kReach;
    std::vector<Look> looks(static_cast<std::size_t>(pw) * ph);
    std::vector<const std::uint8_t*> texels(looks.size());
    for (int y = 0; y < ph; ++y) {
        const int sy = std::clamp(y - kReach, 0, static_cast<int>(h) - 1);
        for (int x = 0; x < pw; ++x) {
            const int sx = std::clamp(x - kReach, 0, static_cast<int>(w) - 1);
            const std::uint8_t* p = in.rgba.data() + (static_cast<std::size_t>(sy) * w + static_cast<std::size_t>(sx)) * 4;
            const std::size_t i = static_cast<std::size_t>(y) * pw + static_cast<std::size_t>(x);
            looks[i] = lookOf(p);
            texels[i] = p;
        }
    }
    tga::Pixels out;
    out.width = w * 2;
    out.height = h * 2;
    out.rgba.resize(static_cast<std::size_t>(out.width) * out.height * 4);
    auto enlargeRows = [&](int firstRow, int endRow) {
        for (int y = firstRow; y < endRow; ++y) {
            for (int x = 0; x < static_cast<int>(w); ++x) {
                const std::ptrdiff_t centre = static_cast<std::ptrdiff_t>(y + kReach) * pw + (x + kReach);
                const Look& e = looks[static_cast<std::size_t>(centre)];
                const std::uint8_t* ep = texels[static_cast<std::size_t>(centre)];
                // Each of the texel's four corners, mirrored so the corner looked at is always the one
                // towards (+1, +1). The corner's neighbours across: f to the side, g below, i diagonal.
                for (int corner = 0; corner < 4; ++corner) {
                    const int sx = corner & 1 ? -1 : 1, sy = corner & 2 ? -1 : 1;
                    auto at = [&](int dx, int dy) { return static_cast<std::size_t>(centre + static_cast<std::ptrdiff_t>(dy * sy) * pw + dx * sx); };
                    const Look &f = looks[at(1, 0)], &g = looks[at(0, 1)], &i = looks[at(1, 1)];
                    // Which diagonal the edge runs along: across f-g (the corner is cut off) or along
                    // e-i (it isn't), each judged by how alike the texels on either side of it are.
                    const int across = difference(e, looks[at(1, -1)]) + difference(e, looks[at(-1, 1)]) + difference(i, looks[at(2, 0)]) +
                                       difference(i, looks[at(0, 2)]) + 4 * difference(g, f);
                    const int along = difference(g, looks[at(-1, 0)]) + difference(g, looks[at(1, 2)]) + difference(f, looks[at(2, 1)]) +
                                      difference(f, looks[at(0, -1)]) + 4 * difference(e, i);
                    const std::uint32_t ox = static_cast<std::uint32_t>(x) * 2 + (sx > 0 ? 1 : 0);
                    const std::uint32_t oy = static_cast<std::uint32_t>(y) * 2 + (sy > 0 ? 1 : 0);
                    std::uint8_t* o = out.rgba.data() + (static_cast<std::size_t>(oy) * out.width + ox) * 4;
                    if (across < along) {
                        halfway(ep, difference(e, f) <= difference(e, g) ? texels[at(1, 0)] : texels[at(0, 1)], o);
                    } else {
                        std::copy_n(ep, 4, o);
                    }
                }
            }
        }
    };
    const int rows = static_cast<int>(h);
    const int bands = static_cast<std::size_t>(w) * h <= kSplitTexels
                          ? 1
                          : std::clamp(rows / kLeastBandRows, 1, static_cast<int>(std::max(1u, std::thread::hardware_concurrency())));
    std::vector<std::thread> helpers;
    for (int band = 1; band < bands; ++band) {
        helpers.emplace_back(enlargeRows, rows * band / bands, rows * (band + 1) / bands);
    }
    enlargeRows(0, rows / bands);
    for (std::thread& helper : helpers) {
        helper.join();
    }
    return out;
}

std::optional<tga::Pixels> sharperFit(const tga::Pixels& image, std::uint32_t width, std::uint32_t height, float uiSize) {
    if (uiSize <= 1 || width == 0 || height == 0 || (image.width <= width && image.height <= height)) {
        return std::nullopt;
    }
    const float detail = std::min({uiSize, static_cast<float>(image.width) / static_cast<float>(width),
                                   static_cast<float>(image.height) / static_cast<float>(height)});
    if (detail <= 1) {
        return std::nullopt;
    }
    return content::scaled(image, static_cast<std::uint32_t>(std::lround(static_cast<float>(width) * detail)),
                           static_cast<std::uint32_t>(std::lround(static_cast<float>(height) * detail)));
}

tga::Pixels fitForWindow(const tga::Pixels& image, std::uint32_t width, std::uint32_t height, float uiSize) {
    auto sharp = sharperFit(image, width, height, uiSize);
    return sharp ? std::move(*sharp) : content::scaled(image, width, height);
}

tga::Pixels cutToShape(const tga::Pixels& picture, const tga::Pixels& shape, float uiSize) {
    if (shape.width == 0 || shape.height == 0) {
        return picture;
    }
    if (const auto sharp = sharperFit(picture, shape.width, shape.height, uiSize)) {
        tga::Pixels edge = edgeUpscale2x(shape);
        if (uiSize > 2 && !edge.rgba.empty()) {
            if (tga::Pixels again = edgeUpscale2x(edge); !again.rgba.empty()) {
                edge = std::move(again);
            }
        }
        if (!edge.rgba.empty()) {
            return content::masked(*sharp, content::scaled(edge, sharp->width, sharp->height));
        }
    }
    return content::masked(picture.width == shape.width && picture.height == shape.height ? picture : content::scaled(picture, shape.width, shape.height),
                           shape);
}

} // namespace ts2::ui
