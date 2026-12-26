#include "diag/log.hpp"
#include "formats/object_archive.hpp"
#include "sim/lot_world.hpp"
#include "sim/object_reset.hpp"
#include "sim/stored_objects.hpp"
#include "sim/vm_execution.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <map>

namespace ts2::sim::vm_detail {

namespace {

constexpr std::size_t kObjectIdField = 0x0B, kContainerField = 0x02, kSlotField = 0x03;

// Gives `made` what an archive keeps of `archived`, an object of the same type.
void takeArchivedState(SimObject& made, const SimObject& archived) {
    made.attributes = archived.attributes;
    made.semiAttributes = archived.semiAttributes;
    made.data = archived.data;
    made.dataTables = archived.dataTables;
    made.dataTablesChanged = !made.dataTables.empty();
    made.drawnHeight = archived.drawnHeight;
    made.thread.temps = archived.thread.temps;
    made.token = archived.token;
    made.tokenSource = archived.tokenSource;
    made.arrays = archived.arrays;
    made.arrayIterators = archived.arrayIterators;
    made.slots = archived.slots;
    made.materialNames = archived.materialNames;
    made.savedMaterialNames = archived.savedMaterialNames;
    made.recolours = archived.recolours;
    made.model = archived.model;
    made.storedShapes = archived.storedShapes;
    made.materialChanges = archived.materialChanges;
    ++made.materialVersion;
}

// The objects an archived object is made of: a multi-tile object's parts, lead first, or the object
// alone. Each starts with its type's counts, out of the world. None for a multi-tile master without
// a lead part.
std::vector<SimObject*> makeArchived(World& world, CodeSource& code, const ObjectType& type) {
    std::vector<const ObjectType*> types{&type};
    if (type.definition.isMultiTileMaster()) {
        types = code.multiTileParts(type);
        if (types.empty()) {
            return {};
        }
    }
    std::vector<SimObject*> made;
    for (const ObjectType* t : types) {
        SimObject& object = world.create(t->group, t->definition, containerSlotsOf(code, *t));
        object.data[kTargetSlotCountField] = targetSlotCount(*t);
        object.data[kSemiAttributeCountField] = semiAttributeCount(code, *t);
        made.push_back(&object);
    }
    return made;
}

void takePictures(World& world, const archive::Record& record, std::uint32_t archive, std::int16_t owner) {
    for (StoredPicture& stored : storedPictures(world, record, archive, owner)) {
        if (stored.ofLot) {
            world.showSavedLotPicture(stored.picture);
        } else {
            world.addLotPicture(std::move(stored.picture));
        }
    }
}

} // namespace

// Restores the objects of the object archive `archive`, as the game does when a token that names an
// archive is made into an object again. An archive put away this session and not saved yet gives
// back its own objects, unless they never left the lot: a shop archives what stays on its shelf, and
// what it takes out are new objects. Otherwise each archived object is made from its type
// (a multi-tile one with all its parts, its saved parts loaded into them in order) and given its
// saved state. Ids it saved are then mapped to the new ones: its own id and lead, its container
// (object data 0x02, 0x5A and 0x5F) and what its slots hold, an id not in the archive becoming 0.
// Its scripts then change the ids they keep themselves (see tellIdChanges).
// Every object is taken out of the world with its stack restarted at Main and runs its Load function
// (OBJf entry 2) with `params`. The first object, outside any container, faces direction 2 last.
// Returns its id, 0 when the archive is missing or its first object can't be made.
std::int16_t Execution::restoreArchive(std::uint32_t archiveId, std::span<const std::int16_t> params) {
    // The Load functions' second and third values are the inventory's kind and owner. A neighbor's
    // own inventory (kind 3) keeps its archives in the Sim's character file.
    constexpr std::int16_t kNeighborInventory = 3;
    const std::int16_t owner = params.size() > 2 && params[1] == kNeighborInventory ? params[2] : 0;
    // It stays waiting until the inventory's commit, which hides its objects again when they weren't
    // put down.
    const World::PendingArchive* pending = world().findPendingArchive(archiveId, owner);
    if (pending != nullptr && !pending->putAway) {
        world().keepOnlyCopied(archiveId, owner);
    }
    if (pending != nullptr && pending->copied && pending->record.empty()) {
        return restoreCopied(*pending, params);
    }
    if (pending != nullptr && !pending->copied) {
        std::vector<std::vector<SimObject*>> kept;
        std::map<std::int16_t, std::int16_t> sameIds;
        for (const World::PendingObject& object : pending->objects) {
            std::vector<SimObject*> parts;
            for (const std::int16_t id : object.parts) {
                if (SimObject* part = world().findIncludingRemoved(id)) {
                    world().restoreKept(*part);
                    // Putting it away ran its "CT - Handle Delete For Personal Inventory", which marks
                    // it as gone. It comes back as it was archived.
                    for (const SimObject& archived : pending->state) {
                        if (archived.id == id) {
                            part->attributes = archived.attributes;
                            part->semiAttributes = archived.semiAttributes;
                        }
                    }
                    parts.push_back(part);
                    sameIds[id] = id;
                }
            }
            if (!parts.empty()) {
                kept.push_back(std::move(parts));
            }
        }
        return kept.empty() ? 0 : settleRestored(kept, sameIds, params);
    }
    const auto bytes = pending != nullptr ? std::optional(pending->record)
                       : archiveId >= 1   ? world().archive(archiveId, owner)
                                          : std::nullopt;
    const auto record = bytes ? archive::readRecord(*bytes) : std::nullopt;
    if (!record || record->objects.empty()) {
        return 0;
    }
    takePictures(world(), *record, archiveId, owner);
    std::vector<std::vector<SimObject*>> objects;  // each archived object's parts, lead first
    std::map<std::int16_t, std::int16_t> newIds;   // saved id -> new id
    for (const archive::Object& archived : record->objects) {
        const ObjectType* type = code_.objectType(archived.guid);
        std::vector<SimObject*> parts = type != nullptr ? makeArchived(world(), code_, *type) : std::vector<SimObject*>{};
        if (parts.empty()) {
            // The game makes Placeholder objects for a type it doesn't have, which isn't ported yet.
            diag::warnOnce("simulation: an archived object whose type is missing or has no lead part is left out");
            if (objects.empty()) {
                return 0;
            }
            continue;
        }
        for (std::size_t i = 0; i < parts.size() && i < archived.parts.size(); ++i) {
            const ObjectType* partType = code_.objectType(parts[i]->definition.guid());
            for (const std::string& problem : applySavedState(*parts[i], archived.parts[i].state, code_, partType ? *partType : *type)) {
                diag::warnOnce("simulation: an archived object: " + problem);
            }
            parts[i]->dataTables = tablesOf(archived.parts[i].values);
            parts[i]->dataTablesChanged = !parts[i]->dataTables.empty();
            newIds[archived.parts[i].state.data[kObjectIdField]] = parts[i]->id;
        }
        // The lead's model looks as it did when it was put away: burnt food stays burnt.
        SimObject& lead = *parts.front();
        lead.materialChanges = storedMaterials(archived);
        lead.storedShapes = storedShapes(archived.scene.object);
        ++lead.materialVersion;
        objects.push_back(std::move(parts));
    }
    return settleRestored(objects, newIds, params);
}

// Makes the objects of a copied archive that isn't saved yet: new ones of the same types with what the
// archive keeps of each. Returns the first one's id, 0 when one can't be made.
std::int16_t Execution::restoreCopied(const World::PendingArchive& copy, std::span<const std::int16_t> params) {
    std::vector<std::vector<SimObject*>> objects;
    std::map<std::int16_t, std::int16_t> newIds;
    for (const World::PendingObject& object : copy.objects) {
        const ObjectType* type = code_.objectType(object.guid);
        const std::vector<SimObject*> made = type != nullptr ? makeArchived(world(), code_, *type) : std::vector<SimObject*>{};
        for (std::size_t i = 0; i < made.size() && i < object.parts.size(); ++i) {
            const auto state = std::ranges::find(copy.state, object.parts[i], &SimObject::id);
            if (state != copy.state.end()) {
                takeArchivedState(*made[i], *state);
            }
            newIds[object.parts[i]] = made[i]->id;
        }
        if (!made.empty()) {
            objects.push_back(made);
        } else if (objects.empty()) {
            return 0;
        }
    }
    return objects.empty() ? std::int16_t{0} : settleRestored(objects, newIds, params);
}

// Runs the object's "CT - Handle Object ID Change" tree, if it has one, for each id that changed, with
// the old id and the new one, so that it can change the ids its attributes keep. As one object's new id
// can be another's old id, every id is first changed to a number past all ids, then to the new id.
void Execution::tellIdChanges(SimObject& part, const std::map<std::int16_t, std::int16_t>& newIds) {
    const auto tree = code_.treeNamed(part.group, "CT - Handle Object ID Change");
    if (!tree || !runOnObject) {
        return;
    }
    constexpr int kPastAllIds = 100;
    const int offset = world().highestId() + kPastAllIds;
    for (const bool toNewId : {false, true}) {
        for (const auto& [saved, now] : newIds) {
            if (saved != now) {
                const auto between = static_cast<std::int16_t>(now + offset);
                const std::array<std::int16_t, 2> change{toNewId ? between : saved, toNewId ? now : between};
                runOnObject(part, part.group, *tree, part.id, change);
            }
        }
    }
}

// Maps the restored objects' saved ids through `newIds` and settles them, as restoreArchive
// describes. Returns the first object's id.
std::int16_t Execution::settleRestored(const std::vector<std::vector<SimObject*>>& objects, std::map<std::int16_t, std::int16_t> newIds,
                                       std::span<const std::int16_t> params) {
    // An id that isn't in the archive is kept in the map as 0, so the scripts hear of it too.
    const auto remapped = [&](std::int16_t saved) { return newIds[saved]; };
    constexpr std::size_t kSlotOwnerFields[] = {kContainerField, 0x5A, 0x5F}, kClearedFields[] = {0x19, 0x3E};
    for (const auto& parts : objects) {
        for (SimObject* part : parts) {
            part->data[kObjectIdField] = part->id;
            part->data[kLeadTileField] = part->id;
            for (const std::size_t field : kSlotOwnerFields) {
                part->data[field] = remapped(part->data[field]);
            }
            for (std::int16_t& held : part->slots) {
                held = held != 0 ? remapped(held) : std::int16_t{0};
            }
            for (const std::size_t field : kClearedFields) {
                part->data[field] = 0;
            }
            tellIdChanges(*part, newIds);
            part->data[kLeadTileField] = parts.front()->id;
        }
    }
    SimObject& first = *objects.front().front();
    first.data[kContainerField] = 0;
    first.data[kSlotField] = -1;
    constexpr std::size_t kPlacementFlagsField = 0x08, kUseCountField = 0x3E;
    constexpr std::int16_t kPlacedFlags = 0x120;
    for (const auto& parts : objects) {
        for (SimObject* part : parts) {
            part->data[kPlacementFlagsField] &= static_cast<std::int16_t>(~kPlacedFlags);
            part->data[kUseCountField] = 0;
            part->data[kRoomDataField] = -1;
            part->x = kOffLot;
            part->y = kOffLot;
            part->level = 1;
            part->tile.reset();
            if (const ObjectType* type = code_.objectType(part->definition.guid())) {
                restartMain(*part, *type, code_);
            }
        }
    }
    constexpr std::uint16_t kLoad = 2;  // OBJf entry
    for (const auto& parts : objects) {
        for (SimObject* part : parts) {
            const ObjectType* type = code_.objectType(part->definition.guid());
            const auto* functions = type ? code_.objectFunctions(*type) : nullptr;
            if (functions != nullptr && kLoad < functions->size() && (*functions)[kLoad].action != 0 && runOnObject) {
                runOnObject(*part, type->group, (*functions)[kLoad].action, 0, params);
            }
        }
    }
    // Turned to face direction 2, its parts and what its slots hold by the same turn.
    constexpr std::int16_t kRestoredFacing = 2;
    const auto turn = static_cast<std::int16_t>(((10 - kRestoredFacing) & 7) - first.data[kDirectionField]);
    for (SimObject* part : objects.front()) {
        part->data[kDirectionField] = static_cast<std::int16_t>((part->data[kDirectionField] + turn) & 7);
        for (const std::int16_t held : part->slots) {
            if (SimObject* h = held > 0 ? world().find(held) : nullptr) {
                h->data[kDirectionField] = static_cast<std::int16_t>((h->data[kDirectionField] + turn) & 7);
            }
        }
    }
    return first.id;
}

// A new object of a type, out of the world, started as Create New Object Instance starts one (Init,
// then Main). None for a type the game doesn't make this way: Sims and OBJD types 0x10 and 0x11.
std::int16_t Execution::createOutOfWorld(std::uint32_t guid) {
    const ObjectType* type = code_.objectType(guid);
    constexpr std::uint16_t kSimType = 2, kRefusedTypes[] = {kSimType, 0x10, 0x11};
    if (type == nullptr ||
        std::find(std::begin(kRefusedTypes), std::end(kRefusedTypes), type->definition.field(objd::field::kType)) != std::end(kRefusedTypes)) {
        return 0;
    }
    std::vector<SimObject*> made = makeArchived(world(), code_, *type);
    if (made.empty()) {
        return 0;
    }
    for (SimObject* part : made) {
        stampBirth(*part);
        part->data[kRoomDataField] = -1;
        part->data[kLeadTileField] = made.size() > 1 ? made.front()->id : part->data[kLeadTileField];
    }
    if (made.size() > 1) {
        constexpr std::size_t kCurrentValueField = 0x29;
        made.front()->data[kCurrentValueField] = static_cast<std::int16_t>(type->definition.field(objd::field::kPrice));
        if (startCreatedParts) {
            startCreatedParts(made);
        }
    } else {
        if (startCreated) {
            startCreated(*made.front(), *type);
        }
        giveValue(*made.front());
    }
    return made.front()->id;
}

} // namespace ts2::sim::vm_detail
