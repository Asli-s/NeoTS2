#include "sim/room_score.hpp"

#include "content/build_scripts.hpp"
#include "content/building_value.hpp"
#include "content/lot.hpp"
#include "formats/fcns.hpp"
#include "formats/objd.hpp"
#include "sim/code_source.hpp"
#include "sim/rooms.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <set>
#include <system_error>
#include <tuple>
#include <unordered_map>

namespace ts2::sim {

namespace {

constexpr float kMostPoints = 100.0f;
constexpr std::int32_t kMostCells = 256;
constexpr std::int32_t kFirstRoomKey = 0x10000;

constexpr std::uint16_t kObjectCurve = 0x2BC;  // STR# "Environment Score Curves" of the global group
constexpr std::size_t kNiceness = 0x07, kRoom = 0x1D, kCrapScore = 0x56;
constexpr std::uint16_t kNotCountedType = 6;

float within(float value, float low, float high) {
    return std::min(std::max(value, low), high);
}

std::int32_t cell(float position, float cellTiles) {
    return static_cast<std::int32_t>(within(position / cellTiles, 0.0f, static_cast<float>(kMostCells - 1)));
}

std::int32_t keyAt(std::int32_t room, float x, float y, float cellTiles) {
    if (room < 0 || room > std::numeric_limits<std::int16_t>::max()) {
        return RoomMap::kNoRoom;
    }
    return room == 0 ? RoomScores::cellKey(cell(x, cellTiles), cell(y, cellTiles)) : RoomScores::roomKey(room);
}

// What each pattern id of a lot is worth. A name neither the catalog nor the scripts have counts as
// the default pattern.
std::map<std::uint16_t, content::CoveringWorth> worths(const std::map<std::uint16_t, stringmap::Entry>& patterns,
                                                       const std::map<std::uint32_t, content::CoveringWorth>& catalog,
                                                       const std::map<std::string, std::string>& scripted,
                                                       const std::map<std::string, float>& crapScores, const std::string& defaultPattern) {
    const auto scriptWorth = [&](const std::string& name) {
        const auto crap = crapScores.find(name);
        return content::CoveringWorth{0.0f, crap != crapScores.end() ? crap->second : 0.0f};
    };
    std::map<std::uint16_t, content::CoveringWorth> out;
    for (const auto& [id, entry] : patterns) {
        if (entry.name.empty()) {
            continue;
        }
        std::uint32_t guid = 0;
        const char* end = entry.name.data() + entry.name.size();
        const auto [stop, error] = std::from_chars(entry.name.data(), end, guid, 16);
        const auto known = error == std::errc() && stop == end ? catalog.find(guid) : catalog.end();
        if (known != catalog.end()) {
            out.emplace(id, known->second);
            continue;
        }
        std::string name = entry.name;
        std::transform(name.begin(), name.end(), name.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; });
        out.emplace(id, scriptWorth(scripted.contains(name) ? name : defaultPattern));
    }
    return out;
}

using Ends = std::tuple<std::int32_t, float, float, float, float>;

// The coverings on the left and right walking a wall one way.
struct Sides {
    std::uint16_t left = 0, right = 0;
};

// The sides of split-level platforms by their ends, each both ways round.
std::map<Ends, Sides> platformSides(const content::Lot& lot) {
    std::map<Ends, Sides> out;
    if (!lot.stageWalls) {
        return out;
    }
    std::unordered_map<std::uint32_t, const walllayer::Entry*> byWall;
    for (const auto& covering : lot.stageWallCoverings) {
        byWall.try_emplace(covering.wall, &covering);
    }
    const wallgraph::PointIndex point(*lot.stageWalls);
    for (const auto& wall : lot.stageWalls->walls) {
        const auto* a = point(wall.from);
        const auto* b = point(wall.to);
        const auto covering = byWall.find(static_cast<std::uint32_t>(wall.id));
        if (a == nullptr || b == nullptr || covering == byWall.end() || !std::isfinite(a->x + a->y + b->x + b->y)) {
            continue;
        }
        const Sides sides{covering->second->left, covering->second->right};
        out.try_emplace(Ends{a->level, a->x, a->y, b->x, b->y}, sides);
        out.try_emplace(Ends{a->level, b->x, b->y, a->x, a->y}, Sides{sides.right, sides.left});
    }
    return out;
}

// How much of a cell's points reach a Sim this many cells from its middle, along one side.
float reach(float cells) {
    return std::max(1.0f - std::abs(cells), 0.0f);
}

} // namespace

RoomScoreTunings RoomScoreTunings::from(const fcns::Tunings* tunings) {
    RoomScoreTunings t;
    const auto share = [&](const char* name, float missing) { return within(fcns::finiteOr(tunings, name, missing), 0.0f, 1.0f); };
    t.bestWall = fcns::positiveOr(tunings, "envscore max wall segment niceness", t.bestWall);
    t.bestFloor = fcns::positiveOr(tunings, "envscore max floor tile niceness", t.bestFloor);
    t.floorShare = share("envscore floor fraction", t.floorShare);
    t.wallShare = share("envscore wall fraction", t.wallShare);
    t.lightShare = share("envscore lighting fraction", t.lightShare);
    t.dark = fcns::finiteOr(tunings, "envscore minimum illumination level", t.dark);
    t.bright = fcns::finiteOr(tunings, "envscore maximum illumination level", t.bright);
    t.cellTiles = std::max(fcns::finiteOr(tunings, "envscore outside room partition size", t.cellTiles), 1.0f);
    return t;
}

std::int32_t RoomScores::roomKey(std::int32_t room) {
    return kFirstRoomKey + room;
}

std::int32_t RoomScores::cellKey(std::int32_t column, std::int32_t row) {
    return row * kMostCells + column;
}

RoomScores::RoomScores(const content::Lot& lot, const RoomMap& rooms, const content::BuildScripts& scripts, const content::BuildingPrices& prices,
                       const RoomScoreTunings& tunings)
    : tunings_(tunings) {
    const auto floorWorths = worths(lot.floorPatterns, prices.floorWorths, scripts.floorPatterns, scripts.floorCrapScores, scripts.defaultFloorPattern);
    const content::FloorQuarters floors(lot);
    for (std::int32_t level = 0; level < rooms.levelCount(); ++level) {
        const int floorLevel = content::gridIndex(lot, std::int64_t{level} + rooms.firstLevel());
        for (std::int32_t x = 0; x < rooms.width(); ++x) {
            for (std::int32_t y = 0; y < rooms.height(); ++y) {
                // A tile split between rooms counts as a whole one in each.
                std::map<std::int32_t, std::set<std::uint16_t>> coverings;
                for (int quarter = 0; quarter < 4; ++quarter) {
                    const auto key = keyAt(rooms.quarterRoom(level + rooms.firstLevel(), x, y, quarter), static_cast<float>(y), static_cast<float>(x),
                                           tunings_.cellTiles);
                    if (key >= 0) {
                        // The grids keep a tile's quarters the other way round.
                        coverings[key].insert(floors.laid(floorLevel, x, y, static_cast<std::size_t>(3 - quarter)));
                    }
                }
                for (const auto& [key, patterns] : coverings) {
                    Room& room = rooms_[key];
                    ++room.tiles;
                    // Mixed coverings on a tile are worth nothing.
                    const auto worth = patterns.size() == 1 ? floorWorths.find(*patterns.begin()) : floorWorths.end();
                    if (worth != floorWorths.end()) {
                        room.floors += worth->second.niceness;
                        room.buildingCrap += worth->second.crapScore;
                    }
                }
            }
        }
    }
    if (!lot.roomGraph) {
        return;
    }
    const auto wallWorths = worths(lot.wallPatterns, prices.wallWorths, scripts.wallPatterns, scripts.wallCrapScores, scripts.defaultWallPattern);
    const auto platformWorths = worths(lot.stageWallPatterns, prices.wallWorths, scripts.wallPatterns, scripts.wallCrapScores, scripts.defaultWallPattern);
    const auto platforms = platformSides(lot);
    std::unordered_map<std::uint32_t, const walllayer::Entry*> coverings;
    for (const auto& covering : lot.wallCoverings) {
        coverings.try_emplace(covering.wall, &covering);
    }
    const auto add = [&](const wallgraph::Point& from, const wallgraph::Point& to, std::uint16_t pattern,
                         const std::map<std::uint16_t, content::CoveringWorth>& known) {
        // A side counts in the cell a little off the wall, so a wall on a cell's edge has a side in each.
        constexpr float kOffWall = 0.05f;
        const auto worth = known.find(pattern);
        const float x = (from.x + to.x) / 2 + (to.y - from.y) * kOffWall, y = (from.y + to.y) / 2 - (to.x - from.x) * kOffWall;
        const auto key = keyAt(roomOnSideOfWall(rooms, from, to), y, x, tunings_.cellTiles);
        if (key < 0 || worth == known.end()) {
            return;
        }
        Room& room = rooms_[key];
        ++room.wallSides;
        room.walls += worth->second.niceness;
        room.buildingCrap += worth->second.crapScore;
    };
    const wallgraph::PointIndex point(*lot.roomGraph);
    for (const auto& wall : lot.roomGraph->walls) {
        const auto* from = point(wall.from);
        const auto* to = point(wall.to);
        if (from == nullptr || to == nullptr || !std::isfinite(from->x + from->y + to->x + to->y)) {
            continue;
        }
        const auto covering = coverings.find(static_cast<std::uint32_t>(wall.id));
        const auto style = covering != coverings.end() ? scripts.wallStyles.find(covering->second->type) : scripts.wallStyles.end();
        if (covering != coverings.end() && (style == scripts.wallStyles.end() || style->second.blocksPlacement)) {
            add(*from, *to, covering->second->left, wallWorths);
            add(*to, *from, covering->second->right, wallWorths);
        } else if (const auto side = platforms.find(Ends{from->level, from->x, from->y, to->x, to->y}); side != platforms.end()) {
            add(*from, *to, side->second.left, platformWorths);
            add(*to, *from, side->second.right, platformWorths);
        }
    }
}

void RoomScores::countObjects(const World& world, CodeSource& code, const std::function<bool(const SimObject&)>& hasModel) {
    if (!objectsWanted_) {
        objectsWanted_ = ScoreCurve::parse(code.dataName(kGlobalGroup, kObjectCurve, 0).value_or(""));
    }
    for (auto& [key, room] : rooms_) {
        room.objects = room.objectCrap = 0;
    }
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        const std::uint16_t type = o.definition.field(objd::field::kType);
        const bool multiTile = o.definition.field(objd::field::kMultiTileMasterId) != 0;
        const bool part = multiTile && o.data[kLeadTileField] != o.id;
        if (!o.tile || o.isPerson() || type == kNotCountedType || part || (hasModel && !hasModel(o))) {
            return false;
        }
        const auto room = rooms_.find(keyAt(o.data[kRoom], static_cast<float>(o.tile->x), static_cast<float>(o.tile->y), tunings_.cellTiles));
        if (room == rooms_.end()) {
            return false;
        }
        const ObjectType* own = multiTile ? code.objectType(o.definition.guid()) : nullptr;
        const ObjectType* master = own != nullptr ? code.multiTileMaster(*own) : nullptr;
        const auto price = (master != nullptr ? master->definition : o.definition).field(objd::field::kPrice);
        const float niceness = static_cast<float>(std::max<std::int16_t>(o.data[kNiceness], 0)) * 0.01f;
        room->second.objects += static_cast<float>(price) * niceness;
        room->second.objectCrap += static_cast<float>(std::max<std::int16_t>(o.data[kCrapScore], 0));
        return false;
    });
}

float RoomScores::value(std::int32_t key) const {
    const auto found = rooms_.find(key);
    if (found == rooms_.end()) {
        return 0.0f;
    }
    const Room& room = found->second;
    float points = 0;
    if (room.tiles > 0) {
        const auto tiles = static_cast<float>(room.tiles);
        const float wanted = objectsWanted_ ? (*objectsWanted_)(std::sqrt(tiles)) : 0.0f;
        if (wanted > 0) {
            points += within(room.objects / wanted, 0.0f, 1.0f) * (1.0f - tunings_.floorShare - tunings_.wallShare) * kMostPoints;
        }
        points += within(room.floors / tiles / tunings_.bestFloor, 0.0f, 1.0f) * tunings_.floorShare * kMostPoints;
    }
    if (room.wallSides > 0) {
        points += within(room.walls / static_cast<float>(room.wallSides) / tunings_.bestWall, 0.0f, 1.0f) * tunings_.wallShare * kMostPoints;
    }
    return within(points, -kMostPoints, kMostPoints) - (room.buildingCrap + room.objectCrap);
}

float RoomScores::at(const SimObject& sim, std::optional<float> light) const {
    const std::int16_t room = sim.data[kRoom];
    if (!sim.tile || room < 0) {
        return 0.0f;
    }
    float points = 0;
    if (room > 0) {
        points = value(roomKey(room));
    } else {
        // Outdoors the points of the cells around the Sim blend, the nearer the more.
        const auto place = [this](std::int32_t position) { return static_cast<float>(position) / 65536.0f / tunings_.cellTiles - 0.5f; };
        const float x = place(sim.x), y = place(sim.y);
        const auto column = static_cast<std::int32_t>(std::floor(x)), row = static_cast<std::int32_t>(std::floor(y));
        for (std::int32_t r = std::max(row - 2, 0); r <= std::min(row + 2, kMostCells - 1); ++r) {
            for (std::int32_t c = std::max(column - 2, 0); c <= std::min(column + 2, kMostCells - 1); ++c) {
                const float share = reach((x - static_cast<float>(c)) * 0.5f) * reach((y - static_cast<float>(r)) * 0.5f);
                if (share > 0) {
                    points += value(cellKey(c, r)) * share;
                }
            }
        }
    }
    // With one level for dark and bright the game always takes half of what darkness can take.
    const float span = tunings_.bright - tunings_.dark;
    const float lit = span != 0 ? within((light.value_or(1.0f) - tunings_.dark) / span, 0.0f, 1.0f) : 0.5f;
    return within(points + (lit - 1.0f) * tunings_.lightShare * kMostPoints, -kMostPoints, kMostPoints);
}

} // namespace ts2::sim
