#include "sim/chimney_plan.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::sim {

namespace {

constexpr float kStorey = 3.0f;

// The highest level held up over the mantle without a gap.
int topLevel(const ChimneySite& site) {
    int top = site.level;
    for (int level = site.level; level <= site.highest && site.heldUp(level); ++level) {
        top = level;
    }
    return top;
}

// Enough tops to end above every roof there, two at least.
int topsOver(const ChimneySite& site, int level) {
    constexpr float kFewest = 2.0f, kOverRoof = 2.0f;
    constexpr float kMost = 64.0f;  // a broken lot can have a roof at any height
    const float tops = std::max(kFewest, site.roofHeight - site.floorHeight(level) + kOverRoof);
    return static_cast<int>(std::isfinite(tops) ? std::min(tops, kMost) : kFewest);
}

bool foundationAt(const ChimneySite& site, int level) {
    constexpr float kSame = 0.001f;
    return level == 0 && level != site.level &&
           (site.onFoundation || std::abs(std::abs(site.floorHeight(1) - site.floorHeight(0)) - kStorey) > kSame);
}

// Below the mantle the shaft stops at the first room or roof.
void addShaft(ChimneyPlan& plan, const ChimneySite& site, int from) {
    const int lowest = site.hearth ? site.level + 1 : site.joins ? site.level : 0;
    int bottom = from + 1;
    while (bottom > lowest && (bottom > site.level || !site.closed(bottom - 1))) {
        --bottom;
    }
    for (int level = bottom; level <= from; ++level) {
        plan.pieces.push_back({foundationAt(site, level) ? ChimneyPart::Foundation : ChimneyPart::Chimney, level, 0});
        plan.below += level < site.level ? 1u : 0u;
    }
}

} // namespace

std::array<int, 2> chimneyOffset(std::int16_t facing) {
    switch (facing) {
    case 0: return {0, 1};
    case 2: return {-1, 0};
    case 4: return {0, -1};
    case 6: return {1, 0};
    default: return {0, 0};
    }
}

std::optional<ChimneyPlan> planChimney(const ChimneySite& site) {
    ChimneyPlan plan;
    const int top = topLevel(site);
    if (top > site.level) {
        addShaft(plan, site, top - 1);
        plan.pieces.push_back({ChimneyPart::TopFootprint, top, 0});
        for (int k = 1, tops = topsOver(site, top); k <= tops; ++k) {
            plan.pieces.push_back({ChimneyPart::Top, top, k});
        }
        return plan;
    }
    // Nothing is over the mantle, so one cap stands on the storey above.
    const float height = site.level < site.highest ? site.floorHeight(site.level + 1) - site.floorHeight(site.level) : kStorey;
    if (!site.joins && !(height >= kStorey)) {
        return std::nullopt;
    }
    addShaft(plan, site, site.level);
    if (site.level < site.highest) {
        plan.pieces.push_back({ChimneyPart::TopFootprint, site.level + 1, 0});
    } else {
        plan.pieces.push_back({ChimneyPart::Top, site.level, static_cast<int>(kStorey)});
    }
    return plan;
}

} // namespace ts2::sim
