#include "sim/social_bias.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::sim {

namespace {
constexpr std::size_t kNeighborIdPersonData = 0x1F;
constexpr std::size_t kCurrentIndexPersonData = 0x15, kCurrentObjectPersonData = 0x50, kCurrentJoinablePersonData = 0xA4;
constexpr std::size_t kRoomField = 0x1D;
constexpr std::uint32_t kJoinableFlag = 0x2;
constexpr std::uint32_t kPreferredByFurious = 0x00800000;  // a flag bit, leakcheck: ok
// Tokens in a Sim's neighbor inventory that the social bias reads. "Token - Furious" holds the
// other Sim's neighbor id in property 0 and how furious in property 2. "Token - Attraction Marker"
// holds the attraction in property 0 and the other Sim's neighbor id in property 1. "Token - On
// Outing/Date" holds a weight in property 0 and the neighbor id of the Sim its group is named for in 1.
constexpr std::uint32_t kFuriousToken = 0xCF505AB0;
constexpr std::uint32_t kAttractionToken = 0x2F4D6811;
constexpr std::uint32_t kOutingToken = 0xEF5079E1;
} // namespace

// The bounds' x runs along an object's y.
bool onLotForAutonomy(const World& world, const SimObject& object) {
    if (object.removed || object.x == kOffLot) {
        return false;
    }
    const auto& b = world.tileBounds();
    if (!b) {
        return true;
    }
    const std::int32_t x = object.y >> 16, y = object.x >> 16, level = object.level - 1;
    return x >= b->minX && x <= b->maxX && y >= b->minY && y <= b->maxY && level >= b->minLevel && level <= b->maxLevel;
}

SocialBias::SocialBias(World& world, const SimObject& me, const AutonomyTunings& tunings) : world_(world), me_(me), tunings_(tunings) {
    gather();
}

void SocialBias::gather() {
    const std::int16_t mine = me_.personData[kNeighborIdPersonData];
    if (tunings_.biasOff || mine <= 0) {
        return;
    }
    const Inventory* inventory = world_.inventory(InventoryKind::Neighbor, mine);
    if (inventory == nullptr) {
        return;
    }
    for (const auto& token : inventory->singular) {
        if (token->guid == kFuriousToken && token->properties.size() > 1 && token->properties[0] != mine) {
            furious_.insert(token->properties[0]);
        }
    }
    noteGroup();
    const AutonomyTunings& t = tunings_;
    for (const auto& token : inventory->singular) {
        const auto& p = token->properties;
        if (token->guid == kFuriousToken && p.size() > 2) {
            addInfluence(p[0], -static_cast<float>(p[2]) * t.furiousWeight, t.furiousStart, t.furiousEnd, true);
        } else if (token->guid == kOutingToken) {
            if (p.size() > 1 && p[1] != mine && p[1] == group_ && !furious_.contains(p[1])) {
                addInfluence(p[1], static_cast<float>(p[0]) * t.groupWeight, t.groupStart, t.groupEnd, false);
            }
        } else if (token->guid == kAttractionToken && p.size() > 1 && p[1] != mine && !furious_.contains(p[1])) {
            addInfluence(p[1], static_cast<float>(p[0]) * t.attractionWeight, t.attractionStart, t.attractionEnd, false);
        }
    }
}

// The Sim a group is named for is in none, as its own token names itself.
std::int16_t SocialBias::groupOf(const SimObject& sim) const {
    const std::int16_t neighbor = sim.personData[kNeighborIdPersonData];
    const Inventory* inventory = onLotForAutonomy(world_, sim) ? world_.inventory(InventoryKind::Neighbor, neighbor) : nullptr;
    if (inventory == nullptr) {
        return 0;
    }
    for (const auto& token : inventory->singular) {
        if (token->guid == kOutingToken && token->properties.size() > 1 && token->properties[1] != neighbor) {
            return token->properties[1];
        }
    }
    return 0;
}

void SocialBias::noteGroup() {
    group_ = groupOf(me_);
    if (group_ == 0) {
        return;
    }
    const auto mates = world_.idsIncludingRemoved([this](const SimObject& o) {
        return o.isPerson() && o.id != me_.id && onLotForAutonomy(world_, o) && o.running && o.personData[kCurrentJoinablePersonData] != 0;
    });
    for (const std::int16_t id : mates) {
        const SimObject* mate = world_.find(id);
        if (mate != nullptr && groupOf(*mate) == group_) {
            joined_[{mate->personData[kCurrentObjectPersonData], mate->personData[kCurrentIndexPersonData]}].insert(mate->id);
        }
    }
}

void SocialBias::addInfluence(std::int16_t neighbor, float weight, float start, float end, bool furious) {
    const auto ids = world_.idsIncludingRemoved([neighbor](const SimObject& o) {
        return !o.removed && o.isPerson() && o.personData[kNeighborIdPersonData] == neighbor;
    });
    const SimObject* sim = ids.empty() ? nullptr : world_.find(ids.front());
    if (sim == nullptr || !onLotForAutonomy(world_, *sim)) {
        return;
    }
    influences_.push_back(Influence{static_cast<double>(sim->x) / 65536.0, static_cast<double>(sim->y) / 65536.0, sim->level,
                                    sim->data[kRoomField], weight * 0.01f, std::max(1.0f, start), std::max(start, end), furious});
}

// For a line "preferred by furious" on a Sim I am furious at, the furious sources are left out of the sum.
float SocialBias::factor(const SimObject& object, const ttab::Interaction* line) const {
    const AutonomyTunings& t = tunings_;
    if (t.biasOff || !onLotForAutonomy(world_, object)) {
        return 1.0f;
    }
    float worth = 1.0f;
    bool atFurious = false;
    if (line != nullptr && (line->flags & kPreferredByFurious) && object.isPerson() && furious_.contains(object.personData[kNeighborIdPersonData])) {
        atFurious = true;
        worth = t.preferredFurious;
    }
    // The game looks for the group's neighbor id among the mates' object ids, so "join leader" is
    // taken only when the two numbers happen to match.
    if (line != nullptr && group_ != 0 && (line->flags & kJoinableFlag)) {
        const auto mates = joined_.find({object.id, static_cast<std::int16_t>(line->stringIndex)});
        if (mates != joined_.end() && !mates->second.empty()) {
            worth *= mates->second.contains(group_) ? t.joinLeader : t.joinMember;
        }
        worth *= me_.personData[kNeighborIdPersonData] == group_ ? t.leaderJoinable : t.memberJoinable;
    }
    const double x = static_cast<double>(object.x) / 65536.0, y = static_cast<double>(object.y) / 65536.0;
    double sum = 0;
    for (const Influence& source : influences_) {
        if (source.level != object.level || source.room != object.data[kRoomField] || (atFurious && source.furious)) {
            continue;
        }
        const double d = std::hypot(x - source.x, y - source.y);
        const double share = d <= source.start ? 1.0 : d < source.end ? (source.end - d) / (source.end - source.start) : 0.0;
        sum += share * source.weight;
    }
    if (sum >= 0) {
        return worth * static_cast<float>(std::pow(sum + 1.0, t.biasPositive));
    }
    return std::max(0.0001f, worth * static_cast<float>(std::pow(1.0 / (1.0 - sum), t.biasNegative)));
}

// The game reads the object's relationship variable 1 toward me as an unsigned 32-bit number.
float SocialBias::ownership(const SimObject& object) const {
    constexpr std::size_t kOwnershipFlags = 0x19, kOwnerVariable = 1;
    if (tunings_.ownershipOff || (object.definition.field(kOwnershipFlags) & 1) == 0) {
        return 1.0f;
    }
    const auto* values = world_.relationshipIfAny(object.id, me_.personData[kNeighborIdPersonData]);
    if (values == nullptr || values->size() <= kOwnerVariable) {
        return 1.0f;
    }
    const auto owned = static_cast<std::uint32_t>(static_cast<std::int32_t>((*values)[kOwnerVariable]));
    return static_cast<float>(owned) * tunings_.ownershipBias + 1.0f;
}

} // namespace ts2::sim
