#include "game.hpp"
#include "game_shared.hpp"

#include "formats/objd.hpp"
#include "scene/roof_plan.hpp"
#include "sim/chimney_plan.hpp"
#include "sim/floor_support.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <string>

namespace app {

app::ChimneyHand::Planner Game::chimneyPlanner() {
    ChimneyHand::Planner planner;
    planner.known = [this](std::uint32_t mantle) { return chimneyObjects(mantle) != nullptr; };
    planner.plan = [this](std::uint32_t mantle, const LotLife::HandSpot& spot, bool hearth, bool joins) {
        return planChimney(mantle, spot, hearth, joins);
    };
    return planner;
}

// The first object of a name counts, as in the catalog.
void Game::readChimneyObjects() {
    std::map<std::string, std::uint32_t> named;
    const auto& fireplaces = assets_.get()->buildScripts().fireplaces;
    for (const auto& [id, f] : fireplaces) {
        for (const std::string* name : {&f.mantle, &f.chimney, &f.top, &f.topFootprint, &f.foundation}) {
            named.emplace(ts2::scene::lower(*name), 0u);
        }
    }
    auto& code = lotLife_->simulation().code();
    for (const std::uint32_t guid : code.objectTypeGuids()) {
        const auto* type = code.objectType(guid);
        if (type == nullptr ||
            (!type->definition.isMultiTileMaster() && type->definition.field(ts2::objd::field::kMultiTileMasterId) != 0)) {
            continue;
        }
        if (const auto it = named.find(ts2::scene::lower(type->definition.name)); it != named.end() && it->second == 0) {
            it->second = guid;
        }
    }
    const auto find = [&](const std::string& name) { return name.empty() ? 0u : named.at(ts2::scene::lower(name)); };
    chimneyObjects_.emplace();
    for (const auto& [id, f] : fireplaces) {
        const ChimneyObjects objects{find(f.chimney), find(f.top), find(f.topFootprint), find(f.foundation)};
        if (const std::uint32_t mantle = find(f.mantle); mantle != 0 && objects.chimney != 0 && objects.top != 0 && objects.topFootprint != 0) {
            chimneyObjects_->try_emplace(mantle, objects);
        }
    }
}

const Game::ChimneyObjects* Game::chimneyObjects(std::uint32_t mantle) {
    if (!lotLife_) {
        return nullptr;
    }
    if (!chimneyObjects_) {
        readChimneyObjects();
    }
    const auto it = chimneyObjects_->find(mantle);
    return it != chimneyObjects_->end() ? &it->second : nullptr;
}

std::optional<app::ChimneyHand::Plan> Game::planChimney(std::uint32_t mantle, const LotLife::HandSpot& spot, bool hearth, bool joins) {
    const auto* objects = chimneyObjects(mantle);
    if (objects == nullptr || !lotContent_ || !lotContent_->worldBounds || !lot_.floorHeight) {
        return std::nullopt;
    }
    const int level = spot.storey - 1;
    // The chimney of a fireplace on the top storey ends on the one above, which opens for it.
    if (level >= lotContent_->worldBounds->maxLevel && level < cheats_.highestLevel) {
        const auto before = lotContent_->worldBounds->maxLevel;
        openStoreysTo(level + 1);
        if (lotContent_->worldBounds->maxLevel != before) {
            lotShapeChanged();
        }
    }
    if (!gridSupport_ || liveColumns() != supportColumns_) {
        supportChanged();
    }
    const LotLife::HandSpot at = hearth ? spot : ChimneyHand::spotFor(spot, spot.storey);
    const auto& world = lotLife_->simulation().world();
    const ts2::scene::RoofHeights roofs(*lotContent_, assets_.get()->pagodaTuning());

    ts2::sim::ChimneySite site;
    site.level = level;
    site.highest = std::max(level, static_cast<int>(lotContent_->worldBounds->maxLevel));
    site.hearth = hearth;
    site.joins = joins;
    // The lot has x and y the other way round from the hand's spots.
    const auto tile = [](float v) { return static_cast<int>(std::floor(v)); };
    const auto platformAt = [&](int quarter) {
        const auto& region = world.platformRegion();
        return region ? region(0, tile(at.y), tile(at.x), quarter) : std::nullopt;
    };
    const std::array<int, 4> quarters{0, 1, 2, 3};
    site.onFoundation = std::ranges::all_of(quarters, [&](int quarter) { return platformAt(quarter) == 0; });
    site.heldUp = [&](int on) {
        const int x = tile(spot.y), y = tile(spot.x);
        const int quarter = ts2::sim::World::pointQuarter(spot.y - static_cast<float>(x), spot.x - static_cast<float>(y));
        return gridSupport_ && gridSupport_->heldFromBelow(on + ts2::content::groundGridLevel(*lotContent_), x - lotContent_->worldBounds->minX,
                                                           y - lotContent_->worldBounds->minY, quarter);
    };
    site.floorHeight = [&](int on) { return lot_.floorHeight(on + 1, at.y, at.x); };
    site.closed = [&](int on) {
        const auto* room = world.rooms().room(world.rooms().roomAtPosition(on, at.x, at.y));
        return (room != nullptr && room->layerRegion[1] > 0) || roofs.covers(at.y, at.x, on);
    };
    // A roof can stand on the level over the highest one.
    for (int on = 0; on <= site.highest + 1; ++on) {
        site.roofHeight = std::max(site.roofHeight, roofs.highest(at.y, at.x, on));
    }

    const auto plan = ts2::sim::planChimney(site);
    if (!plan) {
        return std::nullopt;
    }
    ChimneyHand::Plan out;
    out.below = plan->below;
    for (const auto& piece : plan->pieces) {
        std::uint32_t guid = 0;
        switch (piece.part) {
        case ts2::sim::ChimneyPart::Chimney: guid = objects->chimney; break;
        case ts2::sim::ChimneyPart::Top: guid = objects->top; break;
        case ts2::sim::ChimneyPart::TopFootprint: guid = objects->topFootprint; break;
        case ts2::sim::ChimneyPart::Foundation: guid = objects->foundation; break;
        }
        const bool shaft = piece.part == ts2::sim::ChimneyPart::Chimney || piece.part == ts2::sim::ChimneyPart::Foundation;
        LotLife::HandSpot pieceSpot = at;
        pieceSpot.storey = piece.level + 1;
        // The original doesn't look for a free tile again for a chimney that goes on from a standing one.
        out.pieces.push_back({guid, pieceSpot, static_cast<float>(piece.elevation), shaft && !joins});
    }
    return out;
}

} // namespace app
