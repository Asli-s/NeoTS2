#include "content/pencil_sketch.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace ts2::content {

namespace {

constexpr int kReach = 6;
constexpr std::array<float, kReach + 1> kBlur{0.03897262f, 0.034570705f, 0.024127936f, 0.0132463463f, 0.0057184366f, 0.0019402397f, 0.0005171109f};
constexpr std::array<float, kReach + 1> kSlope{0.0f, -0.21439362f, -0.29700625f, -0.24156818f, -0.13670567f, -0.056765333f, -0.017708112f};
constexpr float kFaintestEdge = 3.5f;

int whole(float value) { return std::abs(static_cast<int>(value)); }

void addEdges(const std::vector<float>& channel, int width, int height, std::vector<std::uint8_t>& edges) {
    const std::size_t size = channel.size();
    const auto at = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x); };
    std::vector<float> down(size), across(size), slopeX(size), slopeY(size);
    const auto inside = [&](int margin, const auto& each) {
        for (int y = margin; y < height - margin; ++y) {
            for (int x = margin; x < width - margin; ++x) {
                each(x, y, at(x, y));
            }
        }
    };
    inside(kReach, [&](int x, int y, std::size_t i) {
        down[i] = across[i] = kBlur[0] * channel[i];
        for (int k = 1; k <= kReach; ++k) {
            down[i] += kBlur[static_cast<std::size_t>(k)] * (channel[at(x, y - k)] + channel[at(x, y + k)]);
            across[i] += kBlur[static_cast<std::size_t>(k)] * (channel[at(x - k, y)] + channel[at(x + k, y)]);
        }
    });
    std::vector<float> strength(size);
    inside(kReach, [&](int x, int y, std::size_t i) {
        for (int k = 1; k <= kReach; ++k) {
            slopeX[i] += kSlope[static_cast<std::size_t>(k)] * (down[at(x - k, y)] - down[at(x + k, y)]);
            slopeY[i] += kSlope[static_cast<std::size_t>(k)] * (across[at(x, y - k)] - across[at(x, y + k)]);
        }
        strength[i] = static_cast<float>(whole(slopeX[i]) + whole(slopeY[i]));
    });
    inside(kReach + 1, [&](int x, int y, std::size_t i) {
        const float gx = slopeX[i], gy = slopeY[i], own = strength[i];
        const auto near = [&](int dx, int dy) { return strength[at(x + dx, y + dy)]; };
        const bool level = whole(gx) >= whole(gy);
        const int most = level ? whole(own * gx) : whole(own * gy);
        bool top = false;
        if (gx * gy <= 0.0f) {
            const float sum = gx + gy;
            top = level ? whole(near(1, -1) * gy - sum * near(1, 0)) <= most && whole(near(-1, 1) * gy - sum * near(-1, 0)) <= most
                        : whole(near(1, -1) * gx - sum * near(0, -1)) <= most && whole(near(-1, 1) * gx - sum * near(0, 1)) <= most;
        } else {
            const float difference = level ? gx - gy : gy - gx;
            top = level ? whole(difference * near(1, 0) + near(1, 1) * gy) <= most && whole(difference * near(-1, 0) + near(-1, -1) * gy) <= most
                        : whole(difference * near(0, 1) + near(1, 1) * gx) <= most && whole(difference * near(0, -1) + near(-1, -1) * gx) <= most;
        }
        // The strength is kept in a byte, so one past 255 starts over.
        const auto kept = static_cast<std::uint8_t>(top ? static_cast<int>(own) : 0);
        if (static_cast<float>(kept) >= kFaintestEdge) {
            edges[i] = 1;
        }
    });
}

} // namespace

tga::Pixels pencilSketch(const tga::Pixels& picture) {
    constexpr int kEdge = 70, kPaper = 255;
    constexpr float kTone = 0.6f, kPale = 102.4f;
    tga::Pixels out = picture;
    const std::size_t size = std::size_t{picture.width} * picture.height;
    if (size == 0 || picture.rgba.size() != size * 4) {
        return out;
    }
    std::vector<std::uint8_t> edges(size);
    std::vector<float> channel(size);
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t i = 0; i < size; ++i) {
            channel[i] = picture.rgba[i * 4 + c];
        }
        addEdges(channel, static_cast<int>(picture.width), static_cast<int>(picture.height), edges);
    }
    for (std::size_t i = 0; i < size; ++i) {
        const int grey = (picture.rgba[i * 4] + picture.rgba[i * 4 + 1] + picture.rgba[i * 4 + 2]) / 3;
        const int tone = std::min(static_cast<int>(static_cast<float>(grey) * kTone + kPale), edges[i] != 0 ? kEdge : kPaper);
        std::fill_n(out.rgba.begin() + static_cast<std::ptrdiff_t>(i * 4), 3, static_cast<std::uint8_t>(tone));
        out.rgba[i * 4 + 3] = 255;
    }
    return out;
}

} // namespace ts2::content
