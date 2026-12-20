#include "scene/room_light.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

// The game works these out on the x87 in double precision and rounds to float only where it
// stores a value, so the code below does the same: double in between, float where the game
// keeps a float.

namespace ts2::scene::roomlight {

namespace {

using Color = std::array<float, 3>;

// The direction each sample's light travels, as the game stores directional lights (the
// negative ones are negated whole, so their zeros are -0).
constexpr std::array<std::array<float, 3>, 6> kDirections{
    {{1, 0, 0}, {-1, -0.0f, -0.0f}, {0, 1, 0}, {-0.0f, -1, -0.0f}, {0, 0, 1}, {-0.0f, -0.0f, -1}}};

float brightest(const Color& c) {
    return std::max({std::fabs(c[0]), std::fabs(c[1]), std::fabs(c[2])});
}

// The strongest of the first `count` directions. The first one wins a tie.
std::size_t strongest(const std::array<Color, 6>& d, std::size_t count) {
    std::size_t best = 0;
    for (std::size_t i = 1; i < count; ++i) {
        if (brightest(d[best]) < brightest(d[i])) {
            best = i;
        }
    }
    return best;
}

} // namespace

void Samples::add(Direction d, const Color& color, float w) {
    const auto i = static_cast<std::size_t>(d);
    if (i >= sum.size()) {
        return;
    }
    for (std::size_t c = 0; c < 3; ++c) {
        sum[i][c] += color[c] * w;
    }
    weight[i] += w;
}

void Samples::addFacing(float nx, float ny, const Color& color) {
    if (nx > 0) {
        add(kPlusX, color, nx);
    } else {
        add(kMinusX, color, -nx);
    }
    if (ny > 0) {
        add(kPlusY, color, ny);
    } else {
        add(kMinusY, color, -ny);
    }
}

std::array<Color, 6> Samples::averages() const {
    std::array<Color, 6> out = sum;
    for (std::size_t i = 0; i < 6; ++i) {
        if (weight[i] != 0) {
            const double scale = 1.0 / static_cast<double>(weight[i]);
            for (auto& v : out[i]) {
                v = static_cast<float>(static_cast<double>(v) * scale);
            }
        }
    }
    return out;
}

// The sum of the six samples, each channel added in the game's own order: it keeps some partial
// sums in double and stores others as floats, differently per channel.
Color average(const std::array<Color, 6>& s) {
    const float x012 = (s[0][0] + s[1][0]) + s[2][0];
    const float x = static_cast<float>(((static_cast<double>(x012) + s[3][0]) + s[4][0]) + s[5][0]);
    const float y012 = static_cast<float>((static_cast<double>(s[0][1]) + s[1][1]) + s[2][1]);
    const float y0123 = y012 + s[3][1];
    const float y = static_cast<float>((static_cast<double>(y0123) + s[4][1]) + s[5][1]);
    const float z0123 = static_cast<float>(((static_cast<double>(s[0][2]) + s[1][2]) + s[2][2]) + s[3][2]);
    const float z = (z0123 + s[4][2]) + s[5][2];
    return {x * (1.0f / 6.0f), y * (1.0f / 6.0f), z * (1.0f / 6.0f)};
}

float unlitShare(const std::array<Color, 6>& samples, const Color& color, float threshold, bool litBySource) {
    if (color[0] == 0 && color[1] == 0 && color[2] == 0) {
        return 0;  // black adds nothing
    }
    if (threshold > 0) {
        const float b = brightest(average(samples));
        if (!(b < threshold)) {
            return 0;
        }
        return static_cast<float>(1.0 - static_cast<double>(b) / static_cast<double>(threshold));
    }
    return litBySource ? 0.0f : 1.0f;
}

void addUnlitLight(std::array<Color, 6>& samples, const Color& color, float threshold, bool litBySource) {
    const float share = unlitShare(samples, color, threshold, litBySource);
    if (!(share > 0)) {
        return;
    }
    for (std::size_t i = 0; i <= static_cast<std::size_t>(kFromFloor); ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            samples[i][c] += color[c] * share;
        }
    }
}

namespace {

// The direction a side's light travels, tilted down by the slope.
std::array<float, 3> tilted(std::size_t side, float slope) {
    auto out = kDirections[side];
    out[2] -= slope;
    return out;
}

// Type 0: the floor's light with the four sides bounced, and each side with some of the floor's.
Lights fiveDirectionals(const std::array<Color, 6>& samples, const Settings& s) {
    Lights out;
    out.specular = s.specular;
    const auto light = [&](const Color& color, float strength, const std::array<float, 3>& direction) {
        out.directionals.push_back({{color[0] * strength, color[1] * strength, color[2] * strength}, direction});
    };
    Color below{};
    for (std::size_t c = 0; c < 3; ++c) {
        below[c] = (samples[0][c] + samples[1][c] + samples[2][c] + samples[3][c]) * s.bounceCrossover + samples[kFromFloor][c];
    }
    light(below, s.bounce * s.overall, kDirections[kFromFloor]);
    for (std::size_t i = 0; i < 4; ++i) {
        Color side{};
        for (std::size_t c = 0; c < 3; ++c) {
            side[c] = samples[i][c] + samples[kFromFloor][c] * s.sideCrossover;
        }
        light(side, s.overall * s.side, tilted(i, s.sideSlope));
    }
    return out;
}

// Once the strongest direction is taken, scales the brighter of the two directions across it to
// `bias`, or gives one of them some ambient when they are about as bright.
void biasAcross(std::array<Color, 6>& d, std::size_t strongest, const Color& ambient, float bias) {
    constexpr std::array<std::size_t, 6> kAcross{2, 3, 1, 0, 0, 1}, kOpposite{1, 0, 3, 2, 5, 4};
    Color& one = d[kAcross[strongest]];
    Color& other = d[kOpposite[kAcross[strongest]]];
    const float a = brightest(one), b = brightest(other);
    if (std::fabs(static_cast<double>(a) - b) < 0.01) {
        for (std::size_t c = 0; c < 3; ++c) {
            one[c] += ambient[c] * bias;
        }
        return;
    }
    const double scale = static_cast<double>(bias) / std::max(a, b);
    for (float& v : a <= b ? other : one) {
        v = static_cast<float>(v * scale);
    }
}

} // namespace

std::optional<Lights> lightsFor(const std::array<Color, 6>& samples, const Settings& s) {
    if (s.type < 0 || s.type > 8) {
        return std::nullopt;
    }
    if (s.type == 0) {
        return fiveDirectionals(samples, s);
    }
    const int count = s.type - 2;

    // Four sides, each with some of the floor's light. Then up and down, from all four sides
    // bounced plus their own sample.
    std::array<Color, 6> d{};
    for (std::size_t i = 0; i < 4; ++i) {
        for (std::size_t c = 0; c < 3; ++c) {
            d[i][c] = (samples[i][c] + samples[kFromFloor][c] * s.sideCrossover) * s.side * s.overall;
        }
    }
    for (std::size_t k = 0; k < 2; ++k) {
        for (std::size_t c = 0; c < 3; ++c) {
            const float sides = samples[0][c] + samples[1][c] + samples[2][c] + samples[3][c];
            d[4 + k][c] = (sides * s.bounceCrossover + samples[4 + k][c]) * s.bounce * s.overall;
        }
    }

    Lights out;
    out.specular = s.specular;
    if (s.type == 1) {
        out.directionals.push_back({d[kFromFloor], kDirections[kFromFloor]});
        d[kFromFloor] = d[kFromCeiling] = {0, 0, 0};
        // The game then means to blend the two darkest sides into a fourth light, but it finds one of
        // the black ones twice and drops it.
        for (int n = 0; n < 2; ++n) {
            const std::size_t i = strongest(d, 6);
            out.directionals.push_back({d[i], tilted(i, s.sideSlope)});
            d[i] = {0, 0, 0};
        }
        return out;
    }
    out.ambient = average(d);
    out.lightMapMix = s.fromLightMapMix;
    out.lightMapStrength = s.fromLightMapStrength;
    for (auto& v : d) {
        for (std::size_t c = 0; c < 3; ++c) {
            v[c] -= out.ambient[c];
        }
    }
    for (int n = 0; n < count; ++n) {
        const std::size_t i = strongest(d, count < 3 ? 4 : 6);
        Directional l;
        for (std::size_t c = 0; c < 3; ++c) {
            l.color[c] = d[i][c] * s.directionalBoost;
        }
        l.direction = i < 4 ? tilted(i, s.sideSlope) : kDirections[i];
        out.directionals.push_back(l);
        d[i] = {0, 0, 0};
        if (n == 0 && s.crossBias > 0) {
            biasAcross(d, i, out.ambient, s.crossBias);
        }
    }
    return out;
}

} // namespace ts2::scene::roomlight
