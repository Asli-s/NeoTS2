#include "lot_casters.hpp"

#include "content/lot.hpp"
#include "diag/log.hpp"
#include "diag/timing.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <format>
#include <optional>

namespace app {

namespace {

// Sun directions closer than this are the same, as one worked out twice may differ by rounding.
constexpr float kSameSun = 1e-4f;

bool sameSun(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    return std::abs(a[0] - b[0]) < kSameSun && std::abs(a[1] - b[1]) < kSameSun && std::abs(a[2] - b[2]) < kSameSun;
}

} // namespace

LotCasters::LotCasters(std::vector<Lot> lots) : lots_(std::move(lots)) {}

void LotCasters::keep(std::uint32_t id, const std::array<float, 3>& sun, std::shared_ptr<const ts2::scene::lotshadow::Grid> grid) {
    const std::lock_guard lock(mutex_);
    kept_[id] = {sun, std::move(grid)};
}

std::shared_ptr<const ts2::scene::lotshadow::Grid> LotCasters::heightsOf(const Lot& lot, const std::array<float, 3>& sun, const ts2::content::PagodaTuning& pagodas) {
    {
        const std::lock_guard lock(mutex_);
        if (const auto kept = kept_.find(lot.id); kept != kept_.end() && sameSun(kept->second.sun, sun)) {
            return kept->second.grid;
        }
    }
    // Read outside the lock. Two threads may read the same lot at once, and the later one's is kept.
    std::shared_ptr<const ts2::scene::lotshadow::Grid> grid;
    try {
        using namespace ts2::scene;
        const auto saved = ts2::content::loadLot(lot.file);
        // Fences are coverings past 0x10000. Their height comes from their models, which are not read
        // here, so they cast nothing onto other lots until the lot itself is lit.
        const auto in = lotshadow::fromLot(saved, [](std::uint32_t covering) { return covering >= 0x10000 ? std::optional<float>(0.0f) : std::nullopt; }, pagodas);
        auto inLot = sun;
        lot.place.rigidInverse().apply(inLot.data(), false);
        grid = std::make_shared<const lotshadow::Grid>(lotshadow::heights(in, inLot));
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::format("lot shadow: a neighbor's lot can't be read and casts no shadow on others: {}", ex.what()));
        grid = std::make_shared<const ts2::scene::lotshadow::Grid>();
    }
    keep(lot.id, sun, grid);
    return grid;
}

std::vector<ts2::scene::lotshadow::Caster> LotCasters::nearLot(std::uint32_t id, const std::array<float, 3>& sun, const ts2::content::PagodaTuning& pagodas) {
    std::vector<ts2::scene::lotshadow::Caster> out;
    const auto self = std::find_if(lots_.begin(), lots_.end(), [&](const Lot& lot) { return lot.id == id; });
    if (self == lots_.end()) {
        return out;
    }
    const ts2::diag::Timer timer("lot shadow: neighbors' heights");
    const auto toSelf = self->place.rigidInverse();
    for (const Lot& lot : lots_) {
        const float dx = std::max({0.0f, lot.x0 - self->x1, self->x0 - lot.x1});
        const float dy = std::max({0.0f, lot.y0 - self->y1, self->y0 - lot.y1});
        if (lot.id == id || !(dx <= kReach && dy <= kReach)) {
            continue;
        }
        if (auto grid = heightsOf(lot, sun, pagodas); grid && grid->width > 0) {
            out.push_back({std::move(grid), (toSelf * lot.place).m});
        }
    }
    return out;
}

} // namespace app
