#include "scene/part_patches.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <random>
#include <utility>

namespace ts2::scene {

namespace {

constexpr Rgb kGrey{128, 128, 128};
constexpr std::size_t kMostColours = kMostPartColours;

constexpr int kHueSide = 41;
constexpr int kLightLevels = 256;

int peakOf(const std::vector<double>& weights, int reach) {
    const int count = static_cast<int>(weights.size());
    int peak = 0;
    double best = -1;
    for (int i = 0; i < count; ++i) {
        double sum = 0;
        for (int j = std::max(0, i - reach); j <= std::min(count - 1, i + reach); ++j) {
            sum += weights[static_cast<std::size_t>(j)] * (reach + 1 - std::abs(i - j));
        }
        if (sum > best) {
            best = sum;
            peak = i;
        }
    }
    return peak;
}

std::array<int, 2> hueCell(const Lab& c) {
    constexpr float kCell = 0.04f, kDarkest = 0.15f;
    const auto cell = [&](float v) {
        return std::clamp(static_cast<int>(std::floor(v / std::max(c.l, kDarkest) / kCell + 0.5f)) + kHueSide / 2, 1, kHueSide - 2);
    };
    return {cell(c.a), cell(c.b)};
}

bool areClose(const std::array<int, 2>& a, const std::array<int, 2>& b) {
    return std::abs(a[0] - b[0]) <= 1 && std::abs(a[1] - b[1]) <= 1;
}

std::array<int, 2> commonestHue(const std::vector<Lab>& colours) {
    std::vector<double> cells(static_cast<std::size_t>(kHueSide) * kHueSide);
    const auto at = [](int x, int y) { return static_cast<std::size_t>(y) * kHueSide + static_cast<std::size_t>(x); };
    for (const Lab& c : colours) {
        const auto [x, y] = hueCell(c);
        cells[at(x, y)] += 0.25f + c.l;
    }
    std::array<int, 2> found{1, 1};
    double best = -1;
    for (int y = 1; y < kHueSide - 1; ++y) {
        for (int x = 1; x < kHueSide - 1; ++x) {
            double sum = 0;
            for (int n = 0; n < 9; ++n) {
                sum += cells[at(x + n % 3 - 1, y + n / 3 - 1)];
            }
            if (sum > best) {
                best = sum;
                found = {x, y};
            }
        }
    }
    return found;
}

Rgb mainColour(std::vector<Lab> colours) {
    constexpr int kReach = 31;
    const std::array<int, 2> hue = commonestHue(colours);
    std::erase_if(colours, [&](const Lab& c) { return !areClose(hueCell(c), hue); });
    const auto levelOf = [](const Lab& c) { return static_cast<int>(c.l * static_cast<float>(kLightLevels - 1) + 0.5f); };
    std::vector<double> levels(static_cast<std::size_t>(kLightLevels));
    for (const Lab& c : colours) {
        const float coloured = colouredness(std::hypot(c.a, c.b) / std::max(c.l, 0.05f));
        levels[static_cast<std::size_t>(levelOf(c))] += std::lerp(0.25f + c.l, 0.05f + c.l * c.l, coloured);
    }
    const int peak = peakOf(levels, kReach);
    std::erase_if(colours, [&](const Lab& c) { return std::abs(levelOf(c) - peak) > kReach; });
    if (colours.empty()) {
        return kGrey;
    }
    Lab sum;
    for (const Lab& c : colours) {
        sum = {sum.l + c.l, sum.a + c.a, sum.b + c.b};
    }
    const auto middle = colours.begin() + static_cast<std::ptrdiff_t>(colours.size() / 2);
    std::nth_element(colours.begin(), middle, colours.end(), [](const Lab& a, const Lab& b) { return a.l < b.l; });
    const float scale = sum.l > 0 ? middle->l / sum.l : 0;
    const Linear c = linearOf({middle->l, sum.a * scale, sum.b * scale});
    return {byteOf(c[0]), byteOf(c[1]), byteOf(c[2])};
}

float between(const Point& a, const Point& b, const Point& p) {
    float along = 0, all = 0;
    for (std::size_t i = 0; i < 3; ++i) {
        along += (p[i] - a[i]) * (b[i] - a[i]);
        all += (b[i] - a[i]) * (b[i] - a[i]);
    }
    return all > 0 ? std::clamp(along / all, 0.0f, 1.0f) : 0.0f;
}

struct Group {
    Point centre{};
    double size = 0;
};

void settle(std::vector<Group>& groups, const std::vector<Point>& points) {
    std::vector<Point> centres;
    for (const Group& g : groups) {
        centres.push_back(g.centre);
    }
    std::vector<std::array<double, 4>> sums(groups.size());
    for (const Point& p : points) {
        auto& sum = sums[nearestOf(centres, p)];
        for (std::size_t i = 0; i < 3; ++i) {
            sum[i] += p[i];
        }
        ++sum[3];
    }
    for (std::size_t g = 0; g < groups.size(); ++g) {
        groups[g].size = sums[g][3];
        for (std::size_t i = 0; i < 3 && sums[g][3] > 0; ++i) {
            groups[g].centre[i] = static_cast<float>(sums[g][i] / sums[g][3]);
        }
    }
}

void joinInto(std::vector<Group>& groups, std::size_t from, std::size_t to) {
    const double all = groups[from].size + groups[to].size;
    for (std::size_t i = 0; i < 3 && all > 0; ++i) {
        groups[to].centre[i] = static_cast<float>((groups[from].centre[i] * groups[from].size + groups[to].centre[i] * groups[to].size) / all);
    }
    groups[to].size = all;
    groups.erase(groups.begin() + static_cast<std::ptrdiff_t>(from));
}

std::vector<Point> groupsOf(const std::vector<Point>& points, std::optional<std::size_t> count = std::nullopt) {
    constexpr std::size_t kFirst = 8;
    constexpr int kRounds = 15;
    constexpr float kNear = 0.11f;
    constexpr double kLeast = 0.03;
    std::vector<Group> groups(1);
    settle(groups, points);
    std::vector<std::pair<float, std::uint32_t>> far(points.size());
    for (std::uint32_t i = 0; i < points.size(); ++i) {
        far[i] = {squared(points[i], groups[0].centre), i};
    }
    while (groups.size() < kFirst) {
        // Not the very farthest, which is often a stray texel.
        auto order = far;
        const auto at = order.begin() + static_cast<std::ptrdiff_t>(order.size() * 197 / 200);
        std::nth_element(order.begin(), at, order.end());
        groups.push_back({points[at->second], 0});
        for (auto& [distance, i] : far) {
            distance = std::min(distance, squared(points[i], groups.back().centre));
        }
    }
    for (int round = 0; round < kRounds; ++round) {
        settle(groups, points);
    }
    while (groups.size() > count.value_or(1)) {
        std::size_t a = 0, b = 1;
        for (std::size_t i = 0; i < groups.size(); ++i) {
            for (std::size_t j = i + 1; j < groups.size(); ++j) {
                if (squared(groups[i].centre, groups[j].centre) < squared(groups[a].centre, groups[b].centre)) {
                    a = i;
                    b = j;
                }
            }
        }
        const auto smallest = std::ranges::min_element(groups, {}, &Group::size);
        const bool small = smallest->size < kLeast * static_cast<double>(points.size());
        const bool apart = squared(groups[a].centre, groups[b].centre) >= kNear * kNear && groups.size() <= kMostColours;
        if (!count && apart && !small) {
            break;
        }
        if (small && (count || apart)) {
            a = static_cast<std::size_t>(smallest - groups.begin());
            b = a == 0 ? 1 : 0;
            for (std::size_t i = 0; i < groups.size(); ++i) {
                if (i != a && squared(groups[i].centre, smallest->centre) < squared(groups[b].centre, smallest->centre)) {
                    b = i;
                }
            }
        }
        joinInto(groups, a, b);
    }
    std::vector<Point> out;
    for (const Group& g : groups) {
        out.push_back(g.centre);
    }
    return out;
}

struct Labels {
    std::uint32_t width = 0;
    std::vector<std::uint8_t> group;
    std::vector<Point> points;
};

std::optional<std::array<std::uint8_t, 2>> shadingPair(const Labels& labels, const std::vector<Point>& centres) {
    constexpr std::ptrdiff_t kReach = 2;
    constexpr double kClear = 0.5;
    struct Meeting {
        double change = 0, count = 0;
    };
    std::array<std::array<Meeting, kMostColours>, kMostColours> meetings{};
    const auto count = static_cast<std::ptrdiff_t>(labels.group.size()), width = static_cast<std::ptrdiff_t>(labels.width);
    for (const std::ptrdiff_t step : {std::ptrdiff_t{1}, width}) {
        const auto inLine = [&](std::ptrdiff_t from, std::ptrdiff_t to) { return to >= 0 && to < count && (step != 1 || from / width == to / width); };
        for (std::ptrdiff_t at = 0; at < count; ++at) {
            if (!inLine(at, at + step)) {
                continue;
            }
            const std::uint8_t one = labels.group[static_cast<std::size_t>(at)], two = labels.group[static_cast<std::size_t>(at + step)];
            if (one == two || one == kNoPart || two == kNoPart) {
                continue;
            }
            const std::uint8_t a = std::min(one, two), b = std::max(one, two);
            float low = 1, high = 0;
            for (std::ptrdiff_t i = -kReach; i <= kReach + 1; ++i) {
                const std::ptrdiff_t beside = at + i * step;
                if (inLine(at, beside) && labels.group[static_cast<std::size_t>(beside)] != kNoPart) {
                    const float along = between(centres[a], centres[b], labels.points[static_cast<std::size_t>(beside)]);
                    low = std::min(low, along);
                    high = std::max(high, along);
                }
            }
            meetings[a][b].change += high - low;
            ++meetings[a][b].count;
        }
    }
    for (std::uint8_t a = 0; a < centres.size(); ++a) {
        for (std::uint8_t b = a + 1; b < centres.size(); ++b) {
            if (const Meeting& m = meetings[a][b]; m.count > 0 && m.change < kClear * m.count) {
                return std::array{a, b};
            }
        }
    }
    return std::nullopt;
}

std::vector<Point> samplesOf(const std::vector<Point>& points) {
    constexpr std::size_t kMost = 20000;
    if (points.size() <= kMost) {
        return points;
    }
    std::vector<Point> out;
    std::minstd_rand random(1);
    for (std::size_t i = 0; i < kMost; ++i) {
        out.push_back(points[random() % points.size()]);
    }
    return out;
}

std::vector<Point> shownColours(Labels& labels, const std::vector<std::uint32_t>& places, const std::vector<Point>& points) {
    std::vector<Point> centres = groupsOf(samplesOf(points));
    if (centres.size() == 1) {
        return centres;
    }
    std::ranges::fill(labels.group, kNoPart);
    for (std::size_t i = 0; i < places.size(); ++i) {
        labels.points[places[i]] = points[i];
        labels.group[places[i]] = static_cast<std::uint8_t>(nearestOf(centres, points[i]));
    }
    while (const auto pair = shadingPair(labels, centres)) {
        const auto [a, b] = *pair;
        std::array<double, 4> sum{};
        for (const std::uint32_t at : places) {
            std::uint8_t& group = labels.group[at];
            if (group == a || group == b) {
                for (std::size_t i = 0; i < 3; ++i) {
                    sum[i] += labels.points[at][i];
                }
                ++sum[3];
            }
            group = group == b ? a : group > b ? static_cast<std::uint8_t>(group - 1) : group;
        }
        for (std::size_t i = 0; i < 3; ++i) {
            centres[a][i] = static_cast<float>(sum[i] / sum[3]);
        }
        centres.erase(centres.begin() + b);
    }
    return centres;
}

void dropShades(const PartShading& shading, std::vector<Point>& centres) {
    constexpr double kLeastPortion = 0.1, kSecondColour = 0.0027, kThirdColour = 0.0044;
    while (centres.size() > 1) {
        const PartShading::Fit all = shading.fit(centres);
        double least = std::numeric_limits<double>::max();
        std::size_t drop = 0;
        for (std::size_t i = 0; i < centres.size(); ++i) {
            std::vector<Point> fewer = centres;
            fewer.erase(fewer.begin() + static_cast<std::ptrdiff_t>(i));
            const double worse = (shading.fit(fewer).misfit - all.misfit) / std::max(kLeastPortion, all.portion[i]);
            if (worse < least) {
                least = worse;
                drop = i;
            }
        }
        if (least > (centres.size() == 2 ? kSecondColour : kThirdColour)) {
            centres = all.middles;
            return;
        }
        centres.erase(centres.begin() + static_cast<std::ptrdiff_t>(drop));
    }
}

std::vector<Rgb> mainColours(const PartShading& shading, const std::vector<Point>& centres, const std::vector<std::uint32_t>& places,
                             const std::vector<Point>& points, const std::vector<Lab>& colours) {
    const PartShading::Fit fit = shading.fit(centres);
    std::vector<std::vector<Lab>> groups(centres.size());
    for (std::size_t i = 0; i < places.size(); ++i) {
        groups[nearestOf(centres, unshaded(points[i], shading.at(fit, places[i])))].push_back(colours[i]);
    }
    std::erase_if(groups, [](const auto& group) { return group.empty(); });
    std::ranges::stable_sort(groups, std::greater{}, &std::vector<Lab>::size);
    std::vector<Rgb> out;
    for (auto& group : groups) {
        out.push_back(mainColour(std::move(group)));
    }
    return out;
}

std::vector<Point> pointsOf(const std::vector<Lab>& colours) {
    std::vector<Point> points;
    points.reserve(colours.size());
    for (const Lab& c : colours) {
        points.push_back(pointOf(c));
    }
    return points;
}

constexpr std::size_t kFewTexels = 50;

std::vector<Rgb> coloursOf(Labels& labels, const std::vector<std::uint32_t>& places, const std::vector<Lab>& colours) {
    if (colours.size() < kFewTexels) {
        return {mainColour(colours)};
    }
    const std::vector<Point> points = pointsOf(colours);
    std::vector<Point> centres = shownColours(labels, places, points);
    if (centres.size() == 1) {
        return {mainColour(colours)};
    }
    const auto height = static_cast<std::uint32_t>(labels.group.size() / labels.width);
    const PartShading shading(labels.width, height, places, points);
    centres = shading.fit(centres).middles;
    dropShades(shading, centres);
    if (centres.size() == 1) {
        return {mainColour(colours)};
    }
    return mainColours(shading, centres, places, points, colours);
}

bool fits(const Image& picture, const PartMap& map) {
    const std::size_t count = std::size_t{picture.width} * picture.height;
    return count > 0 && picture.rgba.size() == count * 4 && map.width == picture.width && map.height == picture.height && map.part.size() == count &&
           map.covered.size() == count && (map.hole.empty() || map.hole.size() == count);
}

bool isUsed(const PartMap& map, std::size_t at) { return map.covered[at] && (map.hole.empty() || !map.hole[at]); }

Lab colourAt(const Image& picture, std::size_t at) { return labOf(&picture.rgba[at * 4]); }

} // namespace

PartColours paintedColours(const Image& picture, const PartMap& map) {
    if (!fits(picture, map)) {
        return {};
    }
    std::vector<std::vector<std::uint32_t>> places;
    for (std::size_t i = 0; i < map.part.size(); ++i) {
        const std::size_t part = map.part[i];
        if (part != kNoPart) {
            places.resize(std::max(places.size(), part + 1));
            if (isUsed(map, i)) {
                places[part].push_back(static_cast<std::uint32_t>(i));
            }
        }
    }
    PartColours out;
    Labels labels{map.width, std::vector<std::uint8_t>(map.part.size()), std::vector<Point>(map.part.size())};
    for (const auto& part : places) {
        std::vector<Lab> colours;
        for (const std::uint32_t at : part) {
            colours.push_back(colourAt(picture, at));
        }
        out.push_back(coloursOf(labels, part, colours));
    }
    return out;
}

std::vector<Rgb> partColours(const Image& picture, const PartMap& map, std::size_t part, std::size_t count) {
    if (!fits(picture, map) || part >= kNoPart) {
        return {};
    }
    std::vector<std::uint32_t> places;
    std::vector<Lab> colours;
    for (std::size_t i = 0; i < map.part.size(); ++i) {
        if (map.part[i] == part && isUsed(map, i)) {
            places.push_back(static_cast<std::uint32_t>(i));
            colours.push_back(colourAt(picture, i));
        }
    }
    const std::size_t wanted = std::clamp<std::size_t>(count, 1, kMostColours);
    if (wanted == 1 || colours.size() < kFewTexels) {
        return {mainColour(std::move(colours))};
    }
    const std::vector<Point> points = pointsOf(colours);
    const PartShading shading(map.width, map.height, places, points);
    const std::vector<Point> centres = shading.fit(groupsOf(samplesOf(points), wanted)).middles;
    std::vector<Rgb> out = mainColours(shading, centres, places, points, colours);
    for (std::size_t i = out.size(); i-- > 1;) {
        if (std::ranges::find(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(i), out[i]) != out.begin() + static_cast<std::ptrdiff_t>(i)) {
            out.erase(out.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    return out;
}

PartColours coloursWhere(const Image& picture, const PartMap& map, const PartColours& colours, const PatchMap& where) {
    PartColours out = colours;
    if (!fits(picture, map) || where.colour.size() != map.part.size()) {
        return out;
    }
    std::vector<std::vector<std::vector<Lab>>> plain, mixed;
    for (const auto& part : colours) {
        plain.emplace_back(part.size());
        mixed.emplace_back(part.size());
    }
    for (std::size_t i = 0; i < map.part.size(); ++i) {
        const std::size_t part = map.part[i], colour = where.colour[i];
        if (part < colours.size() && colour < colours[part].size() && isUsed(map, i)) {
            (where.share[i] == 255 ? plain : mixed)[part][colour].push_back(colourAt(picture, i));
        }
    }
    for (std::size_t part = 0; part < colours.size(); ++part) {
        for (std::size_t colour = 0; colour < colours[part].size(); ++colour) {
            auto& seen = plain[part][colour].empty() ? mixed[part][colour] : plain[part][colour];
            if (!seen.empty()) {
                out[part][colour] = mainColour(std::move(seen));
            }
        }
    }
    return out;
}

PatchMap patchesOf(const Image& picture, const PartMap& map, const PartColours& colours) {
    if (!fits(picture, map)) {
        return {};
    }
    const std::size_t count = map.part.size();
    PatchMap out{std::vector<std::uint8_t>(count, 0), std::vector<std::uint8_t>(count, 0), std::vector<std::uint8_t>(count, 255), std::vector<Shade>(count)};
    PartColours known = colours;
    std::vector<std::vector<Point>> centres;
    for (auto& part : known) {
        part.resize(std::min(part.size(), kMostColours));
        auto& list = centres.emplace_back();
        for (const Rgb& colour : part) {
            list.push_back(pointOf(labOf(colour.data())));
        }
    }
    const auto several = [&](std::size_t at) { return map.part[at] < centres.size() && centres[map.part[at]].size() > 1; };
    std::vector<std::vector<std::uint32_t>> places(centres.size());
    for (std::size_t at = 0; at < count; ++at) {
        if (several(at)) {
            places[map.part[at]].push_back(static_cast<std::uint32_t>(at));
        }
    }
    std::vector<Point> shown(count);
    for (std::size_t part = 0; part < places.size(); ++part) {
        // The background around a part takes its colours too, but says nothing about its shading.
        std::vector<std::uint32_t> used;
        std::vector<Point> points;
        for (const std::uint32_t at : places[part]) {
            shown[at] = pointOf(colourAt(picture, at));
            if (isUsed(map, at)) {
                used.push_back(at);
                points.push_back(shown[at]);
            }
        }
        const PartShading shading(map.width, map.height, used, points);
        const PartShading::Fit fit = shading.fit(centres[part], true);
        for (const std::uint32_t at : places[part]) {
            out.shade[at] = shading.at(fit, at);
            shown[at] = unshaded(shown[at], out.shade[at]);
            out.colour[at] = static_cast<std::uint8_t>(nearestOf(centres[part], shown[at]));
        }
    }
    const int width = static_cast<int>(map.width), height = static_cast<int>(map.height);
    const int reach = std::clamp(std::max(width, height) / 256, 2, 8);
    std::vector<std::uint8_t> beside(count, 0), near(count, 0);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const std::size_t at = static_cast<std::size_t>(y) * map.width + static_cast<std::size_t>(x);
            if (!several(at)) {
                continue;
            }
            const auto differs = [&](std::size_t next) { return map.part[next] == map.part[at] && out.colour[next] != out.colour[at]; };
            if (!(x > 0 && differs(at - 1)) && !(x + 1 < width && differs(at + 1)) && !(y > 0 && differs(at - map.width)) &&
                !(y + 1 < height && differs(at + map.width))) {
                continue;
            }
            for (int u = std::max(0, x - reach); u <= std::min(width - 1, x + reach); ++u) {
                const std::size_t to = static_cast<std::size_t>(y) * map.width + static_cast<std::size_t>(u);
                if (map.part[to] == map.part[at]) {
                    beside[to] |= static_cast<std::uint8_t>(1u << out.colour[at]);
                }
            }
        }
    }
    for (int y = 0; y < height; ++y) {
        for (int v = std::max(0, y - reach); v <= std::min(height - 1, y + reach); ++v) {
            const std::size_t from = static_cast<std::size_t>(y) * map.width, to = static_cast<std::size_t>(v) * map.width;
            for (std::size_t x = 0; x < map.width; ++x) {
                if (map.part[to + x] == map.part[from + x]) {
                    near[to + x] |= beside[from + x];
                }
            }
        }
    }
    for (std::size_t at = 0; at < count; ++at) {
        const unsigned others = near[at] & ~(1u << out.colour[at]);
        if (others == 0) {
            continue;
        }
        const auto& list = centres[map.part[at]];
        const Point& own = list[out.colour[at]];
        const Point& p = shown[at];
        float least = std::numeric_limits<float>::max();
        for (std::uint8_t i = 0; i < list.size(); ++i) {
            if ((others >> i & 1u) == 0) {
                continue;
            }
            const float along = between(own, list[i], p);
            Point on{};
            for (std::size_t k = 0; k < 3; ++k) {
                on[k] = std::lerp(own[k], list[i][k], along);
            }
            if (const float off = squared(on, p); off < least) {
                least = off;
                out.other[at] = i;
                out.share[at] = static_cast<std::uint8_t>(std::lround((1 - along) * 255));
            }
        }
    }
    return out;
}

} // namespace ts2::scene
