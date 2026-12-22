#include "ground_paints.hpp"

#include <algorithm>
#include <string>
#include <string_view>

namespace ts2::content {

namespace {

constexpr std::array<const char*, kGroundPaints> kPaintNames{"terrain-cliff", "terrain-seabed-shallow", "terrain-seabed-deep", "terrain-beach"};
constexpr std::size_t kPaintsPerPoint = 3;
constexpr std::uint8_t kNoPaint = 0xFF;

bool sameName(std::string_view a, std::string_view b) {
    const auto low = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; };
    return std::ranges::equal(a, b, [&](char x, char y) { return low(x) == low(y); });
}

} // namespace

GroundPaints::GroundPaints(Lot& lot) {
    const auto found = lot.flatGrids.find(kByteListGridInstance);
    if (!lot.terrainTextures || found == lot.flatGrids.end() || found->second.elementSize != kPaintsPerPoint) {
        return;
    }
    auto& grid = found->second;
    auto& names = lot.terrainTextures->paints;
    std::array<std::size_t, kGroundPaints> ids{};
    std::size_t added = 0;
    for (std::size_t i = 0; i < kPaintNames.size(); ++i) {
        const auto at = std::ranges::find_if(names, [&](const std::string& n) { return sameName(n, kPaintNames[i]); });
        ids[i] = at != names.end() ? static_cast<std::size_t>(at - names.begin()) : names.size() + added++;
    }
    // Every paint has its map in the instances before the points' own grid.
    if (names.size() + added > kByteListGridInstance - kFirstPaintMapInstance) {
        return;
    }
    for (std::size_t i = 0; i < kPaintNames.size(); ++i) {
        if (ids[i] >= names.size()) {
            names.emplace_back(kPaintNames[i]);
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
    ids_ = ids;
    width_ = grid.width;
    height_ = grid.height;
    points_ = &grid.elements;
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

} // namespace ts2::content
