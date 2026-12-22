// Build mode's garden plot tool: a drag lays a plot of garden soil on every tile of its rectangle, as
// the platform tool draws a foundation. With Ctrl held at the press it takes empty plots away instead.
#include "game.hpp"

#include "placement_errors.hpp"
#include "platform/platform.hpp"

#include "sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace app {

void Game::showPlotMarker(const std::string& name) {
    if (!lotEffectPlayer_ || name == plotMarkerName_) {
        return;
    }
    if (plotMarker_) {
        plotMarker_->stop(true);
    }
    plotMarkerName_ = name;
    plotMarker_ = lotEffectPlayer_->create(name);
    if (plotMarker_) {
        plotMarker_->start(false);
    }
}

void Game::showHiddenPlots() {
    for (const std::uint32_t plot : std::exchange(plotsHidden_, {})) {
        (void)lotLife_->handRestore(plot, 0);
    }
}

void Game::endPlotDrag() {
    plotStart_.reset();
    plotPlanned_.reset();
    plotSpots_.clear();
    plotLabels_.hide(screen_);
    if (lotLife_) {
        showHiddenPlots();
        lotLife_->setToolBox(std::nullopt);
    }
    plotsHidden_.clear();
}

void Game::stopPlotTool() {
    if (plotMarker_) {
        plotMarker_->stop(true);
        plotMarker_.reset();
    }
    plotMarkerName_.clear();
    plotCorner_.reset();
    endPlotDrag();
    if (plotTipShown_) {
        hideWorldTip();
        plotTipShown_ = false;
    }
}

void Game::updatePlotTool(std::span<const std::uint8_t> shown, const std::optional<std::array<float, 3>>& ray) {
    if (!lotLife_ || !lotContent_ || buyTool_ != app::LotUi::Tool::GardenPlot || lotUi_.mode() != app::LotUi::Mode::Build) {
        if (plotCorner_ || plotMarker_) {
            stopPlotTool();
        }
        return;
    }
    if (ray && !freeCam_) {
        if (const auto floor = app::BuyHand::floorPoint(lot_, shown, lotPicker_, orbit_.camera().eye, *ray, lot_.groundLevel, lotContent_.get(), true)) {
            const auto at = lotLife_->routePoint(floor->point);
            // The nearest tile corner, on the storey the drag started on.
            const PlatformCorner corner{static_cast<std::int32_t>(std::floor(at[0] + 0.5f)), static_cast<std::int32_t>(std::floor(at[1] + 0.5f)),
                                        plotStart_ ? plotStart_->level : floor->storey - 1};
            if (plotStart_ && plotCorner_ && corner != *plotCorner_ && audio_) {
                (void)audio_->playUi("ui_build_deck_section");
            }
            plotCorner_ = corner;
        }
    }
    if (!plotCorner_) {
        return;
    }
    if (!plotStart_) {
        plotRemove_ = ts2::platform::ctrlHeld();
    }
    const std::string marker = plotRemove_ ? "deckDrawDemolish" : "gardenPlotDrawCreate";
    showPlotMarker(plotStart_ ? marker + "Active" : marker);
    if (plotMarker_) {
        plotMarker_->place(ts2::scene::EmitterPlace::at(plotScenePoint(*plotCorner_)));
    }
    if (!plotStart_) {
        return;
    }
    if (plotPlanned_ != plotCorner_) {
        planPlots();
    }
    plotLabels_.show(screen_, plotCost_, !lotLife_->canPay(plotCost_), {}, lotMouseUi_[0], lotMouseUi_[1]);
}

std::array<float, 3> Game::plotScenePoint(const PlatformCorner& corner) const {
    return lotLife_->scenePointAt(static_cast<float>(corner.x), static_cast<float>(corner.y), corner.level + 1, lot_);
}

void Game::planPlots() {
    // The box's top stands this far above the ground storey's ground, or above a floor higher up.
    constexpr float kAboveGround = 0.35f, kAboveFloor = 0.25f, kDeep = 150.0f;
    plotPlanned_ = plotCorner_;
    plotSpots_.clear();
    plotPlaceable_ = false;
    showHiddenPlots();
    const auto& start = *plotStart_;
    const auto& end = *plotCorner_;
    const auto [lowX, highX] = std::minmax({start.x, end.x});
    const auto [lowY, highY] = std::minmax({start.y, end.y});
    const int storey = start.level + 1;
    if (highX > lowX && highY > lowY) {
        std::set<std::array<std::int32_t, 2>> planted;
        std::vector<std::uint32_t> empty;
        lotLife_->simulation().world().nextAfter(std::numeric_limits<std::int16_t>::min(), [&, x0 = lowX, x1 = highX, y0 = lowY, y1 = highY](const ts2::sim::SimObject& o) {
            if (!o.removed && o.definition.guid() == kGardenPlotGuid && o.tile && o.tile->level == storey && o.tile->x >= x0 && o.tile->x < x1 &&
                o.tile->y >= y0 && o.tile->y < y1) {
                planted.insert({o.tile->x, o.tile->y});
                empty.push_back(static_cast<std::uint32_t>(o.id));
            }
            return false;
        });
        bool ownRooms = true;
        for (std::int32_t x = lowX; x < highX && ownRooms; ++x) {
            for (std::int32_t y = lowY; y < highY && ownRooms; ++y) {
                ownRooms = lotLife_->inOwnRooms({static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, storey});
            }
        }
        if (!ownRooms) {
            plotCost_ = 0;  // outside the family's apartment nothing is planted or taken out
        } else if (plotRemove_) {
            plotCost_ = 0;
            // Plots with something growing in them, or in use, stay. The rest are gone while the drag covers them.
            std::erase_if(empty, [&](std::uint32_t plot) { return !lotLife_->handEmptyAndFree(plot); });
            for (const std::uint32_t plot : empty) {
                const auto sale = lotLife_->handSale(plot);
                if (sale && lotLife_->handKeep(plot, 0)) {
                    plotCost_ -= sale->value;
                    plotsHidden_.push_back(plot);
                }
            }
            plotPlaceable_ = true;
        } else {
            planNewPlots(planted, {lowX, lowY}, {highX, highY}, storey);
        }
        if (buildFree()) {
            plotCost_ = 0;
        }
    } else {
        plotCost_ = 0;
    }
    // BUGFIX: the original puts the top on the ground storey at one height whatever the ground's, so the
    // box is buried or floats on high and low ground. It follows the corner pressed here.
    const float ground = lot_.floorHeight ? lot_.floorHeight(storey, static_cast<float>(start.y), static_cast<float>(start.x)) : 0.0f;
    lotLife_->setToolBox(LotLife::ToolBox{static_cast<float>(lowX), static_cast<float>(lowY), static_cast<float>(highX - lowX), 0.0f, 0.0f,
                                          static_cast<float>(highY - lowY), start.level == 0 ? ground - kDeep : ground,
                                          ground + (start.level == 0 ? kAboveGround : kAboveFloor), storey, plotPlaceable_});
}

void Game::planNewPlots(const std::set<std::array<std::int32_t, 2>>& planted, const std::array<std::int32_t, 2>& low,
                        const std::array<std::int32_t, 2>& high, int storey) {
    const auto tester = lotLife_->handCreate(kGardenPlotGuid);
    if (!tester) {
        return;
    }
    // A tile with a plot is passed over, but one where none can go refuses the whole rectangle, whose
    // label keeps the last price.
    plotPlaceable_ = true;
    for (std::int32_t x = low[0]; x < high[0] && plotPlaceable_; ++x) {
        for (std::int32_t y = low[1]; y < high[1] && plotPlaceable_; ++y) {
            if (planted.contains({x, y})) {
                continue;
            }
            const LotLife::HandSpot spot{static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, storey, 0};
            plotPlaceable_ = !lotLife_->handPlaceRefusal(*tester, spot);
            plotSpots_.push_back(spot);
        }
    }
    if (plotPlaceable_) {
        plotCost_ = static_cast<std::int32_t>(plotSpots_.size()) * lotLife_->handPurchasePrice(*tester);
    }
    lotLife_->handDrop(*tester);
}

void Game::plotButton(bool down) {
    if (!lotLife_ || !lotContent_ || !plotCorner_) {
        return;
    }
    const auto poof = [&] {
        if (auto dust = lotEffectPlayer_ ? lotEffectPlayer_->create("build_mode_tool_poof") : nullptr) {
            dust->start(false);
            dust->place(ts2::scene::EmitterPlace::at(plotScenePoint(*plotCorner_)));
            wallPoofs_.push_back(std::move(dust));
        }
    };
    const auto sound = [&](const char* name) {
        if (audio_) {
            (void)audio_->playUi(name);
        }
    };
    if (down) {
        if (plotTipShown_) {
            hideWorldTip();
            plotTipShown_ = false;
        }
        plotStart_ = plotCorner_;
        plotPlanned_.reset();
        plotCost_ = 0;
        poof();
        sound("ui_build_deck_mdown");
        return;
    }
    if (!plotStart_) {
        return;
    }
    if (plotPlanned_ != plotCorner_) {
        planPlots();
    }
    const bool affordable = lotLife_->canPay(plotCost_);
    if (plotPlaceable_ && affordable) {
        if (plotRemove_) {
            const auto plots = plotsHidden_;
            showHiddenPlots();
            buyHand_.smashAll(*lotLife_, plots);
        } else {
            buyHand_.plant(*lotLife_, kGardenPlotGuid, plotSpots_);
        }
        sound("ui_build_deck_mup");
    } else if (plotPlaceable_) {
        constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // string id, leakcheck: ok
        constexpr int kCantAfford = 0x16;
        const std::string text = app::placementErrorText(
            [&](std::uint32_t table, std::uint32_t line) { return screen_.data().text(kUiText, table << 16 | line); }, kCantAfford, 0, 0);
        if (!text.empty()) {
            showWorldTip(text, plotScenePoint(*plotCorner_));
            plotTipShown_ = true;
        }
    }
    poof();
    endPlotDrag();
}

} // namespace app
