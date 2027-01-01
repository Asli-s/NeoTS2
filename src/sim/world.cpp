#include "sim/world.hpp"

#include "content/family_friends.hpp"

#include "sim/code_source.hpp"
#include "sim/motives.hpp"
#include "sim/move_in_rules.hpp"
#include "sim/relationship_table.hpp"
#include "sim/route_destinations.hpp"
#include "sim/step_over.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <ctime>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <tuple>

namespace ts2::sim {

std::int64_t secondsSince1997() {
    std::tm start{};
    start.tm_year = 1997 - 1900;
    start.tm_mon = 1;
    start.tm_mday = 2;
    start.tm_isdst = -1;
    const std::time_t from = std::mktime(&start);
    return from == static_cast<std::time_t>(-1) ? 0 : static_cast<std::int64_t>(std::time(nullptr) - from);
}

std::uint32_t takeGuidCounts(std::uint32_t counts) {
    static std::mutex lock;
    static std::optional<std::int64_t> last;
    const std::scoped_lock held(lock);
    std::int64_t count = secondsSince1997();
    if (last && count <= *last) {
        count = *last + 1;
    }
    last = count + std::max<std::uint32_t>(counts, 1) - 1;
    return static_cast<std::uint32_t>(count) & 0x1FFFFFFF;
}

std::uint32_t World::nextGuidCount() {
    if (!guidClock_) {
        return takeGuidCounts(1);
    }
    std::int64_t count = guidClock_();
    if (lastGuidCount_ && count <= *lastGuidCount_) {
        count = *lastGuidCount_ + 1;
    }
    lastGuidCount_ = count;
    return static_cast<std::uint32_t>(count) & 0x1FFFFFFF;
}

SimObject& World::create(std::uint32_t group, objd::ObjectDefinition definition, std::size_t containerSlots) {
    const auto free = std::find(byId_.begin() + 1, byId_.end(), nullptr);
    if (free == byId_.end()) {
        throw std::runtime_error("World: out of object ids");
    }
    auto object = std::make_unique<SimObject>();
    object->id = static_cast<std::int16_t>(free - byId_.begin());
    object->group = group;
    object->definition = std::move(definition);
    object->addOrder = ++addCount_;
    object->data[kObjectIdField] = object->id;
    object->data[kLeadTileField] = object->id;
    // It starts in no container's slot (object data 0x03), as the game makes an object.
    constexpr std::size_t kSlotField = 3;
    object->data[kSlotField] = -1;
    object->arrays.resize(object->definition.field(kObjectArrayCountField));
    object->arrayIterators.resize(object->arrays.size(), 0);
    object->slots.resize(containerSlots, 0);
    object->data[kSlotCountField] = static_cast<std::int16_t>(std::min<std::size_t>(containerSlots, INT16_MAX));
    object->attributes.assign(attributeCount(object->definition), 0);
    // A new Sim starts with Energy at 70 and Hunger at -40, and Energy at 70 in the motives of its
    // last decay step, until its scripts and its first decay set them.
    if (object->isPerson()) {
        object->motives[motive::kEnergy] = 70.0f;
        object->motives[motive::kHunger] = -40.0f;
        object->motivesAtDecay[motive::kEnergy] = 70.0f;
    }

    SimObject& ref = *object;
    objects_.emplace(ref.id, std::move(object));
    byId_[static_cast<std::size_t>(ref.id)] = &ref;
    highestId_ = std::max(highestId_, ref.id);
    linkBefore(ref.id, listNext_[0]);
    joinTypeList(ref);
    objectsChanged();
    footprintChanged(ref.id);
    if (objectMade_) {
        objectMade_(ref);
    }
    return ref;
}

SimObject& World::restore(std::int16_t id, std::uint32_t group, objd::ObjectDefinition definition) {
    if (id <= 0 || objects_.contains(id)) {
        throw std::runtime_error("World: object id " + std::to_string(id) + " is not free");
    }
    auto object = std::make_unique<SimObject>();
    object->id = id;
    object->addOrder = ++addCount_;
    object->group = group;
    object->definition = std::move(definition);
    object->arrays.resize(object->definition.field(kObjectArrayCountField));
    object->arrayIterators.resize(object->arrays.size(), 0);
    object->attributes.assign(attributeCount(object->definition), 0);

    SimObject& ref = *object;
    objects_.emplace(id, std::move(object));
    byId_[static_cast<std::size_t>(id)] = &ref;
    highestId_ = std::max(highestId_, id);
    linkBefore(id, 0);
    joinTypeList(ref);
    objectsChanged();
    footprintChanged(id);
    return ref;
}

bool World::requestTravel(std::int32_t lot, std::int32_t neighborhood, std::int16_t current, std::int32_t funds) {
    constexpr std::uint32_t kFlags = 0x3100, kSavedFlags = 0x7900;
    const bool save = saveLotEnabled();
    if (!lotTrip_.onTrip) {
        if (!save) {
            return false;
        }
        if (!travel_) {
            beforeTravel_ = BeforeTravel{lotTrip_, tripEnded_, lotNumber_ && lotVisited(*lotNumber_), std::nullopt, 0};
        }
        lotTrip_ = {true, false, current, lotNumber_.value_or(0)};
    } else {
        const auto family = lotTrip_.homeLot != 0 ? familyAtHomeOn(lotTrip_.homeLot) : std::nullopt;
        const auto lots = family ? familyLotIds(*family) : std::nullopt;
        if (!travel_) {
            beforeTravel_ = BeforeTravel{lotTrip_, tripEnded_, lotNumber_ && lotVisited(*lotNumber_), lots ? family : std::nullopt, lots ? lots->current : 0};
        }
        if (family) {
            setFamilyFunds(*family, funds);
            setFamilyLastSavedFunds(*family, funds);
        }
        endLotVisit(lot == lotTrip_.homeLot);
        if (lot == lotTrip_.homeLot) {
            tripEnded_ = true;
        }
    }
    travel_ = TravelRequest{lot, neighborhood, save ? kSavedFlags : kFlags};
    return true;
}

std::uint32_t World::addLotOutfit(content::LotOutfit outfit) {
    std::uint32_t number = 1;
    while (lotOutfits_.contains(number) || unreadLotOutfits_.contains(number)) {
        ++number;
    }
    lotOutfits_.emplace(number, std::move(outfit));
    return number;
}

void World::removeLotOutfit(std::uint32_t number) {
    if (lotOutfits_.erase(number) != 0) {
        removedLotOutfits_.insert(number);
    }
}

void World::linkBefore(std::int16_t id, std::int16_t before) {
    const auto at = static_cast<std::size_t>(id);
    const std::int16_t prev = listPrev_[static_cast<std::size_t>(before)];
    listNext_[at] = before;
    listPrev_[at] = prev;
    listNext_[static_cast<std::size_t>(prev)] = id;
    listPrev_[static_cast<std::size_t>(before)] = id;
}

void World::changePetGenes(std::int16_t id, const Genome& genes) {
    if (!hood_ || !hood_->neighbors.contains(id)) {
        return;
    }
    auto& own = ownNeighborhood().neighbors.at(id).genes;
    std::erase_if(own, [](const auto& gene) {
        return gene.first == kEyeGene || (gene.first >= kTailGene && gene.first <= kMeshOverlaysGene) || gene.first >= kCoatColourGenes;
    });
    for (const auto& [number, gene] : genes) {
        own[number] = gene;
    }
    if (!addedNeighbors_.contains(id)) {
        changedGenes_.insert(id);
    }
}

void World::keepMadeGenes(std::int16_t id, Genome genes) {
    if (hood_ && hood_->neighbors.contains(id)) {
        ownNeighborhood().neighbors.at(id).genes = std::move(genes);
        givenGenes_.insert(id);
    }
}

void World::unlink(std::int16_t id) {
    const auto at = static_cast<std::size_t>(id);
    listNext_[static_cast<std::size_t>(listPrev_[at])] = listNext_[at];
    listPrev_[static_cast<std::size_t>(listNext_[at])] = listPrev_[at];
    listNext_[at] = listPrev_[at] = 0;
}

void World::joinTypeList(SimObject& object) {
    object.addedGuid = object.definition.guid();
    typeLists_[object.addedGuid].push_back(object.id);
}

void World::leaveTypeList(const SimObject& object) {
    if (const auto list = typeLists_.find(object.addedGuid); list != typeLists_.end()) {
        std::erase(list->second, object.id);
    }
}

void World::orderList(const std::vector<std::uint32_t>& ids) {
    for (const std::uint32_t id : ids) {
        if (id > 0 && id <= 0x7FFF && findIncludingRemoved(static_cast<std::int16_t>(id)) != nullptr) {
            const auto object = static_cast<std::int16_t>(id);
            unlink(object);
            linkBefore(object, 0);
            SimObject& listed = *findIncludingRemoved(object);
            listed.addOrder = ++addCount_;
            leaveTypeList(listed);
            joinTypeList(listed);
        }
    }
}

std::vector<std::int16_t> World::listOrder() const {
    std::vector<std::int16_t> ids;
    for (std::int16_t at = listNext_[0]; at != 0; at = listNext_[static_cast<std::size_t>(at)]) {
        ids.push_back(at);
    }
    return ids;
}

float objectDistance(const SimObject& a, const SimObject& b) {
    constexpr float kStoreyDistance = 10.0f;
    const float dx = static_cast<float>(a.x) / 65536.0f - static_cast<float>(b.x) / 65536.0f;
    const float dy = static_cast<float>(a.y) / 65536.0f - static_cast<float>(b.y) / 65536.0f;
    const float dz = static_cast<float>(b.level - a.level) * kStoreyDistance;
    return std::sqrt(dz * dz + dx * dx + dy * dy);
}

SimObject* World::find(std::int16_t id) {
    SimObject* o = findIncludingRemoved(id);
    return o != nullptr && !o->removed ? o : nullptr;
}

const std::vector<std::int16_t>& World::personList() {
    if (personListCount_ != addCount_) {
        personListCount_ = addCount_;
        std::vector<const SimObject*> persons;
        for (const auto& [id, object] : objects_) {
            if (object->isPerson()) {
                persons.push_back(object.get());
            }
        }
        std::ranges::sort(persons, {}, &SimObject::addOrder);
        personList_.clear();
        for (const SimObject* person : persons) {
            personList_.push_back(person->id);
        }
    }
    return personList_;
}

const WalkSet* World::walkSetOf(const SimObject& sim) const {
    constexpr std::size_t kSpecies = 0xBA;
    if (!sim.walkSets.empty()) {
        return &sim.walkSets.back().parts[0];
    }
    const bool pet = sim.personData.size() > kSpecies && sim.personData[kSpecies] >= 1 && sim.personData[kSpecies] <= 3;
    return pet && petWalkLines_ ? &*petWalkLines_ : nullptr;
}

const SimObject* World::find(std::int16_t id) const {
    const SimObject* o = id > 0 ? byId_[static_cast<std::size_t>(id)] : nullptr;
    return o != nullptr && !o->removed ? o : nullptr;
}

SimObject* World::findIncludingRemoved(std::int16_t id) {
    return id > 0 ? byId_[static_cast<std::size_t>(id)] : nullptr;
}

void World::remove(SimObject& object) {
    removeOne(object);
    const auto isPart = [](const SimObject& o) {
        return o.definition.field(objd::field::kMultiTileMasterId) != 0 && !o.definition.isMultiTileMaster() && o.data[kLeadTileField] > 0;
    };
    if (!isPart(object)) {
        return;
    }
    const std::int16_t lead = object.data[kLeadTileField];
    for (const std::int16_t id : idsIncludingRemoved([&](const SimObject& o) { return !o.removed && isPart(o) && o.data[kLeadTileField] == lead; })) {
        removeOne(*byId_[static_cast<std::size_t>(id)]);
    }
}

SimObject* World::stepOverPortal(const SimObject& object) {
    SimObject* portal = object.stepOver != 0 ? find(object.stepOver) : nullptr;
    return portal != nullptr && portal->definition.guid() == kStepOverGuid ? portal : nullptr;
}

void World::removeStepOver(SimObject& object) {
    if (object.stepOver == 0) {
        return;
    }
    SimObject* portal = stepOverPortal(object);
    object.stepOver = 0;
    object.data[SimObject::kStepOverField] = 0;
    object.data[SimObject::kStepOverOwnerField] = 0;
    if (portal != nullptr) {
        removeOne(*portal);
    }
}

void World::removeOne(SimObject& object) {
    removeStepOver(object);
    if (object.keptUntilUnload) {
        object.keptUntilUnload = false;
        object.keptForArchive = false;
        --keptCount_;
        ++removedCount_;
        footprintChanged(object.id);
    } else if (!object.removed) {
        object.removed = true;
        // Its namings are cancelled and no names change.
        std::erase_if(nameRequests_, [&](const NameRequest& r) { return r.asker == object.id; });
        showNextNames();
        forgetDialogs(object.id);
        tvLinks_.forget(object.id);
        dropEyeAttractors(*this, object);
        objectsChanged();
        footprintChanged(object.id);
        // An object put away in a Sim's inventory since the last save is kept for its archive, which
        // the save writes from it.
        if (inPendingArchive(object.id)) {
            object.keptUntilUnload = true;
            object.keptForArchive = true;
            for (PendingArchive& archive : pendingArchives_) {
                archive.putAway = archive.putAway || std::ranges::any_of(archive.objects, [&](const PendingObject& o) {
                    return std::ranges::find(o.parts, object.id) != o.parts.end();
                });
            }
            ++keptCount_;
            newlyKept_.push_back(object.id);
        } else {
            ++removedCount_;
        }
    }
}

std::int16_t World::archiveOwner(InventoryKind kind, std::int32_t id) const {
    if (kind == InventoryKind::Neighbor) {
        return static_cast<std::int16_t>(id);
    }
    const auto placed = kind == InventoryKind::Lot ? placedLotNeighborhood(id) : std::nullopt;
    const bool elsewhere = placed && hood_ && *placed != hood_->id && *placed > 0 && *placed <= std::numeric_limits<std::int16_t>::max();
    return static_cast<std::int16_t>(elsewhere ? -*placed : 0);
}

namespace {

// In the game's order, as the first item to name an archive keeps it.
template <typename Neighborhood, typename Visit>
void forEachArchiveInventory(const World& world, Neighborhood& saved, const Visit& visit) {
    visit(world.archiveOwner(InventoryKind::Global, 0), saved.global);
    for (auto& [lot, inventory] : saved.lots) {
        visit(world.archiveOwner(InventoryKind::Lot, lot), inventory);
    }
    for (auto& [family, inventory] : saved.families) {
        visit(world.archiveOwner(InventoryKind::Family, family), inventory);
    }
    for (auto& [neighbor, inventory] : saved.neighbors) {
        visit(world.archiveOwner(InventoryKind::Neighbor, neighbor), inventory);
    }
}

// A broken file can name an id so high that the counter would run over after it.
bool countableArchiveId(std::uint32_t id) { return id < static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()); }

} // namespace

// A file's counter can be behind the ids its items name, and moves past them.
std::uint32_t World::savedLastArchiveId(std::int16_t owner) const {
    const auto saved = archiveCounterReader_ ? archiveCounterReader_(owner) : std::nullopt;
    std::uint32_t last = saved.value_or(kFirstArchiveId - 1);
    if (const auto lost = lastLostArchiveIds_.find(owner); lost != lastLostArchiveIds_.end()) {
        last = std::max(last, lost->second);
    }
    if (hood_ && hood_->record) {
        forEachArchiveInventory(*this, *hood_->record, [&](std::int16_t of, const ngbh::Inventory& inventory) {
            for (const xobj::Token& token : inventory.singular) {
                if (of == owner && countableArchiveId(token.value2)) {
                    last = std::max(last, token.value2);
                }
            }
        });
    }
    return last;
}

std::size_t World::dropLostArchives(const ArchiveIds& archiveIds) {
    if (!hood_ || !hood_->record) {
        return 0;
    }
    std::map<std::int16_t, std::optional<std::set<std::uint32_t>>> unclaimed;
    auto corrected = std::make_shared<ngbh::Neighborhood>(*hood_->record);
    std::size_t dropped = 0;
    forEachArchiveInventory(*this, *corrected, [&](std::int16_t owner, ngbh::Inventory& inventory) {
        for (xobj::Token& token : inventory.singular) {
            if (token.value2 == 0) {
                continue;
            }
            const auto [ids, added] = unclaimed.try_emplace(owner);
            if (added) {
                ids->second = archiveIds(owner);
            }
            if (ids->second && ids->second->erase(token.value2) == 0) {
                if (countableArchiveId(token.value2)) {
                    std::uint32_t& last = lastLostArchiveIds_[owner];
                    last = std::max(last, token.value2);
                }
                token.value2 = 0;
                ++dropped;
            }
        }
    });
    if (dropped != 0) {
        ownNeighborhood().record = std::move(corrected);
    }
    return dropped;
}

void World::dropForeignArchives(CodeSource& code, const ArchivedGuid& archivedGuid) {
    if (!hood_ || !hood_->record) {
        return;
    }
    const auto storedAs = [&](std::uint32_t guid) -> std::optional<std::uint32_t> {
        const ObjectType* type = code.objectType(guid);
        const ObjectType* master = type != nullptr ? code.multiTileMaster(*type) : nullptr;
        return master != nullptr ? std::optional(master->definition.guid()) : type != nullptr ? std::optional(guid) : std::nullopt;
    };
    const auto foreign = [&](std::uint32_t token, std::uint32_t archived) {
        const auto own = storedAs(token), other = storedAs(archived);
        return token != archived && own && other && *own != *other;
    };
    std::map<std::pair<std::int16_t, std::uint32_t>, std::optional<std::uint32_t>> archivedGuids;
    std::shared_ptr<ngbh::Neighborhood> corrected;
    for (const auto& [lot, inventory] : hood_->record->lots) {
        const std::int16_t owner = archiveOwner(InventoryKind::Lot, lot);
        for (std::size_t i = 0; owner < 0 && i < inventory.singular.size(); ++i) {
            const xobj::Token& token = inventory.singular[i];
            if (token.value2 == 0) {
                continue;
            }
            const auto [archived, added] = archivedGuids.try_emplace({owner, token.value2});
            if (added) {
                archived->second = archivedGuid(token.value2, owner);
            }
            if (!archived->second || !foreign(token.guid, *archived->second)) {
                continue;
            }
            if (!corrected) {
                corrected = std::make_shared<ngbh::Neighborhood>(*hood_->record);
            }
            corrected->lots.at(lot).singular[i].value2 = 0;
        }
    }
    if (corrected) {
        ownNeighborhood().record = std::move(corrected);
    }
}

std::optional<std::uint32_t> World::copyArchive(std::uint32_t id, std::int16_t from, std::int16_t to) {
    PendingArchive copy;
    if (const PendingArchive* pending = findPendingArchive(id, from)) {
        copy = *pending;
    } else if (auto bytes = archive(id, from)) {
        copy.record = std::move(*bytes);
        copy.pictures = archivePictures(id, from);
    } else {
        return std::nullopt;
    }
    copy.copied = true;
    copy.owner = to;
    copy.id = nextArchiveId(to);
    pendingArchives_.push_back(std::move(copy));
    return pendingArchives_.back().id;
}

void World::setWallSections(std::vector<WallSection> sections) {
    roomWalls_ = {};
    for (const WallSection& wall : sections) {
        if (wall.placed && wall.from.level == wall.to.level) {
            // Object positions run along the wall graph's axes the other way round.
            roomWalls_.add(wall.from.level, wall.from.y, wall.from.x, wall.to.y, wall.to.x);
        }
    }
    wallSections_ = std::move(sections);
}

bool World::copyToken(InventoryKind fromKind, std::int32_t fromId, std::int32_t index, InventoryKind toKind, std::int32_t toId) {
    constexpr std::size_t kMostTokens = 0x7FFF;  // past this a token has no 16-bit place
    const Inventory* from = inventory(fromKind, fromId);
    Inventory* to = inventory(toKind, toId);
    if (from == nullptr || to == nullptr || index < 0 || static_cast<std::size_t>(index) >= from->singular.size() ||
        to->singular.size() >= kMostTokens || !from->singular[static_cast<std::size_t>(index)]) {
        return false;
    }
    auto token = std::make_shared<InventoryToken>(*from->singular[static_cast<std::size_t>(index)]);
    if (token->value2 != 0) {
        const auto copied = copyArchive(token->value2, archiveOwner(fromKind, fromId), archiveOwner(toKind, toId));
        if (!copied) {
            return false;
        }
        token->value2 = *copied;
    }
    to->singular.push_back(std::move(token));
    return true;
}

std::int16_t World::firstWithGuid(std::uint32_t guid, bool person) const {
    if (firstWithGuidVersion_ != objectsVersion_) {
        firstWithGuid_.clear();
        firstWithGuidVersion_ = objectsVersion_;
    }
    const auto [cached, added] = firstWithGuid_.try_emplace({guid, person}, std::int16_t{0});
    if (added) {
        const SimObject* o = nextAfter(INT16_MIN, [&](const SimObject& s) {
            return s.definition.guid() == guid && (!person || s.isPerson());
        });
        cached->second = o != nullptr ? o->id : std::int16_t{0};
    }
    return cached->second;
}

void World::keepSold(SimObject& object) {
    if (!object.removed) {
        keepUntilUnload(object);
        footprintChanged(object.id);
    }
}

void World::restoreKept(SimObject& object) {
    if (object.removed && object.keptUntilUnload) {
        object.removed = false;
        object.keptUntilUnload = false;
        object.keptForArchive = false;
        object.onDeleteRan = false;
        --keptCount_;
        objectsChanged();
        footprintChanged(object.id);
    }
}

void World::keepUntilUnload(SimObject& object) {
    removeStepOver(object);
    if (!object.removed) {
        object.removed = true;
        object.keptUntilUnload = true;
        objectsChanged();
        ++keptCount_;
    }
}

void World::updateRoom(SimObject& object) {
    constexpr std::size_t kRoomField = 0x1D;
    const std::int32_t room = rooms_.roomAtPosition(object.level - 1, static_cast<float>(object.x) / 65536.0f,
                                            static_cast<float>(object.y) / 65536.0f);
    if (room != RoomMap::kNoRoom) {
        object.data[kRoomField] = static_cast<std::int16_t>(room);
    }
    const auto keep = [this](const SimObject& o) {
        if (o.data[kRoomField] != o.checkedRoom && (roomsToCheck_.empty() || roomsToCheck_.back() != o.id)) {
            roomsToCheck_.push_back(o.id);
        }
    };
    keep(object);
    // A broken save can nest slots in a ring, so the walk stops at a depth no real stack of objects reaches.
    constexpr int kDeepestSlots = 16;
    const auto carry = [&](const auto& self, const SimObject& holder, int depth) -> void {
        if (depth >= kDeepestSlots) {
            return;
        }
        for (const std::int16_t id : holder.slots) {
            SimObject* held = id != 0 && id != holder.id ? find(id) : nullptr;
            if (held != nullptr) {
                held->x = holder.x;
                held->y = holder.y;
                held->level = holder.level;
                held->data[kRoomField] = holder.data[kRoomField];
                keep(*held);
                self(self, *held, depth + 1);
            }
        }
    };
    carry(carry, object, 0);
}

void World::markFootprintChanged(std::int16_t id) {
    constexpr std::size_t kLeadField = 0x13;
    footprintChanged(id);
    const SimObject* object = find(id);
    if (object == nullptr || object->definition.field(objd::field::kMultiTileMasterId) == 0) {
        return;
    }
    const std::int16_t lead = object->data[kLeadField];
    if (lead <= 0) {
        return;
    }
    if (find(lead) != nullptr) {
        footprintChanged(lead);
    }
    for (const auto& [otherId, other] : objects_) {
        if (!other->removed && other->definition.field(objd::field::kMultiTileMasterId) != 0 &&
            other->data[kLeadField] == lead) {
            footprintChanged(otherId);
        }
    }
}

std::uint32_t SimObject::OutfitChange::categoryFlag() const {
    switch (category) {
    case 1: return 0x80;
    case 2: return 0x08;
    case 3: return 0x200;
    case 4: return 0x20;
    case 5: return 0x10;
    case 6: return 0x400;
    case 8: return 0x100;
    case 9: return 0x02;
    case 10: return 0x04;
    case 11: return 0x40;
    case 13: return 0x1000;
    default: return 0x01;
    }
}

std::int16_t World::interactionPart(const SimObject& part) const {
    const auto group = static_cast<std::int16_t>(part.definition.field(objd::field::kInteractionGroup));
    if (group <= 0 || part.definition.field(objd::field::kMultiTileMasterId) == 0) {
        return part.id;
    }
    const std::int16_t lead = part.data[kLeadTileField];
    for (const auto& [id, other] : objects_) {
        if (!other->removed && other->data[kLeadTileField] == lead &&
            other->definition.field(objd::field::kMultiTileMasterId) != 0 &&
            static_cast<std::int16_t>(other->definition.field(objd::field::kInteractionGroup)) == -group) {
            return id;
        }
    }
    return part.id;
}

void World::countUse(const Frame& interaction) {
    constexpr std::size_t kUseCountField = 0x3E;
    if (SimObject* object = findIncludingRemoved(interaction.runningOnId)) {
        ++object->data[kUseCountField];
    }
}

void World::releaseUse(const Frame& frame) {
    constexpr std::size_t kUseCountField = 0x3E;
    if (!frame.inUseList) {
        return;
    }
    if (SimObject* object = findIncludingRemoved(frame.runningOnId)) {
        --object->data[kUseCountField];
    }
}

void World::releaseUses(const std::vector<Frame>& frames) {
    for (const Frame& f : frames) {
        releaseUse(f);
    }
}

std::vector<std::int16_t> World::removedIds() const {
    std::vector<std::int16_t> ids;
    if (removedCount_ == 0) {
        return ids;
    }
    for (const auto& [id, object] : objects_) {
        if (object->removed && !object->keptUntilUnload) {
            ids.push_back(id);
        }
    }
    return ids;
}

std::vector<std::int16_t>& World::relationship(std::int16_t from, std::int16_t to) {
    const auto [it, added] = relationships_.try_emplace({from, to});
    if (added) {
        relationshipAdded_ = true;
        if (SimObject* holder = findIncludingRemoved(from)) {
            addToRelationshipTable(holder->relationshipTable, static_cast<std::uint32_t>(static_cast<std::uint16_t>(to)));
        }
    }
    return it->second;
}

void World::purge() {
    // A relationship can only lose one of its objects when an object was removed or when it is new.
    if (removedCount_ == 0 && !relationshipAdded_) {
        return;
    }
    relationshipAdded_ = false;
    // A deleted object leaves the slot it was in (object data 2 and 3 name the container and slot).
    constexpr std::size_t kContainerField = 2, kSlotField = 3;
    for (const auto& [id, object] : objects_) {
        if (!object->removed || object->keptUntilUnload || object->data[kContainerField] <= 0) {
            continue;
        }
        if (SimObject* container = findIncludingRemoved(object->data[kContainerField])) {
            const auto slot = static_cast<std::size_t>(object->data[kSlotField]);
            if (object->data[kSlotField] >= 0 && slot < container->slots.size() && container->slots[slot] == id) {
                container->slots[slot] = 0;
            }
        }
        object->data[kContainerField] = 0;
        object->data[kSlotField] = -1;
    }
    std::erase_if(objects_, [this](const auto& entry) {
        if (entry.second->removed && !entry.second->keptUntilUnload) {
            messageSubscriptions_.dropObject(entry.first);
            std::erase(buildBuyBlockers_, entry.first);
            byId_[static_cast<std::size_t>(entry.first)] = nullptr;
            unlink(entry.first);
            leaveTypeList(*entry.second);
            return true;
        }
        return false;
    });
    std::erase_if(relationships_, [this](const auto& entry) {
        SimObject* holder = findIncludingRemoved(entry.first.first);
        if (holder != nullptr && findIncludingRemoved(entry.first.second) != nullptr) {
            return false;
        }
        if (holder != nullptr) {
            std::erase(holder->relationshipTable, static_cast<std::uint32_t>(static_cast<std::uint16_t>(entry.first.second)));
        }
        return true;
    });
    removedCount_ = 0;
}

// How many other neighbors are friends with neighbor `id` both ways and not its family: in a family
// (person data 0x3D), without person data 0x44 bit 0, no family tie (relationship 3) either way, and
// each holding the other as a friend, best friend (relationship 1 bits 4, 5) or BFF (9 bit 0). The
// game also skips neighbors of one kind not identified yet.
// A neighbor's person data as changed on this lot, else as saved, null for an unknown neighbor.
const std::vector<std::int16_t>* World::livePersonData(std::int16_t id) const {
    if (const auto it = neighborPersonData_.find(id); it != neighborPersonData_.end()) {
        return &it->second;
    }
    const SavedNeighbor* saved = neighbor(id);
    return saved ? &saved->personData : nullptr;
}

bool World::neighborPersonDataChanged(std::int16_t id) const {
    const auto now = neighborPersonData_.find(id);
    const SavedNeighbor* saved = neighbor(id);
    if (now == neighborPersonData_.end() || saved == nullptr) {
        return false;
    }
    for (std::size_t i = 0; i < now->second.size(); ++i) {
        if (now->second[i] != (i < saved->personData.size() ? saved->personData[i] : 0)) {
            return true;
        }
    }
    return false;
}

int World::pointQuarter(double fx, double fy) {
    return fx <= fy ? (fx + fy < 1 ? 0 : 1) : (fx + fy < 1 ? 3 : 2);
}

// The platform grid's region kind under (x, y) on `level`, none off the grid.
std::optional<std::int32_t> World::standingRegion(int level, double x, double y) const {
    // Points far outside any lot are refused before they become tile numbers.
    constexpr double kFarthest = 1e6;
    if (!platformRegion_ || !std::isfinite(x) || !std::isfinite(y) || x < 0 || y < 0 || x > kFarthest || y > kFarthest) {
        return std::nullopt;
    }
    const double tx = std::floor(x), ty = std::floor(y);
    return platformRegion_(level, static_cast<int>(tx), static_cast<int>(ty), pointQuarter(x - tx, y - ty));
}

float World::standingLift(int level, double x, double y) const {
    return standingRegion(level, x, y) == kStagePlatformRegion ? kStageLift : 0.0f;
}

bool World::stageAtCorner(int level, double x, double y) const {
    // Points far outside any lot are refused before they become tile numbers.
    constexpr double kFarthest = 1e6;
    if (!platformRegion_ || !std::isfinite(x) || !std::isfinite(y) || x < 0 || y < 0 || x > kFarthest || y > kFarthest) {
        return false;
    }
    struct Beside {
        int dx, dy;
        std::array<int, 2> quarters;  // the tile's two that touch the corner
    };
    static constexpr std::array<Beside, 4> kBeside{{{-1, -1, {1, 2}}, {0, -1, {0, 1}}, {0, 0, {0, 3}}, {-1, 0, {2, 3}}}};
    const int cx = static_cast<int>(std::floor(x + 0.5)), cy = static_cast<int>(std::floor(y + 0.5));
    return std::ranges::any_of(kBeside, [&](const Beside& b) {
        const int tx = cx + b.dx, ty = cy + b.dy;
        return tx >= 0 && ty >= 0 && std::ranges::any_of(b.quarters, [&](int q) { return platformRegion_(level, tx, ty, q) == kStagePlatformRegion; });
    });
}

bool World::standsInPool(int level, double x, double y) const {
    const auto region = standingRegion(level, x, y);
    return region == kPoolPlatformRegion || region == kOtherPoolPlatformRegion;
}

bool World::poolQuarter(int level, int x, int y, int quarter) const {
    if (!platformRegion_ || x < 0 || y < 0) {
        return false;
    }
    const auto region = platformRegion_(level, x, y, quarter);
    return region == kPoolPlatformRegion || region == kOtherPoolPlatformRegion;
}

bool World::inPoolWater(int level, double x, double y) const {
    constexpr double kCornerReach = 1.85;
    if (!standsInPool(level, x, y)) {
        return false;
    }
    for (const auto& c : roundedPoolCorners_) {
        if (x < c.x - 1 || x > c.x + 1 || y < c.y - 1 || y > c.y + 1) {
            continue;
        }
        // The quarter circle's centre, the block's inner corner.
        const int cx = c.direction == 2 || c.direction == 4 ? c.x + 1 : c.x - 1;
        const int cy = c.direction == 4 || c.direction == 6 ? c.y + 1 : c.y - 1;
        return std::hypot(x - cx, y - cy) < kCornerReach;
    }
    return true;
}

int World::wetCorners(int x, int y) const {
    if (!tileBounds() || !terrainHeight() || !waterHeight()) {
        return 0;
    }
    const auto& b = *tileBounds();
    int wet = 0;
    for (const auto& [cx, cy] : {std::pair{x, y}, {x, y + 1}, {x + 1, y}, {x + 1, y + 1}}) {
        if (cx < b.minX || cx > b.maxX + 1 || cy < b.minY || cy > b.maxY + 1) {
            continue;
        }
        const auto ground = terrainHeight()(cx, cy), water = waterHeight()(cx, cy);
        wet += ground && water && *ground < *water ? 1 : 0;
    }
    return wet;
}

bool World::openWater(int x, int y) const {
    constexpr int kHighestStorey = 127;  // a broken lot's bounds may name any level
    if (wetCorners(x, y) != 4) {
        return false;
    }
    for (int level = 0; platformRegion() && level <= std::min<int>(tileBounds()->maxLevel, kHighestStorey); ++level) {
        for (int quarter = 0; quarter < 4; ++quarter) {
            const auto region = platformRegion()(level, x, y, quarter);
            if (region && *region >= 0 && *region != kPoolPlatformRegion && *region != kOtherPoolPlatformRegion) {
                return false;
            }
        }
    }
    return true;
}

bool World::neighborsAreFriends(std::int16_t a, std::int16_t b) const {
    return content::neighborsAreFriends(a, b, [this](std::int16_t from, std::int16_t to, std::size_t index) {
        return std::int32_t{neighborRelationshipValue(from, to, index)};
    });
}

// See content::familyFriends. Each neighbor's family is from its person data as the lot has it.
std::int16_t World::familyFriends(std::uint32_t family) const {
    constexpr std::size_t kFamilyPersonData = 0x3D;
    if (!hood_) {
        return 0;
    }
    const auto members = hood_->familyMembers.find(family);
    if (members == hood_->familyMembers.end()) {
        return 0;
    }
    std::vector<content::FriendNeighbor> neighbors;
    for (const auto& [id, n] : hood_->neighbors) {
        const auto* data = livePersonData(id);
        neighbors.push_back({id, n.guid, data != nullptr && data->size() > kFamilyPersonData ? (*data)[kFamilyPersonData] : std::int16_t{0}});
    }
    return content::familyFriends(members->second, neighbors, [this](std::int16_t from, std::int16_t to, std::size_t index) {
        return std::int32_t{neighborRelationshipValue(from, to, index)};
    });
}

bool World::hasOwnCharacter(std::int16_t id) const {
    const SavedNeighbor* n = neighbor(id);
    return n != nullptr && !n->forType && (addedNeighbors_.contains(id) || (hasCharacterFile_ && hasCharacterFile_(id)));
}

std::int16_t World::mutualFriends(std::int16_t id) const {
    constexpr std::size_t kFamilyPersonData = 0x3D, kFlagsPersonData = 0x44;
    const auto* ids = neighbors();
    if (ids == nullptr) {
        return 0;
    }
    std::int16_t count = 0;
    for (const std::int16_t other : *ids) {
        const auto* data = livePersonData(other);
        if (other == id || data == nullptr || data->size() <= kFlagsPersonData) {
            continue;
        }
        if ((*data)[kFamilyPersonData] == 0 || ((*data)[kFlagsPersonData] & 1) != 0 || (hasCharacterFile_ && !hasOwnCharacter(other))) {
            continue;
        }
        if (neighborsAreFriends(other, id)) {
            ++count;
        }
    }
    return count;
}

// The game's rule: the first free id from the counter on, or, when that is past the number of
// neighbors, the first free id from 1. The counter then moves past the new id.
std::optional<std::int16_t> World::addNeighbor(SavedNeighbor neighbor) {
    if (!hood_) {
        return std::nullopt;
    }
    const std::set<std::int16_t>& ids = hood_->neighborIds;
    auto firstFree = [&](int from) {
        int id = std::max(from, 1);
        while (id <= INT16_MAX && ids.contains(static_cast<std::int16_t>(id))) {
            ++id;
        }
        return id;
    };
    int id = firstFree(nextNeighborId_);
    if (id > static_cast<int>(ids.size()) && id != nextNeighborId_) {
        id = firstFree(1);
        if (id >= nextNeighborId_) {
            nextNeighborId_ = static_cast<std::int16_t>(std::min(id + 1, int{INT16_MAX}));
        }
    } else {
        nextNeighborId_ = static_cast<std::int16_t>(std::min(id + 1, int{INT16_MAX}));
    }
    if (id > INT16_MAX) {
        return std::nullopt;
    }
    const auto newId = static_cast<std::int16_t>(id);
    SavedNeighborhood& hood = ownNeighborhood();
    hood.neighborIds.insert(newId);
    hood.neighbors[newId] = std::move(neighbor);
    addedNeighbors_.insert(newId);
    return newId;
}

void World::dropAddedNeighbor(std::int16_t id) {
    if (addedNeighbors_.erase(id) == 0) {
        return;
    }
    SavedNeighborhood& hood = ownNeighborhood();
    const auto touches = [id](const auto& r) { return r.first.first == id || r.first.second == id; };
    std::erase_if(neighborRelationships_, touches);
    std::erase_if(hood.relationships, touches);
    hood.familyTies.erase(id);
    for (auto& [neighbor, ties] : hood.familyTies) {
        std::erase_if(ties, [id](const famt::Tie& tie) { return tie.other == id; });
    }
    if (const auto it = hood.neighbors.find(id); it != hood.neighbors.end()) {
        for (auto& [family, members] : hood.familyMembers) {
            std::erase(members, it->second.guid);
        }
        hood.neighbors.erase(it);
    }
    hood.neighborIds.erase(id);
    neighborPersonData_.erase(id);
    firstNames_.erase(id);
    surnames_.erase(id);
}

void World::addFamily(std::uint32_t family) {
    if (hood_ && !hood_->familyLots.contains(family)) {
        ownNeighborhood().familyLots[family] = 0;
        removedFamilies_.erase(family);
    }
}

std::optional<std::uint32_t> World::makeFamily(std::string name, bool college, std::int32_t funds) {
    constexpr std::uint32_t kFirstSpecialFamily = 32000;
    if (!hood_) {
        return std::nullopt;
    }
    // The next save still deletes the records of a family removed this run, so its number isn't free.
    // Nor is that of a family without members, whose record is still there.
    std::uint32_t family = 1;
    while (hasFamily(family) || removedFamilies_.contains(family) || hood_->emptyFamilies.contains(family)) {
        ++family;
    }
    if (family >= kFirstSpecialFamily) {
        return std::nullopt;
    }
    SavedNeighborhood& hood = ownNeighborhood();
    hood.familyLots[family] = 0;
    hood.familyNames[family] = std::move(name);
    hood.familyFunds[family] = funds;
    hood.familySavedFunds[family] = funds;
    std::int32_t highest = 0;
    for (const auto& [id, rank] : hood.familyRanks) {
        highest = std::max(highest, rank);
    }
    hood.familyRanks[family] = highest < std::numeric_limits<std::int32_t>::max() ? highest + 1 : highest;
    if (college) {
        hood.studentFamilies.insert(family);
    } else {
        hood.studentFamilies.erase(family);
    }
    madeFamilies_.insert(family);
    return family;
}

void World::closeGreekHouse(std::int32_t lot) {
    static constexpr std::array<std::uint32_t, 2> kMemberTokens{0x0EAA2454, 0x2EAA244C};
    const auto ofThisHouse = [lot](std::uint32_t guid, std::int32_t home) {
        return std::ranges::find(kMemberTokens, guid) != kMemberTokens.end() && home == lot;
    };
    // Only the inventories holding such a token are taken into use, as those are then saved.
    std::set<std::int32_t> members;
    for (const auto& [key, inventory] : inventories_) {
        if (key.first == InventoryKind::Neighbor) {
            members.insert(key.second);
        }
    }
    if (hood_ && hood_->record) {
        for (const auto& [id, inventory] : hood_->record->neighbors) {
            if (std::ranges::any_of(inventory.singular, [&](const auto& token) { return !token.properties.empty() && ofThisHouse(token.guid, token.properties[0]); })) {
                members.insert(id);
            }
        }
    }
    for (const std::int32_t id : members) {
        if (Inventory* inventory = this->inventory(InventoryKind::Neighbor, id)) {
            std::erase_if(inventory->singular, [&](const auto& token) { return token && !token->properties.empty() && ofThisHouse(token->guid, token->properties[0]); });
        }
    }
    changeLotType(lot, lot_type::kResidential);
}

void World::moveFamilyOut(std::uint32_t family) {
    constexpr std::uint32_t kFurnishingsLeftOut = 8;
    const auto lots = familyLotIds(family);
    if (!lots || lots->home == 0) {
        return;
    }
    if (placedLotType(lots->home) == lot_type::kGreekHouse) {
        closeGreekHouse(lots->home);
    }
    SavedNeighborhood& hood = ownNeighborhood();
    hood.familyLots[family] = 0;
    hood.familyCurrentLots[family] = 0;
    setLotFlags(lots->home, kFurnishingsLeftOut, true);
    setLotOwner(lots->home, 0);
}

void World::removeFamily(std::uint32_t family) {
    if (!hasFamily(family)) {
        return;
    }
    SavedNeighborhood& hood = ownNeighborhood();
    for (auto* lots : {&hood.familyLots, &hood.familyCurrentLots, &hood.familyVacationLots, &hood.familyFunds, &hood.familySavedFunds,
                       &hood.familyRanks, &familyFunds_, &savedFunds_}) {
        lots->erase(family);
    }
    hood.familyMembers.erase(family);
    familyWardrobes_.erase(family);
    addedToWardrobes_.erase(family);
    familyHomeFlags_.erase(family);
    madeFamilies_.erase(family);
    removedFamilies_.insert(family);
}

void World::moveFamilyIn(std::uint32_t family) {
    if (hood_ && lotNumber_) {
        SavedNeighborhood& hood = ownNeighborhood();
        hood.familyLots[family] = *lotNumber_;
        hood.familyCurrentLots[family] = *lotNumber_;
    }
}

void World::addFamilyMember(std::uint32_t family, std::uint32_t guid) {
    if (!hood_) {
        return;
    }
    auto& members = ownNeighborhood().familyMembers[family];
    if (std::ranges::find(members, guid) == members.end()) {
        members.push_back(guid);
    }
}

namespace {

auto keyTie(const scenegraph::Link& k) {
    return std::tie(k.type, k.group, k.instance, k.instanceHigh);
}

} // namespace

const std::vector<scenegraph::Link>& World::familyWardrobe(std::uint32_t family) const {
    static const std::vector<scenegraph::Link> kNone;
    const auto it = familyWardrobes_.find(family);
    return it != familyWardrobes_.end() ? it->second : kNone;
}

bool World::familyWardrobeHas(std::uint32_t family, const scenegraph::Link& key) const {
    const auto it = familyWardrobes_.find(family);
    return it != familyWardrobes_.end() && std::ranges::binary_search(it->second, keyTie(key), {}, keyTie);
}

void World::addToFamilyWardrobe(std::uint32_t family, const scenegraph::Link& key) {
    constexpr std::uint32_t kFirstFamily = 1, kLastFamily = 31999;
    if (family < kFirstFamily || family > kLastFamily) {
        return;
    }
    const auto addTo = [&key](std::vector<scenegraph::Link>& list) {
        const auto at = std::ranges::lower_bound(list, keyTie(key), {}, keyTie);
        if (at != list.end() && keyTie(*at) == keyTie(key)) {
            return false;
        }
        list.insert(at, key);
        return true;
    };
    if (addTo(familyWardrobes_[family])) {
        addTo(addedToWardrobes_[family]);
    }
}

void World::removeFamilyMember(std::uint32_t family, std::uint32_t guid) {
    if (!hood_ || std::ranges::find(familyMemberGuids(family), guid) == familyMemberGuids(family).end()) {
        return;
    }
    std::erase(ownNeighborhood().familyMembers[family], guid);
}

void World::removeFamilyTie(std::int16_t a, std::int16_t b) {
    if (!hood_) {
        return;
    }
    auto& ties = ownNeighborhood().familyTies;
    const auto removeFirst = [](std::vector<famt::Tie>& list, std::int16_t other) {
        if (const auto it = std::ranges::find(list, other, &famt::Tie::other); it != list.end()) {
            list.erase(it);
        }
    };
    removeFirst(ties[a], b);
    removeFirst(ties[b], a);
}

void World::unlinkNeighbor(std::int16_t id) {
    constexpr std::size_t kFamilyPersonData = 0x3D, kUnlinkedPersonData = 0xA5;
    std::vector<std::int16_t>* data = neighborPersonData(id);
    if (data == nullptr) {
        return;
    }
    const auto touches = [id](const auto& r) { return r.first.first == id || r.first.second == id; };
    std::erase_if(neighborRelationships_, touches);
    if (std::ranges::any_of(hood_->relationships, touches)) {
        std::erase_if(ownNeighborhood().relationships, touches);
    }
    (*data)[kUnlinkedPersonData] = 1;
    (*data)[kFamilyPersonData] = 0;
    unlinkedNeighbors_.insert(id);
    constexpr std::uint32_t kBusinessFlag = 0x40;
    const auto owners = hood_->lotOwners;
    for (const auto& [lot, owner] : owners) {
        if (owner == id) {
            setLotOwner(lot, 0);
            setLotFlags(lot, kBusinessFlag, false);
        }
    }
}

// A neighbor's ties are kept by type, in the order they were added within a type. A father, mother
// or spouse tie replaces the one of its type. A child or sibling tie is added unless it is already
// there. False when nothing was added.
namespace {

bool addFamilyTie(std::vector<famt::Tie>& ties, famt::TieType type, std::int16_t other) {
    const auto t = static_cast<std::uint32_t>(type);
    const bool many = type == famt::TieType::Child || type == famt::TieType::Sibling;
    const auto sameType = std::ranges::find(ties, t, &famt::Tie::type);
    if (!many && sameType != ties.end()) {
        sameType->other = other;
        return true;
    }
    if (many && std::ranges::find_if(ties, [&](const famt::Tie& tie) { return tie.type == t && tie.other == other; }) != ties.end()) {
        return false;
    }
    const auto after = std::ranges::find_if(ties, [&](const famt::Tie& tie) { return tie.type > t; });
    ties.insert(after, famt::Tie{t, other});
    return true;
}

std::optional<std::int16_t> firstFamilyTie(const std::vector<famt::Tie>& ties, famt::TieType type) {
    const auto it = std::ranges::find(ties, static_cast<std::uint32_t>(type), &famt::Tie::type);
    return it != ties.end() ? std::optional{it->other} : std::nullopt;
}

// Built before main, so a debug build's per-test leak check never sees its allocation.
const std::vector<std::int16_t> kNoNamesAsked;

} // namespace

void World::askNames(std::int16_t asker, std::vector<std::int16_t> neighbors) {
    const auto own = std::ranges::find_if(nameRequests_, [&](const NameRequest& r) { return r.asker == asker; });
    if (own != nameRequests_.end()) {
        if (own->state != NameRequest::State::Shown) {
            return;
        }
        nameRequests_.erase(own);
    }
    nameRequests_.push_back({asker, std::move(neighbors), NameRequest::State::Waiting});
    showNextNames();
}

const std::vector<std::int16_t>& World::namesAsked() const {
    const auto shown = std::ranges::find_if(nameRequests_, [](const NameRequest& r) { return r.state == NameRequest::State::Shown; });
    return shown != nameRequests_.end() ? shown->neighbors : kNoNamesAsked;
}

std::optional<bool> World::takeNamesAnswer(std::int16_t asker) {
    const auto own = std::ranges::find_if(nameRequests_, [&](const NameRequest& r) { return r.asker == asker; });
    if (own == nameRequests_.end()) {
        return false;
    }
    if (own->state != NameRequest::State::Ok && own->state != NameRequest::State::Cancelled) {
        return std::nullopt;
    }
    const bool ok = own->state == NameRequest::State::Ok;
    nameRequests_.erase(own);
    return ok;
}

void World::showNextNames() {
    if (std::ranges::any_of(nameRequests_, [](const NameRequest& r) { return r.state == NameRequest::State::Shown; })) {
        return;
    }
    const auto next = std::ranges::find_if(nameRequests_, [](const NameRequest& r) { return r.state == NameRequest::State::Waiting; });
    if (next != nameRequests_.end()) {
        next->state = NameRequest::State::Shown;
    }
}

void World::markShiftClick(SimObject& object, bool shift) {
    object.shiftClicked = shift;
    const std::int16_t lead = object.data[0x13];
    if (lead == 0) {
        return;
    }
    for (const auto& [id, other] : objects_) {
        if (id == lead || other->data[0x13] == lead) {
            other->shiftClicked = shift;
        }
    }
}

void World::answerNames(bool ok, const std::vector<std::string>& names) {
    const auto shown = std::ranges::find_if(nameRequests_, [](const NameRequest& r) { return r.state == NameRequest::State::Shown; });
    if (shown == nameRequests_.end()) {
        return;
    }
    if (ok) {
        const auto& asked = shown->neighbors;
        for (std::size_t i = 0; i < asked.size() && i < names.size(); ++i) {
            if (asked[i] == 0) {
                continue;
            }
            const std::string& name = names[i];
            const std::size_t first = name.find_first_not_of(" \t");
            const std::size_t last = name.find_last_not_of(" \t");
            renameFirstName(asked[i], first == std::string::npos ? std::string{} : name.substr(first, last - first + 1));
        }
    }
    shown->state = ok ? NameRequest::State::Ok : NameRequest::State::Cancelled;
    showNextNames();
}

// A neighbor never ties to itself. Any tie between the two goes first. A new father or mother also
// becomes the sibling of the parent's other children. A new spouse ends both old marriages. A child
// gets `b` as father, or as mother when it has a father, and can't be given a third parent. The
// recursion is at most two deep (child, then parent, then sibling).
bool World::setFamilyTie(std::int16_t a, std::int16_t b, famt::TieType type) {
    if (!hood_ || a == b) {
        return false;
    }
    auto& all = ownNeighborhood().familyTies;
    all[a];
    all[b];
    removeFamilyTie(a, b);
    switch (type) {
    case famt::TieType::Father:
    case famt::TieType::Mother: {
        bool took = true;
        for (const std::int16_t child : familyTies(a, famt::TieType::Child)) {
            if (child != b) {
                took = setFamilyTie(b, child, famt::TieType::Sibling) && took;
            }
        }
        addFamilyTie(all[a], famt::TieType::Child, b);
        addFamilyTie(all[b], type, a);
        return took;
    }
    case famt::TieType::Spouse:
        if (const auto old = firstFamilyTie(all[a], famt::TieType::Spouse)) {
            removeFamilyTie(a, *old);
        }
        if (const auto old = firstFamilyTie(all[b], famt::TieType::Spouse)) {
            removeFamilyTie(b, *old);
        }
        addFamilyTie(all[a], famt::TieType::Spouse, b);
        addFamilyTie(all[b], famt::TieType::Spouse, a);
        return true;
    case famt::TieType::Sibling:
        addFamilyTie(all[a], famt::TieType::Sibling, b);
        addFamilyTie(all[b], famt::TieType::Sibling, a);
        return true;
    case famt::TieType::Child:
        if (!firstFamilyTie(all[a], famt::TieType::Father)) {
            return setFamilyTie(b, a, famt::TieType::Father);
        }
        if (!firstFamilyTie(all[a], famt::TieType::Mother)) {
            return setFamilyTie(b, a, famt::TieType::Mother);
        }
        return false;
    }
    return false;
}

// The saved neighborhood is shared, so the first change makes this world its own copy.
SavedNeighborhood& World::ownNeighborhood() {
    if (!ownHood_) {
        ownHood_ = std::make_shared<SavedNeighborhood>(*hood_);
        hood_ = ownHood_;
    }
    return *ownHood_;
}

void World::setNeighborhoodSeasons(std::int32_t id, const std::array<std::int32_t, 4>& seasons) {
    if (neighborhoodById(id) == nullptr) {
        return;
    }
    std::map<std::int32_t, nhoodid::NeighborhoodId> all = *hood_->allNeighborhoods;
    all.at(id).seasons = seasons;
    ownNeighborhood().allNeighborhoods = std::make_shared<const std::map<std::int32_t, nhoodid::NeighborhoodId>>(std::move(all));
}

void World::setGroupName(int line, std::string name) {
    if (!hood_ || line < 1) {
        return;
    }
    auto& names = ownNeighborhood().groupNames;
    const auto at = static_cast<std::size_t>(line - 1);
    if (names.size() <= at) {
        names.resize(at + 1);
    }
    names[at] = std::move(name);
    changedGroupNames_.insert(line);
}

void World::setNextGroupNumber(std::int32_t number) {
    if (hood_) {
        ownNeighborhood().nextGroupNumber = number;
        groupNumberChanged_ = true;
    }
}

std::optional<std::int16_t> World::neighborData(std::int16_t neighborId, std::uint16_t field) const {
    const SavedNeighbor* n = neighbor(neighborId);
    if (n == nullptr) {
        return std::int16_t{0};
    }
    switch (field) {
    case 0: {
        const auto [cached, added] = simOfNeighbor_.try_emplace(n->guid, std::int16_t{0});
        if (added) {
            for (const auto& [id, o] : objects_) {
                // One being deleted is only back while its last trees run.
                if (!o->removed && !o->deleting && o->isPerson() && o->definition.guid() == n->guid) {
                    cached->second = id;
                    break;
                }
            }
        }
        return cached->second;
    }
    case 1: {
        const auto family = playedFamily();
        if (!family) {
            return std::int16_t{0};
        }
        const auto members = familyMemberGuids(*family);
        return static_cast<std::int16_t>(std::find(members.begin(), members.end(), n->guid) != members.end());
    }
    case 2:
        return n->personData.size() > kLifeStagePersonData ? n->personData[kLifeStagePersonData] : std::int16_t{0};
    case 3:
    case 4:
        return std::int16_t{0};
    case 5:
        return mutualFriends(neighborId);
    case 6:
    case 7:
    case 8:
    case 9:
    case 10: {
        // From the neighbor's family (person data 0x3D): 6 its lot ("house number"). 9 its friends.
        // 7, 8 and 10 bits 0, 1 and 3 of its flags, only while it has a lot. 0 without a family.
        constexpr std::size_t kFamilyPersonData = 0x3D;
        const auto live = neighborPersonData_.find(neighborId);
        const std::vector<std::int16_t>& data = live != neighborPersonData_.end() ? live->second : n->personData;
        if (data.size() <= kFamilyPersonData || !hood_) {
            return std::int16_t{0};
        }
        const auto familyId = static_cast<std::uint16_t>(data[kFamilyPersonData]);
        const auto lot = hood_->familyLots.find(familyId);
        if (lot == hood_->familyLots.end()) {
            return std::int16_t{0};
        }
        if (field == 6) {
            return static_cast<std::int16_t>(lot->second);
        }
        if (field == 9) {
            return familyId == 0 ? std::int16_t{0} : familyFriends(familyId);
        }
        if (familyId == 0 || lot->second == 0) {
            return std::int16_t{0};
        }
        const int bit = field == 7 ? 0 : field == 8 ? 1 : 3;
        return static_cast<std::int16_t>((familyFlags(familyId) >> bit) & 1);
    }
    default:
        return std::nullopt;
    }
}

} // namespace ts2::sim
