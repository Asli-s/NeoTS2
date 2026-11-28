#include "platform_area.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace app {

namespace {

// Quarter bits: 1 the -x quarter, 2 the +y, 4 the +x and 8 the -y.
constexpr std::uint8_t kMinusX = 1, kPlusY = 2, kPlusX = 4, kMinusY = 8, kWholeTile = 0x0F;

constexpr float f(std::int32_t v) { return static_cast<float>(v); }

} // namespace

std::array<Side, 2> sidesOf(const ts2::content::WallSegment& s) {
    const auto x0 = static_cast<std::int32_t>(std::floor(std::min(s.ax, s.bx)));
    const auto y0 = static_cast<std::int32_t>(std::floor(std::min(s.ay, s.by)));
    if (s.ay == s.by) {
        return {{{x0, y0 - 1, kPlusY}, {x0, y0, kMinusY}}};
    }
    if (s.ax == s.bx) {
        return {{{x0 - 1, y0, kPlusX}, {x0, y0, kMinusX}}};
    }
    const bool rising = (s.bx - s.ax) * (s.by - s.ay) > 0;
    return rising ? std::array<Side, 2>{{{x0, y0, kMinusY | kPlusX}, {x0, y0, kMinusX | kPlusY}}}
                  : std::array<Side, 2>{{{x0, y0, kMinusX | kMinusY}, {x0, y0, kPlusY | kPlusX}}};
}

PlatformArea PlatformArea::square(std::int32_t x0, std::int32_t y0, std::int32_t x1, std::int32_t y1) {
    PlatformArea area;
    area.a_ = {x0, y0};
    area.b_ = {x1, y1};
    return area;
}

PlatformArea PlatformArea::diamond(std::array<std::int32_t, 2> a, std::array<std::int32_t, 2> b) {
    PlatformArea area;
    area.diamond_ = true;
    area.a_ = a;
    area.b_ = b;
    // The other two tips, where diagonals from the given ones meet. The tips' parity keeps them whole.
    const std::int32_t px = (a[0] + a[1] + b[0] - b[1]) / 2, py = (a[0] + a[1] - b[0] + b[1]) / 2;
    const std::int32_t qx = (a[0] - a[1] + b[0] + b[1]) / 2;
    if (b[0] - a[0] >= b[1] - a[1]) {
        area.leftX_ = a[0], area.leftY_ = a[1], area.bottomX_ = px, area.topX_ = qx;
    } else {
        area.leftX_ = px, area.leftY_ = py, area.bottomX_ = a[0], area.topX_ = b[0];
    }
    return area;
}

std::array<std::array<std::int32_t, 2>, 4> PlatformArea::tips(std::int32_t grow) const {
    const auto& a = a_;
    const auto& b = b_;
    const std::array<std::int32_t, 2> p{(a[0] + a[1] + b[0] - b[1]) / 2, (a[0] + a[1] - b[0] + b[1]) / 2};
    const std::array<std::int32_t, 2> q{(a[0] - a[1] + b[0] + b[1]) / 2, (-a[0] + a[1] + b[0] + b[1]) / 2};
    const bool alongY = std::abs(b[0] - a[0]) < std::abs(b[1] - a[1]);
    std::array<std::array<std::int32_t, 2>, 4> t = alongY ? std::array<std::array<std::int32_t, 2>, 4>{p, a, b, q}
                                                          : std::array<std::array<std::int32_t, 2>, 4>{a, p, q, b};
    t[0][0] -= grow;
    t[1][1] -= grow;
    t[2][1] += grow;
    t[3][0] += grow;
    return t;
}

std::vector<std::array<std::int32_t, 2>> PlatformArea::cornersWithin(std::int32_t grow) const {
    const auto t = tips(grow);
    std::int32_t uLow = std::numeric_limits<std::int32_t>::max(), uHigh = std::numeric_limits<std::int32_t>::min();
    std::int32_t vLow = uLow, vHigh = uHigh, xLow = uLow, xHigh = uHigh;
    for (const auto& c : t) {
        uLow = std::min(uLow, c[0] + c[1]), uHigh = std::max(uHigh, c[0] + c[1]);
        vLow = std::min(vLow, c[0] - c[1]), vHigh = std::max(vHigh, c[0] - c[1]);
        xLow = std::min(xLow, c[0]), xHigh = std::max(xHigh, c[0]);
    }
    std::vector<std::array<std::int32_t, 2>> corners;
    for (std::int32_t x = xLow; x <= xHigh; ++x) {
        // The column's corners run between the diamond's two sides through it.
        for (std::int32_t y = std::max(uLow - x, x - vHigh); y <= std::min(uHigh - x, x - vLow); ++y) {
            const std::array<std::int32_t, 2> c{x, y};
            if (std::find(t.begin(), t.end(), c) == t.end()) {
                corners.push_back(c);
            }
        }
    }
    return corners;
}

std::vector<std::array<std::int32_t, 3>> PlatformArea::quarters() const {
    std::vector<std::array<std::int32_t, 3>> out;
    const auto add = [&](std::int32_t x, std::int32_t y, std::uint8_t mask) {
        for (std::int32_t q = 0; q < 4; ++q) {
            if ((mask >> q & 1) != 0) {
                out.push_back({x, y, q});
            }
        }
    };
    if (!diamond_) {
        for (std::int32_t x = a_[0]; x < b_[0]; ++x) {
            for (std::int32_t y = a_[1]; y < b_[1]; ++y) {
                add(x, y, kWholeTile);
            }
        }
        return out;
    }
    // Column by column from the -x tip: a half tile at each end and whole tiles between. The column's
    // ends move out until they pass the -y and +y tips, then back in.
    std::int32_t x = leftX_, low = leftY_, high = leftY_;
    while (low <= high) {
        add(x, low - 1, x < bottomX_ ? kPlusY | kPlusX : kMinusX | kPlusY);
        for (std::int32_t y = low; y < high; ++y) {
            add(x, y, kWholeTile);
        }
        add(x, high, x < topX_ ? kPlusX | kMinusY : kMinusX | kMinusY);
        ++x;
        low += x < bottomX_ ? -1 : x > bottomX_ ? 1 : 0;
        high += x < topX_ ? 1 : x > topX_ ? -1 : 0;
    }
    return out;
}

std::vector<std::array<std::int32_t, 2>> PlatformArea::topCorners() const {
    if (diamond_) {
        return cornersWithin(2);
    }
    std::vector<std::array<std::int32_t, 2>> corners;
    for (std::int32_t x = a_[0] - 1; x <= b_[0] + 1; ++x) {
        for (std::int32_t y = a_[1] - 1; y <= b_[1] + 1; ++y) {
            corners.push_back({x, y});
        }
    }
    return corners;
}

std::vector<std::array<std::int32_t, 2>> PlatformArea::checkedCorners() const {
    if (diamond_) {
        return cornersWithin(1);
    }
    std::vector<std::array<std::int32_t, 2>> corners;
    for (std::int32_t x = a_[0]; x <= b_[0]; ++x) {
        for (std::int32_t y = a_[1]; y <= b_[1]; ++y) {
            corners.push_back({x, y});
        }
    }
    return corners;
}

std::vector<ts2::content::WallSegment> PlatformArea::outline(std::int32_t storey) const {
    std::vector<ts2::content::WallSegment> edges;
    if (!diamond_) {
        for (std::int32_t x = a_[0]; x < b_[0]; ++x) {
            edges.push_back({f(x), f(a_[1]), f(x + 1), f(a_[1]), storey});
            edges.push_back({f(x), f(b_[1]), f(x + 1), f(b_[1]), storey});
        }
        for (std::int32_t y = a_[1]; y < b_[1]; ++y) {
            edges.push_back({f(a_[0]), f(y), f(a_[0]), f(y + 1), storey});
            edges.push_back({f(b_[0]), f(y), f(b_[0]), f(y + 1), storey});
        }
        return edges;
    }
    // Column by column from the -x tip, each column's lower side and then its upper side, all running
    // towards +x, until the sides meet at the +x tip.
    std::int32_t x = leftX_, low = leftY_, high = leftY_;
    while (true) {
        const std::int32_t nextLow = x < bottomX_ ? low - 1 : low + 1;
        const std::int32_t nextHigh = x < topX_ ? high + 1 : high - 1;
        edges.push_back({f(x), f(low), f(x + 1), f(nextLow), storey});
        edges.push_back({f(x), f(high), f(x + 1), f(nextHigh), storey});
        ++x;
        low = nextLow, high = nextHigh;
        if (low >= high) {
            break;
        }
    }
    return edges;
}

bool PlatformArea::contains(float x, float y) const {
    if (!diamond_) {
        return x >= f(a_[0]) && x <= f(b_[0]) && y >= f(a_[1]) && y <= f(b_[1]);
    }
    float uLow = std::numeric_limits<float>::max(), uHigh = -uLow, vLow = uLow, vHigh = -uLow;
    for (const auto& c : tips(0)) {
        uLow = std::min(uLow, f(c[0] + c[1])), uHigh = std::max(uHigh, f(c[0] + c[1]));
        vLow = std::min(vLow, f(c[0] - c[1])), vHigh = std::max(vHigh, f(c[0] - c[1]));
    }
    return x + y >= uLow && x + y <= uHigh && x - y >= vLow && x - y <= vHigh;
}

std::array<std::int32_t, 4> PlatformArea::bounds() const {
    if (!diamond_) {
        return {a_[0], a_[1], b_[0], b_[1]};
    }
    const auto t = tips(0);
    return {t[0][0], t[1][1], t[3][0], t[2][1]};
}

std::array<float, 6> PlatformArea::base() const {
    // The object axes' x and y are the grid's y and x.
    if (!diamond_) {
        return {f(a_[1]), f(a_[0]), f(b_[1] - a_[1]), 0.0f, 0.0f, f(b_[0] - a_[0])};
    }
    // From the tip furthest along the object axes' -x to the ones furthest along -y and +y.
    const auto t = tips(0);
    const auto& origin = t[1];
    return {f(origin[1]), f(origin[0]), f(t[0][1] - origin[1]), f(t[0][0] - origin[0]), f(t[3][1] - origin[1]), f(t[3][0] - origin[0])};
}

} // namespace app
