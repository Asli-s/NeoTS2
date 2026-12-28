#include "scene/part_shade.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::scene {

namespace {

// Natural logarithms.
constexpr std::size_t kLights = 16, kStrengths = 5, kShades = kLights * kStrengths;
constexpr float kLightFrom = -1.21f, kLightStep = 0.11f, kStrengthFrom = -0.9f, kStrengthStep = 0.3f;

struct Level {
    float light = 0, strength = 0;
};

using Costs = std::array<float, kShades>;

const std::array<Level, kShades> kLevels = [] {
    std::array<Level, kShades> levels{};
    for (std::size_t i = 0; i < kShades; ++i) {
        levels[i] = {kLightFrom + kLightStep * static_cast<float>(i % kLights), kStrengthFrom + kStrengthStep * static_cast<float>(i / kLights)};
    }
    return levels;
}();

float squaredOf(const Level& l) { return l.light * l.light + l.strength * l.strength; }

struct Best {
    Level level;
    float cost = 0;
};

Best bestOf(const Costs& costs, const Level& around, float hold) {
    Costs total{};
    for (std::size_t i = 0; i < kShades; ++i) {
        total[i] = costs[i] + hold * squaredOf({kLevels[i].light - around.light, kLevels[i].strength - around.strength});
    }
    const auto best = static_cast<std::size_t>(std::ranges::min_element(total) - total.begin());
    constexpr float kExact = 1e-5f;
    if (costs[best] < kExact) {
        return {kLevels[best], costs[best]};
    }
    const auto off = [&](std::size_t at, std::size_t count, std::size_t step) {
        if (at == 0 || at + 1 == count) {
            return 0.0f;
        }
        const float before = total[best - step], after = total[best + step], bend = before - 2 * total[best] + after;
        return bend > 0 ? std::clamp(0.5f * (before - after) / bend, -0.5f, 0.5f) : 0.0f;
    };
    const Level& level = kLevels[best];
    return {{level.light + kLightStep * off(best % kLights, kLights, 1), level.strength + kStrengthStep * off(best / kLights, kStrengths, kLights)},
            costs[best]};
}

std::uint32_t scattered(std::uint32_t a, std::uint32_t b) {
    std::uint32_t bits = a * 0x9E3779B1u + b * 0x85EBCA77u;
    bits = (bits ^ bits >> 15) * 0x2C1B3C6Du;
    return bits ^ bits >> 13;
}

} // namespace

std::size_t nearestOf(std::span<const Point> colours, const Point& p) {
    std::size_t nearest = 0;
    float least = squared(colours[0], p);
    for (std::size_t i = 1; i < colours.size(); ++i) {
        if (const float far = squared(colours[i], p); far < least) {
            least = far;
            nearest = i;
        }
    }
    return nearest;
}

PartShading::PartShading(std::uint32_t width, std::uint32_t height, std::span<const std::uint32_t> places, std::span<const Point> points)
    : width_(width) {
    constexpr std::uint32_t kCellsAcross = 64, kSamplesPerCell = 4;
    side_ = std::max(2u, (std::max(width, height) + kCellsAcross - 1) / kCellsAcross);
    across_ = (width + side_ - 1) / side_;
    down_ = (height + side_ - 1) / side_;
    cellAt_.assign(std::size_t{across_} * down_, kNoCell);
    const auto squareOf = [&](std::uint32_t place) { return place / width / side_ * across_ + place % width / side_; };
    std::vector<std::uint32_t> squares, counts;
    for (const std::uint32_t place : places) {
        const std::uint32_t square = squareOf(place);
        if (cellAt_[square] == kNoCell) {
            cellAt_[square] = static_cast<std::uint32_t>(squares.size());
            squares.push_back(square);
            counts.push_back(0);
        }
        ++counts[cellAt_[square]];
    }
    // The samples lie at uneven distances, as even ones could miss a colour of a regular pattern everywhere.
    std::vector<std::uint32_t> seen(counts.size());
    for (std::size_t i = 0; i < places.size(); ++i) {
        const std::uint32_t cell = cellAt_[squareOf(places[i])], each = std::max(1u, counts[cell] / kSamplesPerCell), n = seen[cell]++;
        if (n % each == scattered(cell, n / each) % each) {
            samples_.push_back({cell, points[i]});
        }
    }
    around_.resize(squares.size());
    for (std::size_t cell = 0; cell < squares.size(); ++cell) {
        const std::uint32_t x = squares[cell] % across_, y = squares[cell] / across_;
        for (std::uint32_t n = 0; n < 9; ++n) {
            const std::uint32_t u = x + n % 3, v = y + n / 3;
            const bool inside = u >= 1 && u <= across_ && v >= 1 && v <= down_;
            around_[cell][n] = inside ? cellAt_[(v - 1) * across_ + u - 1] : kNoCell;
        }
    }
}

PartShading::Fit PartShading::fit(std::span<const Point> colours, bool known) const {
    constexpr float kMostOff = 0.03f;
    constexpr float kHold = 0.02f;
    constexpr int kRounds = 5;
    const float strain = known ? 0.004f : 0.01f;
    Costs light{}, hue{}, effort{};
    for (std::size_t i = 0; i < kShades; ++i) {
        light[i] = std::exp(-kLevels[i].light);
        hue[i] = std::exp(-kLevels[i].light - kLevels[i].strength);
        effort[i] = strain * squaredOf(kLevels[i]);
    }
    std::vector<Costs> own(around_.size(), Costs{});
    std::vector<float> counts(around_.size());
    for (const auto& [cell, p] : samples_) {
        const auto [l, u, v] = p;
        Costs least;
        least.fill(kMostOff);
        for (const Point& colour : colours) {
            const float a = colour[0], b = colour[1], c = colour[2];
            for (std::size_t i = 0; i < kShades; ++i) {
                const float x = l * light[i] - a, y = u * hue[i] - b, z = v * hue[i] - c;
                const float off = x * x + y * y + z * z;
                least[i] = off < least[i] ? off : least[i];
            }
        }
        Costs& sum = own[cell];
        for (std::size_t i = 0; i < kShades; ++i) {
            sum[i] += least[i];
        }
        ++counts[cell];
    }
    constexpr std::array<float, 9> kPortions{1, 2, 1, 2, 4, 2, 1, 2, 1};
    std::vector<Costs> costs(own.size(), Costs{});
    for (std::size_t cell = 0; cell < own.size(); ++cell) {
        Costs sum{};
        float count = 0;
        for (std::size_t n = 0; n < kPortions.size(); ++n) {
            if (const std::uint32_t beside = around_[cell][n]; beside != kNoCell) {
                const Costs& from = own[beside];
                const float portion = kPortions[n];
                for (std::size_t i = 0; i < kShades; ++i) {
                    sum[i] += portion * from[i];
                }
                count += portion * counts[beside];
            }
        }
        const float each = 1 / std::max(count, 1.0f);
        for (std::size_t i = 0; i < kShades; ++i) {
            sum[i] = sum[i] * each + effort[i];
        }
        costs[cell] = sum;
    }
    std::vector<Best> found(costs.size()), before;
    for (std::size_t cell = 0; cell < costs.size(); ++cell) {
        found[cell] = bestOf(costs[cell], {}, 0);
    }
    for (int round = 0; round < kRounds; ++round) {
        before = found;
        for (std::size_t cell = 0; cell < costs.size(); ++cell) {
            Level sum;
            float count = 0;
            for (const std::uint32_t beside : around_[cell]) {
                if (beside != kNoCell && beside != cell) {
                    sum = {sum.light + before[beside].level.light, sum.strength + before[beside].level.strength};
                    ++count;
                }
            }
            if (count > 0) {
                found[cell] = bestOf(costs[cell], {sum.light / count, sum.strength / count}, kHold);
            }
        }
    }
    Fit out;
    double all = 0;
    for (std::size_t cell = 0; cell < found.size(); ++cell) {
        const auto& [level, cost] = found[cell];
        out.shades.push_back({std::exp(level.light), std::exp(level.light + level.strength)});
        out.misfit += double{cost} * counts[cell];
        all += counts[cell];
    }
    out.misfit /= std::max(all, 1.0);
    std::vector<std::array<double, 4>> sums(colours.size());
    for (const auto& [cell, point] : samples_) {
        const Point p = unshaded(point, out.shades[cell]);
        auto& sum = sums[nearestOf(colours, p)];
        for (std::size_t i = 0; i < 3; ++i) {
            sum[i] += p[i];
        }
        ++sum[3];
    }
    for (std::size_t c = 0; c < colours.size(); ++c) {
        Point middle = colours[c];
        for (std::size_t i = 0; i < 3 && sums[c][3] > 0; ++i) {
            middle[i] = static_cast<float>(sums[c][i] / sums[c][3]);
        }
        out.middles.push_back(middle);
        out.portion.push_back(sums[c][3] / std::max(all, 1.0));
    }
    return out;
}

Shade PartShading::at(const Fit& fit, std::uint32_t place) const {
    const float half = 0.5f / static_cast<float>(side_);
    const float x = static_cast<float>(place % width_) / static_cast<float>(side_) + half + 0.5f;
    const float y = static_cast<float>(place / width_) / static_cast<float>(side_) + half + 0.5f;
    const auto right = static_cast<std::uint32_t>(x), below = static_cast<std::uint32_t>(y);
    const float u = x - static_cast<float>(right), v = y - static_cast<float>(below);
    Shade sum{0, 0};
    float portions = 0;
    const auto add = [&](std::uint32_t column, std::uint32_t row, float portion) {
        if (column == 0 || row == 0 || column > across_ || row > down_) {
            return;
        }
        if (const std::uint32_t cell = cellAt_[std::size_t{row - 1} * across_ + column - 1]; cell != kNoCell) {
            sum = {sum.light + portion * fit.shades[cell].light, sum.hue + portion * fit.shades[cell].hue};
            portions += portion;
        }
    };
    add(right, below, (1 - u) * (1 - v));
    add(right + 1, below, u * (1 - v));
    add(right, below + 1, (1 - u) * v);
    add(right + 1, below + 1, u * v);
    return portions > 0 ? Shade{sum.light / portions, sum.hue / portions} : Shade{};
}

} // namespace ts2::scene
