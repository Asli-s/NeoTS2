#include "game.hpp"

#include "content/floor_edit.hpp"
#include "content/stair_plan.hpp"
#include "content/terrain_edit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

// Sims walk on the pirate ship because the game lays real floors and stairs inside it as it is put down.

namespace app {

namespace {

constexpr std::size_t kCategoryField = 0x3B;
constexpr std::int16_t kShipCategory = 0xB6, kStairCategory = 0x13;
constexpr const char* kDeckFloor = "floor_wood_pirateship";

// A deck covers the tiles between two of the ship's parts (GUIDs), at a height over the ship's floor.
struct Deck {
    std::uint32_t from = 0, to = 0;
    float rise = 0;
};
constexpr std::array<Deck, 7> kDecks{{{0x13269E9E, 0xB338FA36, 3},
                                      {0x533E03CF, 0x5338FAA5, 3},
                                      {0x3338FA90, 0x3338FA90, 3},
                                      {0x7338FA2A, 0x7338FA2A, 3},
                                      {0xD3269E74, 0x93269E80, 6},
                                      {0xD3269E84, 0xD338F8FA, 6},
                                      {0x934E15C5, 0xF34E15FB, 6}}};

struct ShipStairs {
    std::uint32_t top = 0, bottom = 0;
};
constexpr std::array<ShipStairs, 3> kStairs{{{0x7338FA2A, 0xD338CFC0}, {0xD338F8FA, 0xF338FA6F}, {0xD3269E95, 0xD3269ED2}}};
// Lifting the ship takes its staircases in another order than they were built.
constexpr std::array<std::uint32_t, 3> kStairTopsTaken{0xD338F8FA, 0xD3269E95, 0x7338FA2A};

// The tile edge the ship's stairs go down over, by its facing (object data 1). Diagonal ships build none.
std::uint8_t stairEdge(std::int16_t facing) {
    switch (facing) {
    case 0: return 4;
    case 2: return 2;
    case 4: return 1;
    case 6: return 8;
    default: return 0;
    }
}

struct DeckTiles {
    std::int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::int32_t level = 0;
};

// Kept within the lot, as a broken save can have a part anywhere.
std::optional<DeckTiles> deckTiles(LotLife& lot, std::uint32_t ship, const Deck& deck, const ts2::content::WorldBounds& bounds) {
    const auto from = lot.handPartSpot(ship, deck.from), to = lot.handPartSpot(ship, deck.to);
    if (!from || !to || from->x <= 0 || to->x <= 0) {
        return std::nullopt;
    }
    const auto tile = [](float v) { return static_cast<std::int32_t>(std::floor(v)); };
    return DeckTiles{std::max(tile(std::min(from->x, to->x)), bounds.minY), std::max(tile(std::min(from->y, to->y)), bounds.minX),
                     std::min(tile(std::max(from->x, to->x)), bounds.maxY), std::min(tile(std::max(from->y, to->y)), bounds.maxX), from->storey - 1};
}

// Tiles two decks share are added once, so undo knows what lay there. The floor grid's x and y are the objects' y and x.
void addQuarters(const DeckTiles& deck, const ts2::content::WorldBounds& bounds, int ground, const std::string& pattern,
                 std::set<std::tuple<std::int32_t, std::int32_t, std::int32_t>>& tiles, std::vector<ts2::content::FloorQuarter>& floors) {
    for (std::int32_t x = deck.x0; x <= deck.x1; ++x) {
        for (std::int32_t y = deck.y0; y <= deck.y1; ++y) {
            const std::tuple tile{ground + deck.level, y - bounds.minX, x - bounds.minY};
            if (!tiles.insert(tile).second) {
                continue;
            }
            for (int quarter = 0; quarter < 4; ++quarter) {
                floors.push_back({std::get<0>(tile), std::get<1>(tile), std::get<2>(tile), quarter, pattern, 1});
            }
        }
    }
}

// A tile's four quarters in the surface grid, 0 where the floor is open. Empty off the grid.
std::span<std::uint8_t> surfaceOf(ts2::content::Lot& lot, const std::array<std::int32_t, 3>& tile) {
    const auto grid = lot.grids.find(ts2::content::kSurfaceGridInstance);
    if (grid == lot.grids.end() || grid->second.elementSize != 4 || !grid->second.contains(tile[0], tile[1], tile[2])) {
        return {};
    }
    return grid->second.at(tile[0], tile[1], tile[2]);
}

} // namespace

bool Game::isShip(std::uint32_t object) const {
    const auto* ship = lotLife_ ? lotLife_->simulation().world().find(static_cast<std::int16_t>(object)) : nullptr;
    return ship != nullptr && ship->data[kCategoryField] == kShipCategory && ship->definition.field(ts2::objd::field::kMultiTileMasterId) != 0;
}

std::optional<std::uint32_t> Game::changeShipDecks(std::uint32_t object, bool stands) {
    if (!lotContent_ || !isShip(object)) {
        return std::nullopt;
    }
    std::vector<ShipDeckStep> steps;
    if (stands) {
        layShipDecks(object, steps);
        for (std::size_t i = 0; i < kStairs.size(); ++i) {
            buildShipStairs(object, kStairs[i].top, kStairs[i].bottom, i == 0, steps);
        }
    } else {
        for (const std::uint32_t top : kStairTopsTaken) {
            takeShipStairs(object, top, steps);
        }
        clearShipDecks(object, steps);
    }
    if (steps.empty()) {
        return std::nullopt;
    }
    shipDecks_.push_back(std::move(steps));
    return static_cast<std::uint32_t>(shipDecks_.size() - 1);
}

void Game::layShipDecks(std::uint32_t object, std::vector<ShipDeckStep>& steps) {
    const auto at = lotLife_->handSpotOf(object);
    if (!at) {
        return;
    }
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    std::vector<std::pair<DeckTiles, float>> decks;
    for (const Deck& deck : kDecks) {
        if (const auto tiles = deckTiles(*lotLife_, object, deck, bounds)) {
            decks.push_back({*tiles, deck.rise});
        }
    }
    if (decks.empty()) {
        return;
    }
    openStoreysTo(std::ranges::max(decks, {}, [](const auto& d) { return d.first.level; }).first.level);
    const int ground = ts2::content::groundGridLevel(*lotContent_);
    LaidFloors laid;
    std::set<std::tuple<std::int32_t, std::int32_t, std::int32_t>> covered;
    auto edit = levelEdit(laid.ground);
    const float base = stairWorld(edit).floorHeight({at->x, at->y, at->storey - 1});
    for (const auto& [deck, rise] : decks) {
        for (std::int32_t x = deck.x0; x <= deck.x1 + 1; ++x) {
            for (std::int32_t y = deck.y0; y <= deck.y1 + 1; ++y) {
                edit.putCornerAlone({y, x, deck.level}, base + rise);
            }
        }
        addQuarters(deck, bounds, ground, kDeckFloor, covered, laid.after);
    }
    laid.before = ts2::content::setFloors(*lotContent_, laid.after);
    const bool levelled = !laid.ground.empty();
    if (laid.before.empty() && !levelled) {
        return;
    }
    floorsLaid_.push_back(std::move(laid));
    steps.push_back({ShipDeckStep::Kind::Floors, static_cast<std::uint32_t>(floorsLaid_.size() - 1)});
    if (levelled) {
        groundChanged();
        wallsChanged();
    }
    floorsChanged();
}

void Game::buildShipStairs(std::uint32_t object, std::uint32_t top, std::uint32_t bottom, bool toTileEdge, std::vector<ShipDeckStep>& steps) {
    constexpr std::int32_t kShipStaircase = 22;
    const auto ship = lotLife_->handSpotOf(object);
    const auto from = lotLife_->handPartSpot(object, top), to = lotLife_->handPartSpot(object, bottom);
    const auto& staircases = assets_.get()->buildScripts().staircases;
    const auto style = staircases.find(kShipStaircase);
    const std::uint8_t edge = ship ? stairEdge(ship->facing) : std::uint8_t{0};
    if (edge == 0 || !from || !to || from->x <= 0 || to->x <= 0 || style == staircases.end()) {
        return;
    }
    const auto& s = style->second;
    const ts2::content::StairProduct product{s.landing, s.placeholder, s.step, s.topStep, s.bottomStep, 0};
    const ts2::content::StairTile tile{static_cast<std::int32_t>(std::floor(from->x)), static_cast<std::int32_t>(std::floor(from->y)), from->storey - 1};
    ts2::content::StairPoint target{to->x, to->y, to->storey - 1};
    if (toTileEdge) {
        switch (edge) {
        case 1: target.x = std::ceil(target.x); break;
        case 2: target.y = std::floor(target.y); break;
        case 4: target.x = std::floor(target.x); break;
        default: target.y = std::ceil(target.y); break;
        }
    }
    ts2::content::TerrainChanges levelled;
    auto edit = levelEdit(levelled);
    const auto world = stairWorld(edit);
    std::vector<std::uint32_t> made, run;
    const ts2::content::AddStairPiece add = [&](const ts2::content::StairPiece& piece) {
        const auto id = lotLife_->addStairPiece({piece.guid, piece.at.x, piece.at.y, piece.at.level + 1,
                                                 static_cast<std::int16_t>((piece.facing + 4) % 8), piece.height,
                                                 static_cast<std::int16_t>(piece.price), piece.step, piece.wallFlags});
        if (!id) {
            return false;
        }
        made.push_back(*id);
        if (piece.step) {
            run.push_back(*id);
        }
        return true;
    };
    // The first staircase may start over an open floor, which counts as closed while it is built.
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    const auto surface = toTileEdge ? surfaceOf(*lotContent_, {ts2::content::gridIndex(*lotContent_, tile.level), tile.y - bounds.minX, tile.x - bounds.minY})
                                    : std::span<std::uint8_t>{};
    const bool open = !surface.empty() && std::ranges::all_of(surface, [](std::uint8_t quarter) { return quarter == 0; });
    if (open) {
        std::ranges::fill(surface, std::uint8_t{1});
    }
    // As in the original, an unfinished staircase keeps its pieces.
    std::vector<ts2::content::StairError> errors;
    (void)ts2::content::buildStairs(world, product, tile, edge, false, target, true, &add, errors);
    if (open) {
        std::ranges::fill(surface, std::uint8_t{0});
    }
    lotLife_->dropStairTesters();
    if (made.empty() && levelled.empty()) {
        return;
    }
    BuiltStairs record;
    if (!made.empty()) {
        lotLife_->finishStaircase(made, run);
        const auto* first = lotLife_->simulation().world().find(static_cast<std::int16_t>(made.front()));
        record = listedStairs(first != nullptr ? first->staircase : -1);
    }
    if (!levelled.empty()) {
        stairsLevelled_ = true;
        wallsChanged();
    }
    record.pieces = std::move(made);
    record.levelled = std::move(levelled);
    stairsBuilt_.push_back(std::move(record));
    steps.push_back({ShipDeckStep::Kind::Stairs, static_cast<std::uint32_t>(stairsBuilt_.size() - 1)});
}

void Game::takeShipStairs(std::uint32_t object, std::uint32_t top, std::vector<ShipDeckStep>& steps) {
    const auto at = lotLife_->handPartSpot(object, top);
    if (!at || at->x <= 0) {
        return;
    }
    const auto tile = [](std::int32_t fixed) { return fixed >> 16; };
    const auto* found = lotLife_->simulation().world().nextAfter(0, [&](const ts2::sim::SimObject& o) {
        return o.staircase >= 0 && o.data[kCategoryField] == kStairCategory && o.level == at->storey &&
               tile(o.x) == static_cast<std::int32_t>(std::floor(at->x)) && tile(o.y) == static_cast<std::int32_t>(std::floor(at->y));
    });
    if (found == nullptr) {
        return;
    }
    const std::int32_t number = found->staircase;
    const auto pieces = staircasePieces(number);
    if (!staircaseRefusal(number, pieces)) {
        steps.push_back({ShipDeckStep::Kind::Stairs, takeStaircase(number, pieces)});
    }
}

// As in the original, the storeys stay at the decks' heights, and the floor under a deck of one tile
// is closed.
void Game::clearShipDecks(std::uint32_t object, std::vector<ShipDeckStep>& steps) {
    const auto bounds = lotContent_->worldBounds.value_or(ts2::content::WorldBounds{});
    const int ground = ts2::content::groundGridLevel(*lotContent_);
    bool closed = false;
    LaidFloors cleared;
    std::set<std::tuple<std::int32_t, std::int32_t, std::int32_t>> covered;
    for (const Deck& deck : kDecks) {
        const auto tiles = deckTiles(*lotLife_, object, deck, bounds);
        if (!tiles) {
            continue;
        }
        if (deck.from == deck.to) {
            const std::array<std::int32_t, 3> tile{ground + tiles->level, tiles->y0 - bounds.minX, tiles->x0 - bounds.minY};
            const auto surface = surfaceOf(*lotContent_, tile);
            if (std::ranges::any_of(surface, [](std::uint8_t quarter) { return quarter != 1; })) {
                ShipDeckStep step{ShipDeckStep::Kind::Surface, 0, tile, {}};
                std::ranges::copy(surface, step.surface.begin());
                std::ranges::fill(surface, std::uint8_t{1});
                steps.push_back(step);
                closed = true;
            }
        }
        addQuarters(*tiles, bounds, ground, std::string(), covered, cleared.after);
    }
    cleared.before = ts2::content::setFloors(*lotContent_, cleared.after);
    if (!cleared.before.empty()) {
        floorsLaid_.push_back(std::move(cleared));
        steps.push_back({ShipDeckStep::Kind::Floors, static_cast<std::uint32_t>(floorsLaid_.size() - 1)});
    } else if (!closed) {
        return;
    }
    floorsChanged();
}

void Game::toggleShipDecks(std::uint32_t id, bool in) {
    if (!lotContent_ || id >= shipDecks_.size()) {
        return;
    }
    const auto toggle = [&](ShipDeckStep& step) {
        switch (step.kind) {
        case ShipDeckStep::Kind::Floors: toggleFloors(step.id, in); break;
        case ShipDeckStep::Kind::Stairs: toggleStairs(step.id, in); break;
        case ShipDeckStep::Kind::Surface:
            if (const auto surface = surfaceOf(*lotContent_, step.tile); !surface.empty()) {
                std::ranges::swap_ranges(surface, step.surface);
                floorsChanged();
            }
            break;
        }
    };
    auto& steps = shipDecks_[id];
    if (in) {
        std::ranges::for_each(steps, toggle);
    } else {
        std::for_each(steps.rbegin(), steps.rend(), toggle);
    }
}

} // namespace app
