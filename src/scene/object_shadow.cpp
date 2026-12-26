#include "scene/object_shadow.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string_view>

namespace ts2::scene::objectshadow {

namespace {

constexpr int kFirstPortalType = 8;  // doors, windows, stairs, modular stairs and their portals
constexpr int kLastPortalType = 12;

bool portalType(int type) {
    return type >= kFirstPortalType && type <= kLastPortalType;
}

// Flags a wall-mounted object sets for itself, which keep its shadow groups outdoors too.
bool keepsShadowGroups(const Facts& f) {
    return (f.data13 & 0x3F) != 0 && (f.data8 & 0x06) != 0;
}

// Whether a group has a name, given in lower case.
bool isNamed(const std::string& group, std::string_view name) {
    return name.size() == group.size() && std::equal(name.begin(), name.end(), group.begin(), [](char a, char b) {
               return a == std::tolower(static_cast<unsigned char>(b));
           });
}

} // namespace

bool isShadowGroup(const std::string& group) {
    return isNamed(group, "groundshadow") || wallShadowOf(group) != 0;
}

std::uint8_t wallShadowOf(const std::string& group) {
    static constexpr std::array<std::string_view, 5> kNames{"wallshadow", "northwallshadow", "southwallshadow", "eastwallshadow", "westwallshadow"};
    for (std::size_t i = 0; i < kNames.size(); ++i) {
        if (isNamed(group, kNames[i])) {
            return static_cast<std::uint8_t>(1u << i);
        }
    }
    return 0;
}

bool wallBehind(const std::array<float, 2>& low, const std::array<float, 2>& high, const std::function<bool(int x0, int y0, int x1, int y1)>& wallOn) {
    // Lots are at most 64 tiles across. A box far off one comes from a broken file.
    constexpr float kFar = 1024, kThin = 0.01f;
    for (const float v : {low[0], low[1], high[0], high[1]}) {
        if (!(std::abs(v) <= kFar)) {
            return false;
        }
    }
    const auto line = [](float v) { return static_cast<int>(std::nearbyint(v)); };
    int x0 = line(low[0]), y0 = line(low[1]), x1 = line(high[0]), y1 = line(high[1]);
    if (x0 == x1 && y0 == y1) {
        // A shadow shorter than a tile, with both ends nearest to one corner, takes the edge it lies
        // further along.
        if (std::abs(low[0] - high[0]) < kThin) {
            const bool up = std::abs(low[1] - static_cast<float>(y0)) < std::abs(high[1] - static_cast<float>(y1));
            (up ? y1 : y0) += up ? 1 : -1;
        } else if (std::abs(low[1] - high[1]) < kThin) {
            const bool up = std::abs(low[0] - static_cast<float>(x0)) < std::abs(high[0] - static_cast<float>(x1));
            (up ? x1 : x0) += up ? 1 : -1;
        } else {
            return false;
        }
    }
    if (x0 == x1) {
        for (int y = y0; y < y1; ++y) {
            if (!wallOn(x0, y, x0, y + 1)) {
                return false;
            }
        }
        return true;
    }
    // A box spanning both ways is tested along its low side.
    for (int x = x0; x < x1; ++x) {
        if (!wallOn(x, y0, x + 1, y0)) {
            return false;
        }
    }
    return true;
}

Kind requested(const Facts& f) {
    // Object data 0x44, the shadow type: 1 for none, 2 for the shadow groups, 3 for a live picture,
    // else the sun's. None hides the model's shadow groups too.
    if (portalType(f.type)) {
        if (!f.hasShadowGroups) {
            return Kind::Model;
        }
        return f.data68 == 1 ? Kind::None : Kind::Quad;
    }
    if (!f.drawable) {
        return Kind::Model;
    }
    // Objects on top of a fence and those of type 0x13 cast none.
    constexpr std::int16_t kOnFenceTop = 0x2000;
    constexpr int kNoShadowType = 0x13;
    if (f.data68 == 1 || (f.data42 & kOnFenceTop) != 0 || f.type == kNoShadowType) {
        return Kind::None;
    }
    if (keepsShadowGroups(f) || f.data68 == 2) {
        return Kind::Quad;
    }
    return f.data68 == 3 ? Kind::Live : Kind::Sun;
}

Kind resolved(Kind requested, bool outdoors, const Facts& f) {
    switch (requested) {
    case Kind::Sun:
        return outdoors ? Kind::Sun : Kind::Quad;
    case Kind::Quad:
        // Outdoors only doors, windows, stairs and wall-mounted objects keep their shadow groups.
        return outdoors && !portalType(f.type) && !keepsShadowGroups(f) ? Kind::None : Kind::Quad;
    default:
        return requested;
    }
}

int quarterOf(float fx, float fy) {
    const float dx = fx - 0.5f, dy = fy - 0.5f;
    if (std::abs(dx) >= std::abs(dy)) {
        return dx < 0 ? 0 : 2;
    }
    return dy < 0 ? 1 : 3;
}

Kind inForce(Kind kind, const Facts& facts, const Options& options) {
    if (kind == Kind::Live && !options.objects) {
        return Kind::None;
    }
    if (kind == Kind::Sun && !options.objects) {
        kind = resolved(Kind::Quad, true, facts);
    }
    return showsShadowGroups(kind) && !options.groups ? Kind::None : kind;
}

} // namespace ts2::scene::objectshadow
