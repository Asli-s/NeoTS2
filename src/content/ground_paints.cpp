#include "ground_paints.hpp"

#include <algorithm>
#include <string>
#include <string_view>

namespace ts2::content {

namespace {

constexpr std::array<const char*, kGroundPaints> kPaintNames{"terrain-cliff", "terrain-seabed-shallow", "terrain-seabed-deep", "terrain-beach"};
constexpr std::size_t kPaintsPerPoint = 3;
constexpr std::uint8_t kNoPaint = 0xFF;

char lowered(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

bool sameName(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) { return lowered(x) == lowered(y); });
}

} // namespace

GroundPaints::GroundPaints(Lot& lot) {
    const auto ids = open(lot, {kPaintNames.begin(), kPaintNames.end()});
    std::ranges::copy(ids, ids_.begin());
}

GroundPaints::GroundPaints(Lot& lot, const std::string& paint) {
    const auto ids = open(lot, paint.empty() ? std::vector<std::string>{} : std::vector{paint});
    if (points_ == nullptr) {
        return;
    }
    const auto& names = lot.terrainTextures->paints;
    for (std::size_t i = 0; i < kPaintNames.size(); ++i) {
        const auto at = std::ranges::find_if(names, [&](const std::string& n) { return sameName(n, kPaintNames[i]); });
        ids_[i] = at != names.end() ? static_cast<std::size_t>(at - names.begin()) : kNoId;
    }
    brush_ = ids.empty() ? kNoId : ids.front();
}

std::vector<std::size_t> GroundPaints::open(Lot& lot, const std::vector<std::string>& wanted) {
    const auto found = lot.flatGrids.find(kByteListGridInstance);
    if (!lot.terrainTextures || found == lot.flatGrids.end() || found->second.elementSize != kPaintsPerPoint) {
        return {};
    }
    auto& grid = found->second;
    auto& names = lot.terrainTextures->paints;
    std::vector<std::size_t> ids(wanted.size());
    std::size_t added = 0;
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        const auto at = std::ranges::find_if(names, [&](const std::string& n) { return sameName(n, wanted[i]); });
        ids[i] = at != names.end() ? static_cast<std::size_t>(at - names.begin()) : names.size() + added++;
    }
    // Every paint has its map in the instances before the points' own grid.
    if (names.size() + added > kByteListGridInstance - kFirstPaintMapInstance) {
        return {};
    }
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        if (ids[i] >= names.size()) {
            names.push_back(wanted[i]);
        }
    }
    for (std::size_t n = 0; n < names.size(); ++n) {
        auto [map, made] = lot.flatGrids.try_emplace(kFirstPaintMapInstance + static_cast<std::uint32_t>(n));
        if (made) {
            map->second = {grid.version, grid.width, grid.height, 1, std::vector<std::uint8_t>(static_cast<std::size_t>(grid.width) * grid.height)};
        }
        const bool fits = map->second.elementSize == 1 && map->second.width == grid.width && map->second.height == grid.height;
        maps_.push_back(fits ? &map->second.elements : nullptr);
    }
    width_ = grid.width;
    height_ = grid.height;
    points_ = &grid.elements;
    return ids;
}

bool GroundPaints::fits(std::int32_t columns, std::int32_t rows) const {
    return points_ != nullptr && columns > 0 && rows > 0 && width_ == static_cast<std::uint32_t>((columns - 1) * kPaintStepsPerTile + 1) &&
           height_ == static_cast<std::uint32_t>((rows - 1) * kPaintStepsPerTile + 1);
}

void GroundPaints::set(std::int32_t x, std::int32_t y, GroundPaint paint, std::uint8_t amount) {
    const std::size_t cell = cellAt(x, y), id = idOf(paint);
    if (amount == 0) {
        remove(cell, id);
    } else if (auto* own = strength(cell, id)) {
        listed(cell, id, *own) = amount;
    }
}

void GroundPaints::add(std::int32_t x, std::int32_t y, GroundPaint paint, std::uint8_t amount) {
    const std::size_t cell = cellAt(x, y), id = idOf(paint);
    if (auto* own = strength(cell, id)) {
        dropUnseen(cell);
        auto& now = listed(cell, id, *own);
        now = static_cast<std::uint8_t>(std::min(255, now + amount));
    }
}

void GroundPaints::evenOut(std::int32_t x, std::int32_t y) {
    const std::size_t cell = cellAt(x, y), cliff = idOf(GroundPaint::Cliff);
    int kept = 0, others = 0;
    for (std::size_t s = 0; s < kPaintsPerPoint; ++s) {
        const std::uint8_t id = slots(cell)[s];
        if (const auto* at = strength(cell, id)) {
            (id == cliff ? kept : others) += *at;
        }
    }
    const int left = std::max(0, 255 - kept);
    if (others <= left) {
        return;
    }
    for (std::size_t s = 0; s < kPaintsPerPoint; ++s) {
        const std::uint8_t id = slots(cell)[s];
        if (auto* at = strength(cell, id); at != nullptr && id != cliff) {
            *at = static_cast<std::uint8_t>(*at * left / others);
        }
    }
    dropUnseen(cell);
}

void GroundPaints::brush(std::int32_t x, std::int32_t y, std::uint8_t amount) {
    const std::size_t cell = cellAt(x, y);
    if (auto* own = strength(cell, brush_)) {
        lower(cell, brush_, 1);
        auto& now = listed(cell, brush_, *own);
        now = static_cast<std::uint8_t>(std::min(255, now + amount));
    }
}

void GroundPaints::weaken(std::int32_t x, std::int32_t y, std::uint8_t amount) {
    lower(cellAt(x, y), idOf(GroundPaint::Cliff), amount);
}

bool GroundPaints::painted(std::int32_t x, std::int32_t y) const {
    const auto point = at(x, y);
    return std::ranges::any_of(point.strengths, [](std::uint8_t s) { return s > 0; });
}

GroundPaints::Point GroundPaints::at(std::int32_t x, std::int32_t y) const {
    const std::size_t cell = cellAt(x, y);
    Point point;
    for (std::size_t s = 0; points_ != nullptr && s < kPaintsPerPoint; ++s) {
        const auto* own = strength(cell, slots(cell)[s]);
        point.paints[s] = slots(cell)[s];
        point.strengths[s] = own != nullptr ? *own : std::uint8_t{0};
    }
    return point;
}

void GroundPaints::put(std::int32_t x, std::int32_t y, const Point& point) {
    if (points_ == nullptr || x < 0 || y < 0 || static_cast<std::uint32_t>(x) >= width_ || static_cast<std::uint32_t>(y) >= height_) {
        return;
    }
    const std::size_t cell = cellAt(x, y);
    for (std::size_t s = 0; s < kPaintsPerPoint; ++s) {
        if (auto* gone = strength(cell, slots(cell)[s])) {
            *gone = 0;
        }
    }
    for (std::size_t s = 0; s < kPaintsPerPoint; ++s) {
        slots(cell)[s] = point.paints[s];
        if (auto* own = strength(cell, point.paints[s])) {
            *own = point.strengths[s];
        }
    }
}

// Takes `amount` from every paint at a point but `kept`, and drops those with nothing left.
void GroundPaints::lower(std::size_t cell, std::size_t kept, std::uint8_t amount) const {
    for (std::size_t s = kPaintsPerPoint; s-- > 0;) {
        const std::uint8_t id = slots(cell)[s];
        auto* own = strength(cell, id);
        if (id == kept || own == nullptr) {
            continue;
        }
        *own = static_cast<std::uint8_t>(*own > amount ? *own - amount : 0);
        if (*own == 0) {
            dropSlot(cell, s);
        }
    }
}

std::uint8_t* GroundPaints::strength(std::size_t cell, std::size_t id) const {
    return id < maps_.size() && maps_[id] != nullptr ? &(*maps_[id])[cell] : nullptr;
}

std::uint8_t* GroundPaints::slots(std::size_t cell) const {
    return &(*points_)[cell * kPaintsPerPoint];
}

void GroundPaints::dropSlot(std::size_t cell, std::size_t slot) const {
    auto* at = slots(cell);
    std::move(at + slot + 1, at + kPaintsPerPoint, at + slot);
    at[kPaintsPerPoint - 1] = kNoPaint;
}

void GroundPaints::dropUnseen(std::size_t cell) const {
    for (std::size_t s = kPaintsPerPoint; s-- > 0;) {
        const std::uint8_t id = slots(cell)[s];
        const auto* at = strength(cell, id);
        if (id != kNoPaint && (at == nullptr || *at == 0)) {
            dropSlot(cell, s);
        }
    }
}

void GroundPaints::remove(std::size_t cell, std::size_t id) const {
    for (std::size_t s = 0; s < kPaintsPerPoint; ++s) {
        if (slots(cell)[s] == id) {
            if (auto* at = strength(cell, id)) {
                *at = 0;
            }
            dropSlot(cell, s);
            return;
        }
    }
}

// Lists the paint at a point and returns its strength there, 0 when it is new. A point with three
// paints gives up its weakest, the last of equals.
std::uint8_t& GroundPaints::listed(std::size_t cell, std::size_t id, std::uint8_t& own) const {
    auto* at = slots(cell);
    std::size_t slot = 0;
    while (slot < kPaintsPerPoint && at[slot] != id && at[slot] != kNoPaint) {
        ++slot;
    }
    if (slot == kPaintsPerPoint) {
        const auto seen = [&](std::size_t s) {
            const auto* v = strength(cell, at[s]);
            return v != nullptr ? *v : std::uint8_t{0};
        };
        slot = kPaintsPerPoint - 1;
        for (std::size_t s = slot; s-- > 0;) {
            if (seen(s) < seen(slot)) {
                slot = s;
            }
        }
        if (auto* gone = strength(cell, at[slot])) {
            *gone = 0;
        }
    }
    if (at[slot] != id) {
        at[slot] = static_cast<std::uint8_t>(id);
        own = 0;
    }
    return own;
}

PaintsUnderfoot::PaintsUnderfoot(const Lot& lot) {
    if (!lot.terrainTextures) {
        return;
    }
    constexpr std::size_t kMostPaints = 64;  // more than a lot has maps for
    names_ = lot.terrainTextures->paints;
    names_.resize(std::min(names_.size(), kMostPaints));
    for (std::size_t n = 0; n < names_.size(); ++n) {
        const auto map = lot.flatGrids.find(kFirstPaintMapInstance + static_cast<std::uint32_t>(n));
        if (map == lot.flatGrids.end() || map->second.elementSize != 1) {
            continue;
        }
        const auto& strength = map->second;
        if (near_.empty()) {
            width_ = strength.width / kPaintStepsPerTile;
            height_ = strength.height / kPaintStepsPerTile;
            near_.resize(static_cast<std::size_t>(width_) * height_);
        }
        const std::size_t points = std::min(strength.elements.size(), static_cast<std::size_t>(strength.width) * strength.height);
        for (std::size_t i = 0; i < points; ++i) {
            if (strength.elements[i] == 0) {
                continue;
            }
            // A tile takes the points from one tile before its first corner to its far corner.
            constexpr std::size_t kSteps = kPaintStepsPerTile;
            const std::size_t px = i % strength.width, py = i / strength.width;
            const std::size_t lastX = std::min<std::size_t>(px / kSteps + 1, width_ == 0 ? 0 : width_ - 1);
            const std::size_t lastY = std::min<std::size_t>(py / kSteps + 1, height_ == 0 ? 0 : height_ - 1);
            for (std::size_t y = py <= kSteps ? 0 : (py - 1) / kSteps; y <= lastY && y < height_; ++y) {
                for (std::size_t x = px <= kSteps ? 0 : (px - 1) / kSteps; x <= lastX && x < width_; ++x) {
                    near_[y * width_ + x] |= std::uint64_t{1} << n;
                }
            }
        }
    }
    names_.push_back(lot.terrainTextures->canvas);
    for (auto& name : names_) {
        std::ranges::transform(name, name.begin(), lowered);
    }
}

std::optional<std::string> PaintsUnderfoot::sound(int x, int y, const std::map<std::string, std::string>& sounds) const {
    if (names_.empty()) {
        return std::nullopt;
    }
    if (!near_.empty()) {
        const auto column = static_cast<std::size_t>(std::clamp<std::int64_t>(x, 0, static_cast<std::int64_t>(width_) - 1));
        const auto row = static_cast<std::size_t>(std::clamp<std::int64_t>(y, 0, static_cast<std::int64_t>(height_) - 1));
        const std::uint64_t paints = near_[row * width_ + column];
        for (std::size_t n = 0; n + 1 < names_.size(); ++n) {
            if ((paints >> n & 1) != 0) {
                if (const auto found = sounds.find(names_[n]); found != sounds.end()) {
                    return found->second;
                }
            }
        }
    }
    const auto base = sounds.find(names_.back());
    return base != sounds.end() ? std::optional(base->second) : std::nullopt;
}

} // namespace ts2::content
