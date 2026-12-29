#include "scene/part_looks.hpp"

#include "scene/part_shade.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <future>
#include <utility>

namespace ts2::scene {

namespace {

class Likeness {
public:
    void add(float a, float b) {
        const double x = a, y = b;
        ++count_;
        a_ += x;
        b_ += y;
        aa_ += x * x;
        bb_ += y * y;
        ab_ += x * y;
    }
    double value() const {
        constexpr double kFewTexels = 200, kFlat = 1e-7;
        if (count_ < kFewTexels) {
            return 0;
        }
        const double varies = aa_ / count_ - a_ / count_ * (a_ / count_), other = bb_ / count_ - b_ / count_ * (b_ / count_);
        return varies > kFlat && other > kFlat ? (ab_ / count_ - a_ / count_ * (b_ / count_)) / std::sqrt(varies * other) : 0;
    }

private:
    double count_ = 0, a_ = 0, b_ = 0, aa_ = 0, bb_ = 0, ab_ = 0;
};

bool isWhole(const Image& picture, const PartMap& map) {
    const std::size_t count = map.part.size();
    return count > 0 && picture.width == map.width && picture.height == map.height && std::size_t{map.width} * map.height == count &&
           picture.rgba.size() == count * 4 && map.covered.size() == count && (map.hole.empty() || map.hole.size() == count);
}

std::vector<float> edgesOf(const Image& picture, const PartMap& map) {
    const std::size_t count = map.part.size(), width = map.width;
    std::vector<float> light(count), out(count, 0.0f);
    for (std::size_t i = 0; i < count; ++i) {
        light[i] = map.part[i] != kNoPart ? labOf(&picture.rgba[i * 4]).l : 0.0f;
    }
    for (std::size_t i = 0; i + width < count; ++i) {
        if ((i + 1) % width != 0) {
            out[i] = std::hypot(light[i + 1] - light[i], light[i + width] - light[i]);
        }
    }
    return out;
}

struct Borders {
    double sharp = 0;
    double steep = 0;
    double texels = 0;
};

std::vector<Borders> bordersOf(const Image& picture, const PartMap& map, const PartColours& colours) {
    constexpr std::size_t kAround = 5;
    const PatchMap where = patchesOf(picture, map, colours);
    std::vector<std::vector<Point>> centres;
    for (const auto& part : colours) {
        auto& list = centres.emplace_back();
        for (const Rgb& colour : part) {
            list.push_back(pointOf(labOf(colour.data())));
        }
    }
    std::vector<Borders> out(colours.size());
    std::vector<double> used(colours.size(), 0.0);
    const std::size_t count = map.part.size(), width = map.width;
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t part = map.part[i];
        if (part >= colours.size() || !map.covered[i]) {
            continue;
        }
        ++used[part];
        for (const std::size_t step : {std::size_t{1}, width}) {
            const bool inPicture = step == 1 ? i % width > 0 && i % width + 2 < width : i >= width && i + 2 * width < count;
            if (!inPicture || map.part[i - step] != part || map.part[i + step] != part || map.part[i + 2 * step] != part ||
                where.colour[i] == where.colour[i + step]) {
                continue;
            }
            const Point &from = centres[part][where.colour[i]], &to = centres[part][where.colour[i + step]];
            const double all = squared(from, to);
            if (!(all > 0)) {
                continue;
            }
            const auto along = [&](std::size_t at) {
                const Point p = pointOf(labOf(&picture.rgba[at * 4]));
                double sum = 0;
                for (std::size_t k = 0; k < 3; ++k) {
                    sum += static_cast<double>((p[k] - from[k]) * (to[k] - from[k]));
                }
                return sum / all;
            };
            const double before = along(i - step), after = along(i + 2 * step);
            double low = std::min(before, after), high = std::max(before, after);
            const auto widen = [&](std::size_t at) {
                const double there = along(at);
                low = std::min(low, there);
                high = std::max(high, there);
            };
            const std::size_t line = step == 1 ? i % width : i / width, lines = step == 1 ? width : count / width;
            for (std::size_t k = 2; k <= kAround && line >= k && map.part[i - k * step] == part; ++k) {
                widen(i - k * step);
            }
            for (std::size_t k = 3; k <= kAround + 1 && line + k < lines && map.part[i + k * step] == part; ++k) {
                widen(i + k * step);
            }
            const double sharp = std::clamp(after - before, 0.0, 1.0);
            out[part].sharp += sharp;
            out[part].steep += sharp / std::max(1.0, high - low);
            ++out[part].texels;
        }
    }
    for (std::size_t part = 0; part < out.size(); ++part) {
        out[part].sharp /= std::max(out[part].texels, 1.0);
        out[part].steep /= std::max(out[part].texels, 1.0);
        out[part].texels /= std::max(used[part], 1.0);
    }
    return out;
}

std::size_t commonest(const std::vector<std::size_t>& counts) {
    std::size_t best = 0, votes = 0;
    for (const std::size_t count : counts) {
        const auto same = static_cast<std::size_t>(std::ranges::count(counts, count));
        if (same > votes || (same == votes && count > best)) {
            best = count;
            votes = same;
        }
    }
    return best;
}

bool isShading(const std::vector<Rgb>& colours, const Borders& borders) {
    constexpr double kSteep = 0.36, kSharp = 0.7;
    constexpr float kSameHue = 0.03f, kDarkest = 0.25f;
    if (colours.size() != 2 || borders.steep >= kSteep || borders.sharp >= kSharp) {
        return false;
    }
    const Lab a = labOf(colours[0].data()), b = labOf(colours[1].data());
    const float one = std::max(a.l, kDarkest), two = std::max(b.l, kDarkest);
    return std::hypot(a.a / one - b.a / two, a.b / one - b.b / two) < kSameHue;
}

std::vector<Borders> joinShading(const Image& picture, const PartMap& map, PartColours& colours) {
    if (std::ranges::none_of(colours, [](const auto& part) { return part.size() > 1; })) {
        return std::vector<Borders>(colours.size());
    }
    std::vector<Borders> borders = bordersOf(picture, map, colours);
    for (std::size_t part = 0; part < colours.size(); ++part) {
        if (isShading(colours[part], borders[part])) {
            colours[part] = partColours(picture, map, part, 1);
            borders[part] = {};
        }
    }
    return borders;
}

bool isCleaner(const Borders& borders, const Borders& than) {
    constexpr double kBetter = 0.08, kFewer = 0.5;
    return borders.sharp >= than.sharp + kBetter && borders.steep >= than.steep + kBetter && borders.texels <= than.texels * kFewer;
}

bool areApart(const std::vector<Rgb>& colours) {
    constexpr float kApart = 0.05f;
    for (std::size_t i = 0; i < colours.size(); ++i) {
        for (std::size_t j = i + 1; j < colours.size(); ++j) {
            if (squared(pointOf(labOf(colours[i].data())), pointOf(labOf(colours[j].data()))) < kApart * kApart) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

Image guidePicture(const Image& picture, std::span<const Image> others, const PartMap& map, std::span<const int> design) {
    Image out;
    out.width = picture.width;
    out.height = picture.height;
    out.rgba = picture.rgba;
    if (!isWhole(picture, map)) {
        return out;
    }
    for (std::size_t i = 0; i < map.part.size(); ++i) {
        const std::size_t part = map.part[i];
        const int from = part < design.size() ? design[part] : -1;
        if (from >= 0 && static_cast<std::size_t>(from) < others.size() && isWhole(others[static_cast<std::size_t>(from)], map)) {
            std::copy_n(others[static_cast<std::size_t>(from)].rgba.begin() + static_cast<std::ptrdiff_t>(i * 4), 4,
                        out.rgba.begin() + static_cast<std::ptrdiff_t>(i * 4));
        }
    }
    return out;
}

std::optional<std::size_t> likestDesign(const Image& picture, std::span<const Image> others) {
    constexpr double kLeast = 0.3;
    PartMap whole;
    whole.width = picture.width;
    whole.height = picture.height;
    whole.part.assign(std::size_t{picture.width} * picture.height, 0);
    whole.covered.assign(whole.part.size(), true);
    if (!isWhole(picture, whole)) {
        return std::nullopt;
    }
    const std::vector<float> edges = edgesOf(picture, whole);
    std::optional<std::size_t> found;
    double most = kLeast;
    for (std::size_t i = 0; i < others.size(); ++i) {
        if (!isWhole(others[i], whole)) {
            continue;
        }
        const std::vector<float> theirs = edgesOf(others[i], whole);
        Likeness likeness;
        for (std::size_t at = 0; at < edges.size(); ++at) {
            likeness.add(edges[at], theirs[at]);
        }
        if (const double value = likeness.value(); value > most) {
            most = value;
            found = i;
        }
    }
    return found;
}

void splitPart(const Image& picture, const PartMap& map, std::size_t part, std::size_t count, PaintGuide& guide, PartColours& own) {
    if (part >= own.size() || part >= guide.colours.size() || part >= guide.design.size()) {
        return;
    }
    const auto found = partColours(guide.picture, map, part, count);
    if (found.empty()) {
        return;
    }
    guide.colours[part] = found;
    own[part] = guide.design[part] < 0 && !guide.fromSource ? found : coloursWhere(picture, map, guide.colours, patchesOf(guide.picture, map, guide.colours))[part];
}

PaintGuide guideFrom(const Image& picture, std::span<const Image> others, const PartMap& map, PartColours& own) {
    constexpr double kSamePattern = 0.8;
    constexpr double kPainted = 0.6, kFade = 0.45, kShaded = 0.52, kNoise = 0.5;
    PaintGuide out{{}, own, std::vector<int>(own.size(), -1)};
    if (!isWhole(picture, map)) {
        return out;
    }
    const std::vector<Borders> ownBorders = joinShading(picture, map, own);
    out.colours = own;
    struct Design {
        std::vector<double> likeness;
        PartColours colours;
        std::vector<Borders> borders;
    };
    const std::vector<float> edges = edgesOf(picture, map);
    const auto shares = [&](const Design& design, std::size_t part) {
        return design.likeness[part] > kSamePattern && part < design.colours.size() && !design.colours[part].empty();
    };
    const auto study = [&](const Image& other) {
        Design design{std::vector<double>(own.size(), 0.0), {}, {}};
        if (!isWhole(other, map)) {
            return design;
        }
        const std::vector<float> theirs = edgesOf(other, map);
        std::vector<Likeness> parts(own.size());
        for (std::size_t i = 0; i + map.width + 1 < map.part.size(); ++i) {
            const std::size_t part = map.part[i];
            if (part < parts.size() && map.covered[i] && map.part[i + 1] == part && map.part[i + map.width] == part) {
                parts[part].add(edges[i], theirs[i]);
            }
        }
        std::ranges::transform(parts, design.likeness.begin(), &Likeness::value);
        if (std::ranges::any_of(design.likeness, [](double v) { return v > kSamePattern; })) {
            design.colours = paintedColours(other, map);
            design.borders = joinShading(other, map, design.colours);
        }
        return design;
    };
    std::vector<std::future<Design>> studied;
    for (const Image& other : others) {
        studied.push_back(std::async(std::launch::async, study, std::cref(other)));
    }
    std::vector<Design> designs;
    for (auto& one : studied) {
        designs.push_back(one.get());
    }
    bool any = false;
    for (std::size_t part = 0; part < own.size(); ++part) {
        std::vector<std::size_t> counts{own[part].size()};
        for (const Design& design : designs) {
            if (shares(design, part)) {
                counts.push_back(design.colours[part].size());
            }
        }
        const std::size_t count = commonest(counts);
        const bool more = count > own[part].size(), sure = count == own[part].size() || ownBorders[part].sharp > kShaded;
        double best = -1;
        for (std::size_t i = 0; i < designs.size(); ++i) {
            if (!shares(designs[i], part) || designs[i].colours[part].size() != count) {
                continue;
            }
            const Borders& borders = designs[i].borders[part];
            const bool taken = more ? borders.sharp >= kPainted && borders.steep >= kFade && borders.texels <= kNoise
                                    : !sure || (count > 1 && isCleaner(borders, ownBorders[part]));
            if (borders.sharp > best && taken) {
                best = borders.sharp;
                out.design[part] = static_cast<int>(i);
                out.colours[part] = designs[i].colours[part];
            }
        }
        any = any || out.design[part] >= 0;
    }
    out.picture = guidePicture(picture, others, map, out.design);
    if (any) {
        const PartColours seen = coloursWhere(picture, map, out.colours, patchesOf(out.picture, map, out.colours));
        for (std::size_t part = 0; part < own.size(); ++part) {
            if (out.design[part] < 0) {
                continue;
            }
            // Designs of the same shape can be painted in other places.
            if (seen[part].size() == own[part].size() && !areApart(seen[part])) {
                out.design[part] = -1;
                out.colours[part] = own[part];
            } else {
                own[part] = seen[part];
            }
        }
        out.picture = guidePicture(picture, others, map, out.design);
    }
    return out;
}

} // namespace ts2::scene
