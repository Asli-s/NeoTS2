#include "scene/part_colour.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace ts2::scene {

namespace {

constexpr std::uint32_t kMaxSide = 16384;

constexpr float kSlack = 0.0005f;

bool inRange(const Linear& c) {
    return std::min(std::min(c[0], c[1]), c[2]) >= -kSlack && std::max(std::max(c[0], c[1]), c[2]) <= 1 + kSlack;
}

float strengthInRange(const Lab& c, float width) {
    const auto at = [&](float strength) { return linearOf({c.l, c.a * strength, c.b * strength}); };
    const float grey = c.l * c.l * c.l;
    Linear in{grey, grey, grey}, out = at(1);
    if (inRange(out)) {
        return 1;
    }
    float inside = 0, outside = 1;
    for (float next = 1 - width; outside - inside > width * 1.01f; next = (inside + outside) / 2) {
        const Linear colour = at(next);
        const bool fits = inRange(colour);
        (fits ? inside : outside) = next;
        (fits ? in : out) = colour;
    }
    float share = 1;
    for (std::size_t i = 0; i < 3; ++i) {
        if (out[i] < -kSlack || out[i] > 1 + kSlack) {
            share = std::min(share, ((out[i] < 0 ? 0.0f : 1.0f) - in[i]) / (out[i] - in[i]));
        }
    }
    return inside + (outside - inside) * std::clamp(share, 0.0f, 1.0f);
}

float colouredLight(float lightness, float reference) {
    return lightness <= reference ? lightness : reference + (lightness - reference) / 2;
}

// Pure white and pure black would leave no room for highlights and shading.
float reachableLightness(float reference, float target) {
    constexpr float kLight = 0.9f, kDark = 0.24f;
    if (target > reference) {
        return target - std::max(0.0f, target - std::max(reference, kLight)) / 2;
    }
    return target + std::max(0.0f, std::min(reference, kDark) - target) * 0.75f;
}

float recolouredLightness(float lightness, float reference, float target) {
    if (lightness <= reference) {
        if (target <= reference) {
            const float lift = 0.4f * (1 - target / reference);
            return target * std::lerp(std::pow(lightness / reference, std::sqrt(reference / target)), 1.0f, lift);
        }
        constexpr float kMostContrast = 1.6f;
        const float fall = reference - lightness, contrast = std::min(kMostContrast, target / reference);
        return target - fall * (1 + (contrast - 1) * fall / reference);
    }
    const float rise = lightness - reference;
    if (target <= reference) {
        return target + rise * std::sqrt(target / reference);
    }
    constexpr float kHighlight = 0.12f;
    const float most = std::min(kHighlight, (1 - target) * 0.7f);
    return std::max(lightness, target + most * (1 - std::exp(-rise / std::max(most, 0.001f))));
}

constexpr std::size_t kLightSteps = 4096;

struct Tone {
    float lightness = 0;
    float strength = 0;
    float strongest = 0;
    float before = 0;
    float rest = 0;
};

std::vector<Tone> tonesFor(const Lab& reference, const Lab& target, float hueA, float hueB) {
    constexpr std::size_t kStride = 16;
    constexpr float kMostRest = 1.2f, kMostStrength = 1.15f, kDarkest = 0.05f;
    const float own = std::max(reference.l, 0.001f), wanted = reachableLightness(own, target.l);
    const float strength = std::hypot(target.a, target.b), ratio = strength / std::max(target.l, kDarkest);
    const float before = std::hypot(reference.a, reference.b) / std::max(reference.l, kDarkest);
    const float quieter = std::min(1.0f, 0.35f + 0.65f * ratio / std::max(before, 0.001f));
    const float calm = std::lerp(1.0f, quieter, colouredness(before));
    const float most = strength * kMostStrength;
    const auto strongestAt = [&](float l) { return most * strengthInRange({l, hueA * most, hueB * most}, 0.01f); };
    std::array<float, kLightSteps / kStride + 1> strongest{};
    for (std::size_t i = 0; i < strongest.size(); ++i) {
        strongest[i] = strongestAt(static_cast<float>(i * kStride) / static_cast<float>(kLightSteps));
    }
    std::vector<Tone> tones(kLightSteps);
    for (std::size_t i = 0; i < kLightSteps; ++i) {
        const float l = static_cast<float>(i) / static_cast<float>(kLightSteps - 1);
        Tone& tone = tones[i];
        tone.lightness = std::clamp(recolouredLightness(l, own, wanted), 0.0f, 1.0f);
        tone.strength = ratio * colouredLight(tone.lightness, wanted);
        tone.before = before * colouredLight(l, reference.l);
        tone.rest = calm * std::min(kMostRest, tone.lightness / std::max(l, kDarkest));
        const float at = tone.lightness * static_cast<float>(strongest.size() - 1);
        const std::size_t cell = std::min(static_cast<std::size_t>(at), strongest.size() - 2);
        // The range narrows sharply beside pure blue, so the picked colour itself is not read off the table.
        const bool picked = std::abs(tone.lightness - target.l) * static_cast<float>(strongest.size()) < 1;
        const float shown = picked ? strongestAt(tone.lightness)
                                   : std::lerp(strongest[cell], strongest[cell + 1], at - static_cast<float>(cell));
        tone.strongest = shown * std::clamp(1 - 1.5f * (tone.lightness - wanted), 0.3f, 1.0f);
    }
    return tones;
}

constexpr std::size_t kBlock = 256;

struct Block {
    std::array<float, kBlock> l{}, a{}, b{};
    std::array<std::array<float, kBlock>, 3> linear{};
    std::array<std::array<std::int32_t, kBlock>, 3> steps{};
    std::array<std::array<std::uint8_t, kBlock>, 3> bytes{};

    void toBytes(std::size_t count) {
        for (std::size_t i = 0; i < count; ++i) {
            const Linear c = linearOf({l[i], a[i], b[i]});
            linear[0][i] = c[0];
            linear[1][i] = c[1];
            linear[2][i] = c[2];
        }
        for (std::size_t i = 0; i < count; ++i) {
            if (!inRange({linear[0][i], linear[1][i], linear[2][i]})) {
                const float less = strengthInRange({l[i], a[i], b[i]}, 0.125f);
                const Linear c = linearOf({l[i], a[i] * less, b[i] * less});
                linear[0][i] = c[0];
                linear[1][i] = c[1];
                linear[2][i] = c[2];
            }
        }
        const auto& table = byteTable();
        for (std::size_t channel = 0; channel < 3; ++channel) {
            for (std::size_t i = 0; i < count; ++i) {
                steps[channel][i] = byteStep(linear[channel][i]);
            }
            for (std::size_t i = 0; i < count; ++i) {
                bytes[channel][i] = table[static_cast<std::size_t>(steps[channel][i])];
            }
        }
    }
};

bool isWhole(const PartMap& map) {
    const std::size_t count = static_cast<std::size_t>(map.width) * map.height;
    return map.width > 0 && map.height > 0 && map.width <= kMaxSide && map.height <= kMaxSide && map.part.size() == count &&
           map.covered.size() == count && (map.hole.empty() || map.hole.size() == count);
}

std::optional<std::size_t> placeInOther(const PartMap& map, std::size_t at, const PartMap& other, std::size_t part) {
    struct Span {
        std::size_t from, to;
    };
    const auto spanOf = [](std::uint64_t place, std::uint32_t side, std::uint32_t otherSide) {
        const std::uint64_t from = place * otherSide / side, to = (place + 1) * otherSide / side;
        return Span{static_cast<std::size_t>(from), static_cast<std::size_t>(std::max(from + 1, to))};
    };
    const Span across = spanOf(at % map.width, map.width, other.width), down = spanOf(at / map.width, map.height, other.height);
    const auto find = [&](std::size_t beside) -> std::optional<std::size_t> {
        for (std::size_t y = down.from - std::min(down.from, beside); y < std::min<std::size_t>(down.to + beside, other.height); ++y) {
            for (std::size_t x = across.from - std::min(across.from, beside); x < std::min<std::size_t>(across.to + beside, other.width); ++x) {
                if (other.part[y * other.width + x] == part) {
                    return y * other.width + x;
                }
            }
        }
        return std::nullopt;
    };
    const auto found = find(0);
    return found ? found : find(1);
}

} // namespace

PartMap scaledMap(const PartMap& map, std::uint32_t width, std::uint32_t height) {
    if (!isWhole(map) || width == 0 || height == 0 || width > kMaxSide || height > kMaxSide) {
        return {};
    }
    if (width == map.width && height == map.height) {
        return map;
    }
    PartMap out;
    out.width = width;
    out.height = height;
    out.part.reserve(static_cast<std::size_t>(width) * height);
    out.covered.reserve(static_cast<std::size_t>(width) * height);
    const auto place = [](std::uint32_t x, std::uint32_t from, std::uint32_t to) {
        return static_cast<std::size_t>(std::uint64_t{x} * from / to);
    };
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::size_t top = place(y, map.height, height), bottom = std::max(top + 1, place(y + 1, map.height, height));
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::size_t left = place(x, map.width, width), right = std::max(left + 1, place(x + 1, map.width, width));
            std::size_t from = (top + bottom) / 2 * map.width + (left + right) / 2;
            for (std::size_t v = top; v < bottom && !map.covered[from]; ++v) {
                for (std::size_t u = left; u < right && !map.covered[from]; ++u) {
                    if (map.covered[v * map.width + u]) {
                        from = v * map.width + u;
                    }
                }
            }
            out.part.push_back(map.part[from]);
            out.covered.push_back(map.covered[from]);
            if (!map.hole.empty()) {
                out.hole.push_back(map.hole[from]);
            }
        }
    }
    return out;
}

PartRecolourer::PartRecolourer(Image original, const PartMap& map, PartColours colours, const Image* usual, const PartColours* there)
    : original_(std::move(original)), colours_(std::move(colours)) {
    original_.smallerLevels = {};
    original_.blockLevels = {};
    original_.blockFormat = 0;
    const PartMap own = scaledMap(map, original_.width, original_.height);
    if (own.part.empty() || original_.rgba.size() != own.part.size() * 4) {
        return;
    }
    if (colours_.empty()) {
        colours_ = paintedColours(original_, own);
    }
    parts_.resize(colours_.size());
    std::vector<std::vector<std::uint32_t>> places(colours_.size());
    for (std::size_t i = 0; i < own.part.size(); ++i) {
        if (own.part[i] < places.size()) {
            places[own.part[i]].push_back(static_cast<std::uint32_t>(i));
        }
    }
    const bool several = std::ranges::any_of(colours_, [](const auto& part) { return part.size() > 1; });
    const bool same = usual == nullptr || (usual->width == original_.width && usual->height == original_.height);
    const PartMap usualMap = several && !same ? scaledMap(map, usual->width, usual->height) : PartMap();
    PatchMap patches;
    if (several) {
        patches = patchesOf(usual != nullptr ? *usual : original_, same ? own : usualMap, there != nullptr ? *there : colours_);
    }
    struct Patch {
        std::uint8_t colour = 0, other = 0, share = 255;
        Shade shade;
    };
    const auto patchAt = [&](std::size_t at, std::size_t part) {
        if (!same) {
            at = placeInOther(own, at, usualMap, part).value_or(patches.colour.size());
        }
        const Patch patch = at < patches.colour.size() ? Patch{patches.colour[at], patches.other[at], patches.share[at], patches.shade[at]} : Patch{};
        return std::max(patch.colour, patch.other) < colours_[part].size() ? patch : Patch{};
    };
    for (std::size_t part = 0; part < places.size(); ++part) {
        std::vector<std::vector<Seen>> seen(colours_[part].size());
        for (std::uint32_t i = 0; i < places[part].size(); ++i) {
            const Lab c = labOf(&original_.rgba[std::size_t{places[part][i]} * 4]);
            const auto [patch, other, share, shade] = seen.size() > 1 ? patchAt(places[part][i], part) : Patch{};
            if (share == 255) {
                seen[patch].push_back({i, 255, c});
                continue;
            }
            const Lab a = labOf(colours_[part][patch].data()), b = labOf(colours_[part][other].data());
            const float with = static_cast<float>(share) / 255, without = 1 - with;
            const auto moved = [&](float by) {
                const float light = by * shade.light, hue = by * shade.hue;
                return Lab{std::clamp(c.l + light * (a.l - b.l), 0.0f, 1.0f), c.a + hue * (a.a - b.a), c.b + hue * (a.b - b.b)};
            };
            seen[patch].push_back({i, share, moved(without)});
            seen[other].push_back({i, static_cast<std::uint8_t>(255 - share), moved(-with)});
        }
        for (std::size_t patch = 0; patch < seen.size(); ++patch) {
            parts_[part].patches.push_back(texelsOf(seen[patch], places[part], colours_[part][patch]));
        }
        parts_[part].places = std::move(places[part]);
    }
}

std::vector<PartRecolourer::Texel> PartRecolourer::texelsOf(const std::vector<Seen>& seen, const std::vector<std::uint32_t>& places,
                                                            const Rgb& reference) const {
    constexpr float kDarkNoise = 0.01f, kNoiseBelow = 0.25f;
    constexpr float kMostShare = 4;
    constexpr float kOtherFrom = 0.08f, kOtherAt = 0.17f;
    const Lab own = labOf(reference.data());
    const float light = std::max(own.l, 0.05f), a = own.a / light, b = own.b / light, strength = std::hypot(a, b);
    const float coloured = colouredness(strength);
    std::vector<Texel> texels;
    texels.reserve(seen.size());
    for (const auto& [place, weight, c] : seen) {
        const float full = colouredLight(c.l, own.l);
        float share = 1;
        if (coloured > 0) {
            const float along = (c.a * a + c.b * b) / strength;
            share = std::clamp((along + kDarkNoise) / (strength * full + kDarkNoise), 0.0f, kMostShare);
            share = std::lerp(1.0f, share, coloured);
        }
        Texel texel{place, share, c.a - share * a * full, c.b - share * b * full, 0, 0, weight};
        texel.light = static_cast<std::uint16_t>(c.l * static_cast<float>(kLightSteps - 1) + 0.5f);
        const float other = std::hypot(texel.a, texel.b) / std::max(c.l, kNoiseBelow);
        texel.kept = static_cast<std::uint8_t>(std::clamp((other - kOtherFrom) / (kOtherAt - kOtherFrom), 0.0f, 1.0f) * 255 + 0.5f);
        texels.push_back(texel);
    }
    softenKept(texels, places);
    return texels;
}

void PartRecolourer::softenKept(std::vector<Texel>& texels, const std::vector<std::uint32_t>& places) const {
    if (std::none_of(texels.begin(), texels.end(), [](const Texel& t) { return t.kept > 0; })) {
        return;
    }
    constexpr int kReach = 2;
    constexpr float kFromAround = 0.6f;
    const int width = static_cast<int>(original_.width), height = static_cast<int>(original_.height);
    const auto place = [&](int x, int y) { return static_cast<std::size_t>(y) * original_.width + static_cast<std::size_t>(x); };
    std::vector<std::int16_t> kept(static_cast<std::size_t>(original_.width) * original_.height, -1);
    for (const Texel& texel : texels) {
        kept[places[texel.place]] = texel.kept;
    }
    for (Texel& texel : texels) {
        const std::uint32_t at = places[texel.place];
        const int x = static_cast<int>(at % original_.width), y = static_cast<int>(at / original_.width);
        int sum = 0, count = 0;
        for (int v = std::max(0, y - kReach); v <= std::min(height - 1, y + kReach); ++v) {
            for (int u = std::max(0, x - kReach); u <= std::min(width - 1, x + kReach); ++u) {
                const int value = kept[place(u, v)];
                sum += std::max(0, value);
                count += value >= 0;
            }
        }
        const float around = static_cast<float>(sum) / static_cast<float>(count);
        texel.kept = static_cast<std::uint8_t>(std::lerp(static_cast<float>(texel.kept), around, kFromAround) + 0.5f);
    }
}

void PartRecolourer::restore(const std::vector<std::uint32_t>& places, Image& out) const {
    for (const std::uint32_t place : places) {
        const std::size_t at = std::size_t{place} * 4;
        std::copy_n(&original_.rgba[at], 3, &out.rgba[at]);
    }
}

void PartRecolourer::addPatch(const std::vector<Texel>& texels, const Rgb& reference, const Rgb& colour, std::vector<Sum>& sums) const {
    const bool changed = colour != reference;
    const Lab own = labOf(reference.data()), target = labOf(colour.data());
    const float strength = std::hypot(target.a, target.b);
    const float hueA = strength > 0 ? target.a / strength : 0, hueB = strength > 0 ? target.b / strength : 0;
    const std::vector<Tone> tones = changed ? tonesFor(own, target, hueA, hueB) : std::vector<Tone>();
    const float ownLight = std::max(own.l, 0.05f), ownA = own.a / ownLight, ownB = own.b / ownLight;
    const auto colourOf = [&](const Texel& texel) -> Lab {
        const float l = static_cast<float>(texel.light) / static_cast<float>(kLightSteps - 1), full = texel.share * colouredLight(l, own.l);
        const Lab before{l, full * ownA + texel.a, full * ownB + texel.b};
        if (!changed || texel.kept == 255) {
            return before;
        }
        const Tone& tone = tones[texel.light];
        const float painted = std::min(texel.share * tone.strength, std::max(tone.strongest, texel.share * tone.before));
        const Lab c{tone.lightness, painted * hueA + texel.a * tone.rest, painted * hueB + texel.b * tone.rest};
        const float kept = static_cast<float>(texel.kept) / 255;
        return {std::lerp(c.l, before.l, kept), std::lerp(c.a, before.a, kept), std::lerp(c.b, before.b, kept)};
    };
    for (const Texel& texel : texels) {
        const Lab c = colourOf(texel);
        const float weight = static_cast<float>(texel.weight) / 255;
        Sum& sum = sums[texel.place];
        sum.colour = {sum.colour.l + c.l * weight, sum.colour.a + c.a * weight, sum.colour.b + c.b * weight};
        sum.changed = sum.changed || (changed && texel.kept != 255);
    }
}

void PartRecolourer::paint(std::uint8_t part, std::span<const std::optional<Rgb>> colours, Image& out) const {
    if (part >= parts_.size() || out.width != original_.width || out.height != original_.height ||
        out.rgba.size() != original_.rgba.size()) {
        return;
    }
    out.smallerLevels.clear();
    out.blockLevels.clear();
    out.blockFormat = 0;
    const Part& painted = parts_[part];
    const auto now = [&](std::size_t patch) { return patch < colours.size() ? colours[patch].value_or(colours_[part][patch]) : colours_[part][patch]; };
    bool any = false;
    for (std::size_t patch = 0; patch < painted.patches.size(); ++patch) {
        any = any || now(patch) != colours_[part][patch];
    }
    if (!any) {
        restore(painted.places, out);
        return;
    }
    std::vector<Sum> sums(painted.places.size());
    for (std::size_t patch = 0; patch < painted.patches.size(); ++patch) {
        addPatch(painted.patches[patch], colours_[part][patch], now(patch), sums);
    }
    Block block;
    for (std::size_t start = 0; start < sums.size(); start += kBlock) {
        const std::size_t count = std::min(kBlock, sums.size() - start);
        for (std::size_t i = 0; i < count; ++i) {
            const Lab& c = sums[start + i].colour;
            block.l[i] = c.l;
            block.a[i] = c.a;
            block.b[i] = c.b;
        }
        block.toBytes(count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t at = std::size_t{painted.places[start + i]} * 4;
            for (std::size_t channel = 0; channel < 3; ++channel) {
                out.rgba[at + channel] = sums[start + i].changed ? block.bytes[channel][i] : original_.rgba[at + channel];
            }
        }
    }
}

} // namespace ts2::scene
