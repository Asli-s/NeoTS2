#include "scene/pet_shape.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <numeric>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ts2::scene::pet {

namespace {

constexpr std::size_t kMaxSteps = 4096;
// A modifier moves only points (and axes) its shape moves by at least this much.
constexpr double kSmallestMove = 1e-4;

using Point = std::array<double, 3>;

std::optional<std::string> value(const std::map<std::string, std::string>& p, const std::string& key) {
    const auto it = p.find(key);
    return it == p.end() ? std::nullopt : std::optional<std::string>(it->second);
}

bool wellFormed(const Group& g) {
    return !g.ids.empty() && g.positions.size() == g.ids.size() * 3;
}

// The group of `shape` sharing the most vertex ids with `ids`, the first of equals. Null when none
// shares any.
const Group* bestGroup(const Part& shape, const std::vector<std::uint32_t>& ids) {
    const std::unordered_set<std::uint32_t> wanted(ids.begin(), ids.end());
    const Group* best = nullptr;
    std::size_t bestCount = 0;
    for (const Group& g : shape) {
        std::size_t count = 0;
        std::unordered_set<std::uint32_t> seen;
        for (const std::uint32_t id : g.ids) {
            if (wanted.contains(id) && seen.insert(id).second) {
                ++count;
            }
        }
        if (count > bestCount) {
            best = &g;
            bestCount = count;
        }
    }
    return best;
}

// Per point of `ids`, the index in `g` of the point with its id. A mesh may list an id twice in
// different places, and `first` says which one counts.
std::vector<std::optional<std::size_t>> pointsById(const Group& g, const std::vector<std::uint32_t>& ids, bool first) {
    std::unordered_map<std::uint32_t, std::size_t> at;
    for (std::size_t j = 0; j < g.ids.size(); ++j) {
        if (first) {
            at.try_emplace(g.ids[j], j);
        } else {
            at[g.ids[j]] = j;
        }
    }
    std::vector<std::optional<std::size_t>> out(ids.size());
    for (std::size_t v = 0; v < ids.size(); ++v) {
        if (const auto it = at.find(ids[v]); it != at.end()) {
            out[v] = it->second;
        }
    }
    return out;
}

Point pointAt(const std::vector<float>& v, std::size_t i) {
    return {v[i * 3], v[i * 3 + 1], v[i * 3 + 2]};
}

// The points of `shape` matched to `ids`, missing where it has no such id or is malformed.
std::vector<std::optional<Point>> shapePoints(const Part& shape, const std::vector<std::uint32_t>& ids, bool first) {
    std::vector<std::optional<Point>> out(ids.size());
    const Group* g = bestGroup(shape, ids);
    if (g == nullptr || g->positions.size() != g->ids.size() * 3) {
        return out;
    }
    const auto at = pointsById(*g, ids, first);
    for (std::size_t v = 0; v < ids.size(); ++v) {
        if (at[v]) {
            const std::size_t j = *at[v] * 3;
            out[v] = Point{g->positions[j], g->positions[j + 1], g->positions[j + 2]};
        }
    }
    return out;
}

// A region mask's weight per point of `ids`, 0 where the mask lacks the id.
std::vector<double> maskWeights(const Part& mask, const std::vector<std::uint32_t>& ids) {
    std::vector<double> out(ids.size(), 0.0);
    const Group* g = bestGroup(mask, ids);
    if (g == nullptr) {
        return out;
    }
    const auto at = pointsById(*g, ids, false);
    for (std::size_t v = 0; v < ids.size(); ++v) {
        if (at[v] && *at[v] < g->alpha.size()) {
            out[v] = g->alpha[*at[v]];
        }
    }
    return out;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// The weight of a base shape step at each point: the listed regions' masks added, at most 1. A list
// without a single usable region weighs the whole part.
std::vector<double> regionWeights(const std::string& regions, const PartShapes& shapes, const std::vector<std::uint32_t>& ids) {
    std::vector<double> out(ids.size(), 0.0);
    bool any = false;
    std::size_t start = 0;
    while (start < regions.size()) {
        const std::size_t end = std::min(regions.find(';', start), regions.size());
        const std::string name = lower(regions.substr(start, end - start));
        start = end + 1;
        const auto it = shapes.regionMasks.find(name);
        const bool passedOver = it == shapes.regionMasks.end() ? name != "tail" : it->second != nullptr && it->second->empty();
        if (passedOver) {
            continue;
        }
        any = true;
        std::vector<double> w(ids.size(), it == shapes.regionMasks.end() && shapes.isTail ? 1.0 : 0.0);
        if (it != shapes.regionMasks.end() && it->second != nullptr) {
            w = maskWeights(*it->second, ids);
        }
        for (std::size_t v = 0; v < ids.size(); ++v) {
            out[v] = std::min(1.0, out[v] + w[v]);
        }
    }
    return any ? out : std::vector<double>(ids.size(), 1.0);
}

using Turn = std::array<double, 4>;

Turn turnOf(const std::array<float, 4>& q) {
    return {q[0], q[1], q[2], q[3]};
}

// The turn `b` then `a`, made unit.
Turn product(const Turn& a, const Turn& b) {
    Turn q{a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
            a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    if (const double length = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]); length > 0) {
        for (double& x : q) {
            x /= length;
        }
    }
    return q;
}

// The turn `t` of the way from `a` to `b` the short way. Turns this close are mixed straight and not
// made unit again, so a joint keeps the small error the game leaves in it.
Turn blend(Turn a, const Turn& b, double t) {
    float cosine = static_cast<float>(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]);
    if (cosine < 0) {
        cosine = -cosine;
        for (double& x : a) {
            x = -x;
        }
    }
    double wa = 1 - t, wb = t;
    if (1 - cosine > 0.001) {
        const double angle = std::acos(static_cast<double>(cosine)), s = std::sin(angle);
        wa = std::sin((1 - t) * angle) / s;
        wb = std::sin(t * angle) / s;
    }
    return {a[0] * wa + b[0] * wb, a[1] * wa + b[1] * wb, a[2] * wa + b[2] * wb, a[3] * wa + b[3] * wb};
}

void moveJoint(JointPlace& j, const Point& move, const Turn& target, double amount) {
    for (std::size_t k = 0; k < 3; ++k) {
        j.translation[k] = static_cast<float>(j.translation[k] + move[k] * amount);
    }
    const Turn turned = blend(turnOf(j.rotation), target, amount);
    for (std::size_t k = 0; k < 4; ++k) {
        j.rotation[k] = static_cast<float>(turned[k]);
    }
}

// Whether a base shape step within `regions` moves a joint. It does so wholly or not at all, and unlike
// the masks the region's name must match in case.
bool movesJoint(const std::string& regions, std::string_view joint) {
    const std::string_view region = jointRegion(joint);
    return regions.empty() || region.empty() || regions.find(region) != std::string::npos;
}

void baseShapeJoints(Joints& joints, const Joints& target, const std::string& regions, double amount) {
    for (auto& [name, j] : joints) {
        const auto t = target.find(name);
        if (t == target.end() || !movesJoint(regions, name)) {
            continue;
        }
        Point move{};
        for (std::size_t k = 0; k < 3; ++k) {
            move[k] = static_cast<double>(t->second.translation[k]) - j.translation[k];
        }
        moveJoint(j, move, turnOf(t->second.rotation), amount);
    }
}

// `coat` is how far the coat's shape lies from the base, or empty.
void baseShapeStep(std::vector<float>& cur, const Group& base, const Step& step, const std::string& regions, const PartShapes& shapes,
                   const std::vector<Point>& coat) {
    std::vector<std::optional<Point>> target(base.ids.size());
    if (const auto it = shapes.baseShapes.find(step.target); it != shapes.baseShapes.end()) {
        target = shapePoints(*it->second.mesh, base.ids, false);
    }
    const std::vector<double> weight = regionWeights(regions, shapes, base.ids);
    for (std::size_t v = 0; v < base.ids.size(); ++v) {
        const double t = weight[v] * step.amount;
        for (std::size_t k = 0; k < 3; ++k) {
            const double p = (target[v] ? (*target[v])[k] : base.positions[v * 3 + k]) + (v < coat.size() ? coat[v][k] : 0.0);
            cur[v * 3 + k] = static_cast<float>(cur[v * 3 + k] + (p - cur[v * 3 + k]) * t);
        }
    }
}

// A modifier family worked out for a part: how far each of its two sides moves every point, by group.
struct Slider {
    using Moves = std::vector<std::vector<Point>>;
    std::array<Moves, 2> sides;
    std::array<const Joints*, 2> joints{};
    // Values below 0 take the first side and the rest the second. Otherwise the first side takes them all.
    bool split = false;
    double positiveScale = 1, negativeScale = 1;
};

// The moves of a record's shape away from the part's base. None when it moves nothing.
std::optional<Slider::Moves> movesOf(const Part& base, const Part& shape) {
    Slider::Moves out(base.size());
    bool any = false;
    for (std::size_t gi = 0; gi < base.size(); ++gi) {
        const Group& g = base[gi];
        out[gi].resize(g.positions.size() / 3);
        if (!wellFormed(g)) {
            continue;
        }
        const auto points = shapePoints(shape, g.ids, true);
        for (std::size_t v = 0; v < points.size(); ++v) {
            if (!points[v]) {
                continue;
            }
            Point d{};
            for (std::size_t k = 0; k < 3; ++k) {
                d[k] = g.positions[v * 3 + k] - (*points[v])[k];
                if (std::abs(d[k]) < kSmallestMove) {
                    d[k] = 0;
                }
            }
            if (std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) >= kSmallestMove) {
                out[gi][v] = d;
                any = true;
            }
        }
    }
    return any ? std::optional(std::move(out)) : std::nullopt;
}

Slider sliderOf(const Part& base, const std::vector<ModifierRecord>& records) {
    Slider out;
    if (records.empty()) {
        return out;
    }
    // The family's first record gives both scales.
    out.positiveScale = records.front().positiveScale;
    out.negativeScale = records.front().negativeScale;
    bool first = false, second = false;
    for (const ModifierRecord& r : records) {
        if ((first && !(r.validRange & 2)) || (second && !(r.validRange & 1))) {
            continue;
        }
        // A record without a mesh ends the reading.
        if (r.shape.mesh == nullptr) {
            return out;
        }
        auto moves = movesOf(base, *r.shape.mesh);
        if (!moves) {
            continue;
        }
        if ((r.validRange & 3) == 3) {
            out.sides = {std::move(*moves), {}};
            out.joints = {r.shape.joints, nullptr};
            return out;
        }
        const bool upper = (r.validRange & 2) != 0;
        out.sides[upper ? 1 : 0] = std::move(*moves);
        out.joints[upper ? 1 : 0] = r.shape.joints;
        (upper ? second : first) = true;
        if (first && second) {
            break;
        }
    }
    // A side that moves nothing on this part leaves the slider one-sided.
    if (second && !first) {
        out.sides[0] = std::move(out.sides[1]);
        out.joints = {out.joints[1], nullptr};
    }
    out.split = first && second;
    return out;
}

void sliderJoints(Joints& joints, const Joints& base, const Joints& shape, double amount, const std::string& regions = {}) {
    for (auto& [name, j] : joints) {
        const auto from = base.find(name);
        const auto to = shape.find(name);
        if (from == base.end() || to == shape.end() || !movesJoint(regions, name)) {
            continue;
        }
        Point move{};
        for (std::size_t k = 0; k < 3; ++k) {
            move[k] = static_cast<double>(from->second.translation[k]) - to->second.translation[k];
        }
        const auto& q = to->second.rotation;
        const Turn turn = product(turnOf(from->second.rotation), {-static_cast<double>(q[0]), -static_cast<double>(q[1]), -static_cast<double>(q[2]), q[3]});
        moveJoint(j, move, product(turn, turnOf(j.rotation)), amount);
    }
}

// How much of a side's moves a slider value adds. A ModifierAway step swaps a two-sided slider's sides
// and turns them around.
double shareOf(const Slider& s, std::size_t side, bool away, double value) {
    const double scaled = value * (value < 0 ? s.negativeScale : s.positiveScale);
    if (!s.split) {
        return side == 0 ? scaled : 0.0;
    }
    const bool upper = away ? scaled < 0 : scaled >= 0;
    if (upper != (side == 1)) {
        return 0.0;
    }
    return upper ? -scaled : scaled;
}

// A step's amount. The game's lie around 0 to 1, and a broken file's are kept from tearing the shape apart.
double amountOf(const char* text) {
    constexpr double kMost = 100;
    const double amount = std::strtod(text, nullptr);
    return std::isfinite(amount) ? std::clamp(amount, -kMost, kMost) : 0;
}

// A psdN text, "family:kind:amount". One without any colon has semicolons in their place. None when it
// can't be read.
std::optional<Step> readStep(const std::string& text) {
    const char separator = text.find(':') != std::string::npos ? ':' : ';';
    const std::size_t b = text.rfind(separator);
    const std::size_t a = b == std::string::npos || b == 0 ? std::string::npos : text.rfind(separator, b - 1);
    if (a == std::string::npos) {
        return std::nullopt;
    }
    const long kind = std::strtol(text.c_str() + a + 1, nullptr, 10);
    if (kind < 1 || kind > 4) {
        return std::nullopt;
    }
    Step step{static_cast<Step::Kind>(kind), text.substr(0, a), amountOf(text.c_str() + b + 1)};
    // This exact list of regions stands for the whole part, so a full base shape after it drops the
    // steps before it.
    if (step.kind == Step::Kind::Regions && step.target == "body;brow;eyes;cranium;snout;") {
        step.target.clear();
    }
    return step;
}

} // namespace

std::string_view jointRegion(std::string_view joint) {
    static constexpr std::pair<std::string_view, std::string_view> kRegions[] = {
        {"jaw", "snout"},
        {"jaw_grip", "snout"},           {"mouthtarget_surface", "snout"},  {"nosetarget_surface", "snout"},     {"tonguebase_grip", "snout"},
        {"behindears_surface", "cranium"}, {"headtarget_surface", "cranium"}, {"l_earbase_trans", "cranium"},      {"r_earbase_trans", "cranium"},
        {"bellytarget_surface", "body"}, {"rumptarget_surface", "body"},    {"shouldertarget_surface", "body"},
    };
    for (const auto& [name, region] : kRegions) {
        if (name == joint) {
            return region;
        }
    }
    return {};
}

Sculpt readSculpt(const std::map<std::string, std::string>& ageData) {
    Sculpt out;
    const auto count = value(ageData, "numpsd");
    const std::size_t n = count ? std::min<std::size_t>(std::strtoul(count->c_str(), nullptr, 10), kMaxSteps) : 0;
    for (std::size_t i = 0; i < n; ++i) {
        const auto text = value(ageData, "psd" + std::to_string(i));
        if (auto step = text ? readStep(*text) : std::nullopt) {
            out.steps.push_back(std::move(*step));
        }
    }
    const auto coat = value(ageData, "coatshapemod");
    const auto coatAmount = value(ageData, "coatshapemodamt");
    if (coat && coatAmount) {
        out.coatShape = *coat;
        out.coatAmount = amountOf(coatAmount->c_str());
    }
    return out;
}

Part replaySteps(const Part& base, const Sculpt& sculpt, const PartShapes& shapes, Joints* joints) {
    const std::span<const Step> steps = sculpt.steps;
    const Joints baseJoints = joints != nullptr ? *joints : Joints{};
    // A whole base shape over the whole part drops every step before it.
    std::string regions;
    std::size_t start = 0;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        if (steps[i].kind == Step::Kind::Regions) {
            regions = steps[i].target;
        } else if (steps[i].kind == Step::Kind::BaseShape && regions.empty() && steps[i].amount >= 1) {
            start = i;
        }
    }
    regions.clear();
    // Kept in single precision as in the game, since slivers of triangles take their normals from the
    // last digits.
    std::vector<std::vector<float>> cur;
    for (const Group& g : base) {
        cur.push_back(g.positions);
    }
    std::vector<std::vector<Point>> coat(base.size());
    const Joints* coatJoints = nullptr;
    double coatScale = 0;
    if (const auto records = shapes.modifiers.find(sculpt.coatShape); records != shapes.modifiers.end() && sculpt.coatAmount != 0) {
        const Slider s = sliderOf(base, records->second);
        coatScale = -sculpt.coatAmount * (sculpt.coatAmount < 0 ? s.negativeScale : s.positiveScale);
        coatJoints = s.joints[0];
        for (std::size_t gi = 0; gi < s.sides[0].size(); ++gi) {
            coat[gi] = s.sides[0][gi];
            for (Point& p : coat[gi]) {
                for (double& d : p) {
                    d *= coatScale;
                }
            }
        }
    }
    std::map<std::string, Slider> sliders;
    std::map<std::string, double> totals;
    for (const Step& step : steps.subspan(start)) {
        if (step.kind == Step::Kind::Regions) {
            regions = step.target;
            continue;
        }
        if (step.kind == Step::Kind::BaseShape) {
            // Every base shape starts the sliders again from 0.
            totals.clear();
            const auto shape = shapes.baseShapes.find(step.target);
            if (shape != shapes.baseShapes.end() && shape->second.mesh == nullptr) {
                continue;
            }
            const Joints* target = shape == shapes.baseShapes.end() ? &baseJoints : shape->second.joints;
            if (joints != nullptr && target != nullptr) {
                baseShapeJoints(*joints, *target, regions, step.amount);
            }
            if (joints != nullptr && coatJoints != nullptr) {
                sliderJoints(*joints, baseJoints, *coatJoints, coatScale * step.amount, regions);
            }
            for (std::size_t gi = 0; gi < base.size(); ++gi) {
                if (wellFormed(base[gi])) {
                    baseShapeStep(cur[gi], base[gi], step, regions, shapes, coat[gi]);
                }
            }
            continue;
        }
        const auto records = shapes.modifiers.find(step.target);
        if (records == shapes.modifiers.end()) {
            continue;
        }
        auto slider = sliders.find(step.target);
        if (slider == sliders.end()) {
            slider = sliders.emplace(step.target, sliderOf(base, records->second)).first;
        }
        const double before = totals[step.target];
        const double after = before + step.amount;
        totals[step.target] = after;
        const bool away = step.kind == Step::Kind::ModifierAway;
        const std::size_t old = shareOf(slider->second, 1, away, before) != 0 ? 1 : 0;
        for (const std::size_t side : {old, 1 - old}) {
            const double by = shareOf(slider->second, side, away, after) - shareOf(slider->second, side, away, before);
            const Slider::Moves& moves = slider->second.sides[side];
            if (by == 0) {
                continue;
            }
            if (joints != nullptr && slider->second.joints[side] != nullptr) {
                sliderJoints(*joints, baseJoints, *slider->second.joints[side], by);
            }
            for (std::size_t gi = 0; gi < moves.size(); ++gi) {
                for (std::size_t v = 0; v < moves[gi].size(); ++v) {
                    for (std::size_t k = 0; k < 3; ++k) {
                        cur[gi][v * 3 + k] = static_cast<float>(cur[gi][v * 3 + k] + moves[gi][v][k] * by);
                    }
                }
            }
        }
    }
    Part out = base;
    for (std::size_t gi = 0; gi < out.size(); ++gi) {
        out[gi].positions = std::move(cur[gi]);
    }
    return out;
}

namespace {

struct Sum {
    Point at{};
    std::size_t count = 0;
};

bool hasSeams(const Group& g) {
    return !g.seams.empty() && g.positions.size() == g.seams.size() * 3;
}

enum class Per { Corner, Point };

// The mean of `values` over every triangle corner, or every point, of every part, by seam id.
std::unordered_map<std::uint32_t, Sum> seamMeans(std::span<Part* const> parts, std::vector<float> Group::*values, Per per) {
    std::unordered_map<std::uint32_t, Sum> sums;
    for (const Part* part : parts) {
        for (const Group& g : *part) {
            if (!hasSeams(g) || (g.*values).size() != g.positions.size()) {
                continue;
            }
            const std::size_t count = per == Per::Corner ? g.indices.size() : g.seams.size();
            for (std::size_t i = 0; i < count; ++i) {
                const std::size_t v = per == Per::Corner ? g.indices[i] : i;
                if (v >= g.seams.size() || g.seams[v] == 0) {
                    continue;
                }
                Sum& s = sums[g.seams[v]];
                const Point p = pointAt(g.*values, v);
                for (std::size_t k = 0; k < 3; ++k) {
                    s.at[k] += p[k];
                }
                ++s.count;
            }
        }
    }
    for (auto& [seam, s] : sums) {
        for (double& x : s.at) {
            x /= static_cast<double>(s.count);
        }
    }
    return sums;
}

void setSeams(std::span<Part* const> parts, std::vector<float> Group::*values, Per per) {
    const auto means = seamMeans(parts, values, per);
    for (Part* part : parts) {
        for (Group& g : *part) {
            if (!hasSeams(g) || (g.*values).size() != g.positions.size()) {
                continue;
            }
            for (std::size_t v = 0; v < g.seams.size(); ++v) {
                if (const auto s = means.find(g.seams[v]); g.seams[v] != 0 && s != means.end()) {
                    std::transform(s->second.at.begin(), s->second.at.end(), (g.*values).data() + v * 3, [](double d) { return static_cast<float>(d); });
                }
            }
        }
    }
}

double dot(const Point& a, const Point& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void makeUnit(Point& p) {
    if (const double length = std::sqrt(dot(p, p)); length > 0) {
        for (double& x : p) {
            x /= length;
        }
    }
}

} // namespace

void joinOverlays(std::span<Part* const> overlays) {
    setSeams(overlays, &Group::positions, Per::Point);
    setSeams(overlays, &Group::normals, Per::Point);
}

void glueParts(std::span<Part* const> parts) {
    setSeams(parts, &Group::positions, Per::Corner);
}

void remakeNormals(std::span<Part* const> parts) {
    for (Part* part : parts) {
        for (Group& g : *part) {
            // Points with the same id share a normal. A group without ids has one for each point.
            std::vector<std::uint32_t> ids = g.ids;
            if (ids.empty()) {
                ids.resize(g.positions.size() / 3);
                std::iota(ids.begin(), ids.end(), 0u);
            }
            if (ids.empty() || g.positions.size() != ids.size() * 3) {
                continue;
            }
            std::unordered_map<std::uint32_t, Point> sums;
            for (std::size_t i = 0; i + 2 < g.indices.size(); i += 3) {
                const std::size_t a = g.indices[i], b = g.indices[i + 1], c = g.indices[i + 2];
                if (std::max({a, b, c}) >= ids.size()) {
                    continue;
                }
                const Point pa = pointAt(g.positions, a), pb = pointAt(g.positions, b), pc = pointAt(g.positions, c);
                Point u{}, w{};
                for (std::size_t k = 0; k < 3; ++k) {
                    u[k] = pa[k] - pc[k];
                    w[k] = pb[k] - pa[k];
                }
                Point n{u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0]};
                makeUnit(n);
                for (const std::size_t v : {a, b, c}) {
                    Point& sum = sums[ids[v]];
                    for (std::size_t k = 0; k < 3; ++k) {
                        sum[k] += n[k];
                    }
                }
            }
            g.normals.resize(g.positions.size());
            for (auto& [id, n] : sums) {
                makeUnit(n);
            }
            for (std::size_t v = 0; v < ids.size(); ++v) {
                if (const auto n = sums.find(ids[v]); n != sums.end()) {
                    for (std::size_t k = 0; k < 3; ++k) {
                        g.normals[v * 3 + k] = static_cast<float>(n->second[k]);
                    }
                }
            }
        }
    }
    setSeams(parts, &Group::normals, Per::Corner);
}

namespace {

// As in the game, the last one drops out even while there are fewer than `most`.
template <class T>
void keepNearest(std::vector<std::pair<double, T>>& nearest, double away, T value, std::size_t most) {
    const auto at = std::find_if(nearest.begin(), nearest.end(), [&](const auto& n) { return away < n.first; });
    if (at != nearest.end()) {
        nearest.insert(at, {away, value});
        nearest.pop_back();
    } else if (nearest.size() < most) {
        nearest.emplace_back(away, value);
    }
}

std::size_t pointCount(const Part& part) {
    return std::accumulate(part.begin(), part.end(), std::size_t{0}, [](std::size_t n, const Group& g) { return n + g.positions.size() / 3; });
}

std::vector<bool> tiedPoints(const Part& overlay, const Part& mask) {
    constexpr double kSamePlace = 1e-4;
    constexpr float kHalf = 0.5f;
    // Every point is compared with every mask point, so a broken file's mask is left out.
    constexpr std::size_t kMostPoints = 16384;
    const std::size_t count = pointCount(overlay);
    std::vector<Point> places;
    if (count <= kMostPoints && pointCount(mask) <= kMostPoints) {
        for (const Group& g : mask) {
            for (std::size_t v = 0; v < std::min(g.alpha.size(), g.positions.size() / 3); ++v) {
                if (g.alpha[v] > kHalf) {
                    places.push_back(pointAt(g.positions, v));
                }
            }
        }
    }
    if (places.empty()) {
        return std::vector<bool>(count, true);
    }
    std::vector<bool> tied;
    tied.reserve(count);
    for (const Group& g : overlay) {
        for (std::size_t v = 0; v < g.positions.size() / 3; ++v) {
            const Point p = pointAt(g.positions, v);
            tied.push_back(std::any_of(places.begin(), places.end(), [&](const Point& m) {
                return std::abs(m[0] - p[0]) < kSamePlace && std::abs(m[1] - p[1]) < kSamePlace && std::abs(m[2] - p[2]) < kSamePlace;
            }));
        }
    }
    return tied;
}

void followTiedPoints(Part& out, const Part& overlay, const std::vector<bool>& tied) {
    struct Tied {
        Point from, move;
    };
    std::vector<Tied> moved;
    std::size_t index = 0;
    for (std::size_t gi = 0; gi < overlay.size(); ++gi) {
        for (std::size_t v = 0; v < overlay[gi].positions.size() / 3; ++v) {
            if (tied[index++]) {
                const Point from = pointAt(overlay[gi].positions, v), to = pointAt(out[gi].positions, v);
                moved.push_back({from, {to[0] - from[0], to[1] - from[1], to[2] - from[2]}});
            }
        }
    }
    index = 0;
    for (Group& g : out) {
        for (std::size_t v = 0; v < g.positions.size() / 3; ++v) {
            if (tied[index++]) {
                continue;
            }
            const Point p = pointAt(g.positions, v);
            std::vector<std::pair<double, const Tied*>> nearest;
            for (const Tied& t : moved) {
                const Point d{t.from[0] - p[0], t.from[1] - p[1], t.from[2] - p[2]};
                keepNearest(nearest, static_cast<float>(dot(d, d)), &t, 5);
            }
            for (std::size_t k = 0; k < 3 && !nearest.empty(); ++k) {
                double sum = 0;
                for (const auto& [away, t] : nearest) {
                    sum += t->move[k];
                }
                g.positions[v * 3 + k] = static_cast<float>(p[k] + sum / static_cast<double>(nearest.size()));
            }
        }
    }
}

} // namespace

Part followPart(const Part& overlay, const Part& base, const Part& built, const Part& mask, bool takesNormals) {
    constexpr double kOnPart = 1e-6;  // squared distance
    constexpr double kSameWay = 0.8660254037844387;
    struct Corner {
        Point from, to, normalFrom, normalTo;
    };
    std::vector<Corner> corners;
    const auto apart = [](const std::string& name) {
        return name.starts_with("teeth") || name.starts_with("tongue") || name.starts_with("eye") || name == "leyes" || name == "reyes";
    };
    for (std::size_t gi = 0; gi < std::min(base.size(), built.size()); ++gi) {
        const Group &a = base[gi], &b = built[gi];
        if (apart(a.name) || !wellFormed(a) || a.normals.size() != a.positions.size() || b.positions.size() != a.positions.size() ||
            b.normals.size() != a.positions.size()) {
            continue;
        }
        for (std::size_t v = 0; v < a.ids.size(); ++v) {
            corners.push_back({pointAt(a.positions, v), pointAt(b.positions, v), pointAt(a.normals, v), pointAt(b.normals, v)});
        }
    }
    const std::vector<bool> tied = tiedPoints(overlay, mask);
    std::size_t index = 0;
    Part out = overlay;
    for (Group& g : out) {
        const std::size_t count = g.positions.size() / 3;
        for (std::size_t v = 0; v < count; ++v) {
            if (!tied[index++]) {
                continue;
            }
            const Point p = pointAt(g.positions, v);
            const Corner* on = nullptr;
            std::vector<std::pair<double, const Corner*>> near;
            for (const Corner& c : corners) {
                const Point d{c.from[0] - p[0], c.from[1] - p[1], c.from[2] - p[2]};
                const float away = static_cast<float>(dot(d, d));
                if (away < kOnPart) {
                    on = &c;
                    break;
                }
                keepNearest(near, away, &c, 3);
            }
            if (on != nullptr) {
                for (std::size_t k = 0; k < 3; ++k) {
                    g.positions[v * 3 + k] = static_cast<float>(on->to[k]);
                }
                if (takesNormals && g.normals.size() == g.positions.size() && dot(pointAt(g.normals, v), on->normalFrom) >= kSameWay) {
                    for (std::size_t k = 0; k < 3; ++k) {
                        g.normals[v * 3 + k] = static_cast<float>(on->normalTo[k]);
                    }
                }
                continue;
            }
            for (std::size_t k = 0; k < 3 && !near.empty(); ++k) {
                double sum = 0;
                for (const auto& [away, c] : near) {
                    sum += c->to[k] - c->from[k];
                }
                g.positions[v * 3 + k] = static_cast<float>(p[k] + sum / static_cast<double>(near.size()));
            }
        }
    }
    followTiedPoints(out, overlay, tied);
    return out;
}

} // namespace ts2::scene::pet
