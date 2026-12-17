#include "sim/vm_execution.hpp"

#include <algorithm>

namespace ts2::sim::vm_detail {

namespace {

constexpr std::size_t kContainerField = 0x02;
// The token that lists a grave for its lot, and its properties: the lot and the lot's neighborhood.
constexpr std::uint32_t kGraveToken = 0xCF6FF511;
constexpr std::size_t kGraveLot = 0, kGraveNeighborhood = 4;

// Appends what an object archive of `object` holds: the object, a multi-tile one as its parts in the
// order the game makes them, then unless `noSlotContents` what each part's slots hold, depth first and
// archived the same way. False for a Sim, which the game never archives, and for a multi-tile object
// with a part missing.
bool addArchived(World& world, CodeSource& code, const SimObject& object, bool noSlotContents, std::vector<World::PendingObject>& out,
                 int depth = 0) {
    constexpr int kDepthLimit = 8;  // slots inside slots
    if (object.isPerson() || depth >= kDepthLimit) {
        return false;
    }
    const SimObject* lead = &object;
    if (object.definition.field(objd::field::kMultiTileMasterId) != 0 && !object.definition.isMultiTileMaster() && object.data[kLeadTileField] > 0) {
        lead = world.find(object.data[kLeadTileField]);
        if (lead == nullptr) {
            return false;
        }
    }
    // A broken save can hold two objects in each other's slots, so each is archived once.
    const bool alreadyIn = std::any_of(out.begin(), out.end(), [&](const World::PendingObject& o) {
        return std::find(o.parts.begin(), o.parts.end(), lead->id) != o.parts.end();
    });
    if (alreadyIn) {
        return true;
    }
    const ObjectType* type = code.objectType(lead->definition.guid());
    const ObjectType* master = type != nullptr ? code.multiTileMaster(*type) : nullptr;
    World::PendingObject archived{lead->definition.guid(), {lead->id}};
    if (master != nullptr) {
        archived = {master->definition.guid(), {}};
        for (const ObjectType* partType : code.multiTileParts(*master)) {
            const auto ids = world.idsIncludingRemoved([&](const SimObject& p) {
                return !p.removed && p.data[kLeadTileField] == lead->id && p.definition.guid() == partType->definition.guid() &&
                       std::find(archived.parts.begin(), archived.parts.end(), p.id) == archived.parts.end();
            });
            if (ids.empty()) {
                return false;
            }
            archived.parts.push_back(ids.front());
        }
        if (archived.parts.empty() || archived.parts.front() != lead->id) {
            return false;
        }
    }
    const std::vector<std::int16_t> parts = archived.parts;
    out.push_back(std::move(archived));
    if (noSlotContents) {
        return true;
    }
    for (const std::int16_t id : parts) {
        const SimObject* part = world.find(id);
        for (const std::int16_t held : part != nullptr ? part->slots : std::vector<std::int16_t>{}) {
            const SimObject* inside = held > 0 ? world.find(held) : nullptr;
            if (inside != nullptr && inside->data[kContainerField] == id) {
                addArchived(world, code, *inside, false, out, depth + 1);
            }
        }
    }
    return true;
}

// Whether a token is the hidden copy of a death memory, which Sims gossip with, and names no owner.
// Pleasantview and Strangetown ship with a few.
bool isOwnerlessDeathGossip(const InventoryToken& token) {
    constexpr std::uint32_t kDeathMemory = 0x0C8CB8A4, kFamilyDeathMemory = 0x4DBF998E;
    constexpr std::uint16_t kVisible = 0x01, kMemory = 0x02;
    constexpr std::size_t kOwner = 4;  // a neighbor id
    return (token.guid == kDeathMemory || token.guid == kFamilyDeathMemory) && (token.flags & (kVisible | kMemory)) == kMemory &&
           token.properties.size() > kOwner && token.properties[kOwner] == 0;
}

} // namespace

// Manage Inventory. Byte 0: the inventory (bits 0-2: global, lot, family, neighbor, game-wide,
// bit 3: counted tokens), its id from owner byte 1 / data 2-3. Byte 4 is the operation, bytes 5-8
// a GUID (0: the stack object's, for the operations that need one). Byte 9 with byte 0 bits
// 4-5 gives a flags value and mask for singular tokens ((flags & mask) == value, and marked tokens
// never match), and the kind of a counted token. Owner byte 10 / data 11-12 is an index
// (counted from 1), owner byte 13 / data 14-15 a value or the result, owner byte 6 / data 7-8 a
// second index.
bool Execution::manageInventory(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const std::uint8_t op = o[4];
    SimObject& self = me();
    bool counted = (o[0] & 0x08) != 0;
    int kind = o[0] & 0x07;
    std::int16_t id = 0;
    if (counted || op != 9) {
        id = read(o[1], word(o, 2), f);
    } else {
        kind = self.tokenSource.kind;
        id = self.tokenSource.id;
        counted = self.tokenSource.counted != 0;
    }
    Inventory* inventory = kind <= 4 ? world().inventory(static_cast<InventoryKind>(kind), id) : nullptr;
    if (inventory == nullptr) {
        throw Stop{Outcome::Error, "inventory not found", std::to_string(kind) + " " + std::to_string(id)};
    }

    std::uint32_t guid = static_cast<std::uint32_t>(o[5] | o[6] << 8 | o[7] << 16) | static_cast<std::uint32_t>(o[8]) << 24;
    const bool needsGuid = counted ? (op == 0 || op == 2 || op == 4 || op == 6 || op == 7)
                                   : (op == 0 || op == 2 || op == 3);
    if (guid == 0 && needsGuid) {
        const SimObject* stackObject = world().find(this->stackObject());
        if (stackObject == nullptr) {
            throw Stop{Outcome::Error, "stack object not found for inventory", std::to_string(this->stackObject())};
        }
        guid = stackObject->definition.guid();
    }
    const auto index = [&] { return static_cast<std::int16_t>(read(o[10], word(o, 11), f) - 1); };
    const auto value = [&] { return read(o[13], word(o, 14), f); };
    const auto result = [&](std::int32_t v) { write(o[13], word(o, 14), f, checkedResult(v)); };
    return counted ? countedTokens(*inventory, op, guid, o, index, value, result, f, kind, id)
                   : singularTokens(*inventory, op, guid, o, index, value, result, f, kind, id);
}

std::uint16_t Execution::word(const std::array<std::uint8_t, 16>& o, std::size_t at) {
    return static_cast<std::uint16_t>(o[at] | o[at + 1] << 8);
}

// Results outside 16 bits are error 0x14 in the game.
std::int16_t Execution::checkedResult(std::int32_t v) {
    if (v < std::numeric_limits<std::int16_t>::min() || v > std::numeric_limits<std::int16_t>::max()) {
        throw Stop{Outcome::Error, "data value out of range", std::to_string(v)};
    }
    return static_cast<std::int16_t>(v);
}

// Remembers where the object's token came from, for writing it back (operation 9).
void Execution::copyToObject(SimObject& self, const InventoryToken& t, int kind, std::int16_t id, bool counted,
                  std::size_t at) {
    self.token = t;
    self.tokenSource = {static_cast<std::int16_t>(kind), id, static_cast<std::int16_t>(counted ? 1 : 0),
                        static_cast<std::int16_t>(at), static_cast<std::int16_t>(t.guid & 0xFFFF),
                        static_cast<std::int16_t>(t.guid >> 16), static_cast<std::int16_t>(t.flags),
                        static_cast<std::int16_t>(std::min<std::size_t>(t.properties.size(), 0x7FFF))};
}

std::int16_t Execution::property(const InventoryToken& t, std::int16_t i) {
    return i >= 0 && static_cast<std::size_t>(i) < t.properties.size() ? t.properties[static_cast<std::size_t>(i)] : 0;
}

// Setting a property past the end first fills the list with zeros.
void Execution::setProperty(InventoryToken& t, std::int16_t i, std::int16_t v) {
    if (i < 0) {
        return;
    }
    if (static_cast<std::size_t>(i) >= t.properties.size()) {
        t.properties.resize(static_cast<std::size_t>(i) + 1, 0);
    }
    t.properties[static_cast<std::size_t>(i)] = v;
}

// The search singular-token operations use: forward from the 1-based position `start` (so the
// last result continues the search) or backward before it. It finds unmarked tokens whose flags match
// and whose category is 0, and with a GUID, of that object type.
std::optional<std::size_t> Execution::findToken(const TokenList& tokens, std::optional<std::uint32_t> guid,
                                            std::int16_t start, std::uint16_t value, std::uint16_t mask,
                                            bool backward) {
    auto matches = [&](const InventoryToken& t) {
        return (!guid || t.guid == *guid) && (t.flags & 0x04) == 0 && (value & mask) == (t.flags & mask) &&
               t.category == 0;
    };
    const auto n = static_cast<std::int32_t>(tokens.size());
    if (!backward) {
        for (std::int32_t i = std::max<std::int32_t>(start, 0); i < n; ++i) {
            if (matches(*tokens[static_cast<std::size_t>(i)])) {
                return static_cast<std::size_t>(i);
            }
        }
        return std::nullopt;
    }
    const std::int32_t from = (start - 1 >= 0 && start - 1 < n) ? start - 2 : n - 1;
    for (std::int32_t i = from; i >= 0; --i) {
        if (matches(*tokens[static_cast<std::size_t>(i)])) {
            return static_cast<std::size_t>(i);
        }
    }
    return std::nullopt;
}

template <typename Index, typename Value, typename Result>
bool Execution::singularTokens(Inventory& inventory, std::uint8_t op, std::uint32_t guid, const std::array<std::uint8_t, 16>& o,
                    Index index, Value value, Result result, Frame& f, int kind, std::int16_t id) {
    TokenList& tokens = inventory.singular;
    SimObject& self = me();
    const auto flagsValue = static_cast<std::uint16_t>((o[9] & 0x03) << 3 | (o[0] >> 4 & 0x03));
    const auto flagsMask = static_cast<std::uint16_t>((o[9] & 0x7C) >> 2);
    const bool backward = (o[0] & 0x80) != 0;
    auto at = [&](std::int16_t i) -> InventoryToken* {
        return i >= 0 && static_cast<std::size_t>(i) < tokens.size() ? tokens[static_cast<std::size_t>(i)].get() : nullptr;
    };
    switch (op) {
    case 0:  // add a token of the GUID with the flags value
        if (tokens.size() > 0x7FFE) {
            return false;
        }
        tokens.push_back(std::make_shared<InventoryToken>(InventoryToken{guid, flagsValue, 0, 0, 0, {}}));
        return true;
    case 1: {  // remove the token at the index
        const std::int16_t i = index();
        if (at(i) == nullptr) {
            return false;
        }
        tokens.erase(tokens.begin() + i);
        return true;
    }
    case 2:  // remove every matching token of the GUID
        return std::erase_if(tokens, [&](const auto& t) {
                   return t->guid == guid && (t->flags & 0x04) == 0 && (flagsValue & flagsMask) == (t->flags & flagsMask) &&
                          t->category == 0;
               }) != 0;
    case 3:    // find a token of the GUID
    case 12: {  // find a token by flags only, its position goes back into the index
        const auto start = static_cast<std::int16_t>(read(o[10], word(o, 11), f));
        const auto found = findToken(tokens, op == 3 ? std::optional{guid} : std::nullopt, start, flagsValue, flagsMask, backward);
        if (!found) {
            return false;
        }
        write(o[10], word(o, 11), f, checkedResult(static_cast<std::int32_t>(*found) + 1));
        return true;
    }
    case 4: {  // push a value onto the token's properties
        InventoryToken* t = at(index());
        if (t == nullptr || t->properties.size() >= 0x7FFF) {
            return false;
        }
        t->properties.push_back(value());
        // BUGFIX: when everyone in an apartment has died, the Grim Reaper sends the graves to the first
        // community lot of any neighborhood, but lists them under the one being played. No lot matches
        // that, so the graves are gone. A grave is listed under the neighborhood its lot is in.
        if (t->guid == kGraveToken && t->properties.size() == kGraveNeighborhood + 1) {
            if (const auto placedIn = world().placedLotNeighborhood(t->properties[kGraveLot])) {
                t->properties[kGraveNeighborhood] = checkedResult(*placedIn);
            }
        }
        return true;
    }
    case 5: {  // pop the token's last property
        InventoryToken* t = at(index());
        if (t == nullptr || t->properties.empty()) {
            return false;
        }
        const std::int16_t last = t->properties.back();
        t->properties.pop_back();
        result(last);
        return true;
    }
    case 6: {  // copy the token into the object's token
        const std::int16_t i = index();
        InventoryToken* t = at(i);
        if (t == nullptr) {
            return false;
        }
        copyToObject(self, *t, kind, id, false, static_cast<std::size_t>(i));
        // BUGFIX: gossip leaves out only memories whose owner is the speaker, so the game always takes
        // one with no owner, shows it broken and passes it on to the listener. The scripts look at this
        // flag first and skip what is no memory. The token itself stays as it is, also when written back.
        if (isOwnerlessDeathGossip(*t)) {
            self.tokenSource.flags = 0;
        }
        return true;
    }
    case 7: {  // read a property of the object's token
        const std::int16_t i = index();
        if (i < 0 || static_cast<std::size_t>(i) >= self.token.properties.size()) {
            return false;
        }
        result(self.token.properties[static_cast<std::size_t>(i)]);
        return true;
    }
    case 8: {  // set a property of the object's token
        const std::int16_t i = index();
        if (i < 0 || static_cast<std::size_t>(i) >= self.token.properties.size()) {
            return false;
        }
        self.token.properties[static_cast<std::size_t>(i)] = value();
        return true;
    }
    case 9: {  // write the object's token back where it came from
        InventoryToken* t = at(self.tokenSource.index);
        if (t == nullptr) {
            return false;
        }
        if (t->value2 != self.token.value2) {
            if (self.token.value2 == 0) {
                throw Stop{Outcome::Error, "object token has no object link", ""};
            }
            if (t->value2 != 0) {
                return false;
            }
            throw Stop{Outcome::Error, "inventory token has no object link", ""};
        }
        *t = self.token;
        return true;
    }
    case 10:  // how many tokens there are
        result(static_cast<std::int32_t>(tokens.size()));
        return true;
    case 11: {  // add a copy of the object's token, with the flags it was copied with
        if (tokens.size() > 0x7FFE) {  // as op 0: past this a token has no 16-bit index
            return false;
        }
        if (self.token.value2 != 0) {
            throw Stop{Outcome::Error, "object token has an object link", ""};
        }
        auto copy = std::make_shared<InventoryToken>(self.token);
        copy->flags = static_cast<std::uint16_t>(self.tokenSource.flags);
        tokens.push_back(std::move(copy));
        return true;
    }
    case 13: {  // count the tokens matching the flags
        const auto n = std::count_if(tokens.begin(), tokens.end(), [&](const auto& t) {
            return (t->flags & 0x04) == 0 && (flagsValue & flagsMask) == (t->flags & flagsMask) && t->category == 0;
        });
        result(static_cast<std::int32_t>(n));
        return true;
    }
    case 14: {  // set property [index] of the token at the second index
        InventoryToken* t = at(static_cast<std::int16_t>(read(o[6], word(o, 7), f) - 1));
        const std::int16_t i = index();
        const std::int16_t v = value();
        if (t == nullptr) {
            return false;
        }
        setProperty(*t, i, v);
        return true;
    }
    case 15: {  // read property [index] of the token at the second index (0 past the end)
        InventoryToken* t = at(static_cast<std::int16_t>(read(o[6], word(o, 7), f) - 1));
        const std::int16_t i = index();
        if (t == nullptr) {
            return false;
        }
        result(property(*t, i));
        return true;
    }
    case 16:
    case 19: {  // put the stack object away: a token of its type with the flags value and its archive's id
        const SimObject* object = world().find(stackObject());
        if (object == nullptr || tokens.size() > 0x7FFE) {
            return false;
        }
        // Operation 19 leaves out what the object's slots hold, and the tree removes the object itself.
        const std::optional<std::uint32_t> archive = archiveObject(*object, kind, id, op == 19, false);
        if (!archive) {
            return false;
        }
        InventoryToken t;
        t.guid = object->definition.guid();
        t.flags = flagsValue;
        t.value2 = *archive;
        tokens.push_back(std::make_shared<InventoryToken>(std::move(t)));
        return true;
    }
    case 17: {  // take the object of the token at the index out: it becomes the stack object
        const std::int16_t i = index();
        if (at(i) == nullptr) {
            return false;
        }
        // Held, as the Load functions may remove the token.
        const std::shared_ptr<InventoryToken> held = tokens[static_cast<std::size_t>(i)];
        // A token naming an object archive gets the archived objects back, their Load function given
        // 1, the inventory's kind and owner and the index, as Inventory:createObjectFromToken does.
        // Without an archive it is a new object of the token's type. The token stays.
        const std::array<std::int16_t, 4> params{1, static_cast<std::int16_t>(kind), id, i};
        const std::int16_t made = held->value2 != 0 ? restoreArchive(held->value2, params) : createOutOfWorld(held->guid);
        if (made == 0 || world().find(made) == nullptr) {
            return false;
        }
        stackObject() = made;
        return true;
    }
    case 18: {  // add a copy of the token at the index of a second inventory (kind byte 6, id the value)
        const auto second = secondInventory(o, false, value);
        return second && world().copyToken(second->kind, second->id, index(), static_cast<InventoryKind>(kind), id);
    }
    default:  // the game does nothing for an operation it doesn't know
        return false;
    }
}

// The second inventory of the operations that copy between two: byte 6 as byte 0 names the first (kind
// and the counted bit), its id `value`. None when its counted bit isn't the one the operation needs.
// A missing one is an error.
template <typename Value>
std::optional<Execution::InventoryName> Execution::secondInventory(const std::array<std::uint8_t, 16>& o, bool counted, Value value) {
    if (((o[6] & 0x08) != 0) != counted) {
        return std::nullopt;
    }
    const int kind = o[6] & 0x07;
    const std::int16_t id = value();
    if (kind > static_cast<int>(InventoryKind::GameWide) || world().inventory(static_cast<InventoryKind>(kind), id) == nullptr) {
        throw Stop{Outcome::Error, "inventory not found", std::to_string(kind) + " " + std::to_string(id)};
    }
    return InventoryName{static_cast<InventoryKind>(kind), id};
}

// A Sim's own inventory keeps its archives in the Sim's character file, and the global and lot
// inventories keep theirs in the neighborhood's package (owner 0). Where a family inventory's
// archives go is not known yet, so its tokens get an id with no archive.
std::optional<std::uint32_t> Execution::archiveObject(const SimObject& object, int kind, std::int16_t id, bool noSlotContents, bool copied) {
    const bool neighbor = kind == static_cast<int>(InventoryKind::Neighbor);
    if (!neighbor && kind != static_cast<int>(InventoryKind::Global) && kind != static_cast<int>(InventoryKind::Lot)) {
        return world().nextArchiveId();
    }
    World::PendingArchive archive;
    if (!addArchived(world(), code_, object, noSlotContents, archive.objects)) {
        return std::nullopt;
    }
    archive.owner = neighbor ? id : std::int16_t{0};
    archive.id = world().nextArchiveId(archive.owner);
    archive.copied = copied;
    const std::uint32_t made = archive.id;
    world().addPendingArchive(std::move(archive));
    return made;
}

// Adds `count` to the list's token of the GUID and kind, made with the flags and category when the list
// has none. False for a count below 1.
bool Execution::addCounted(TokenList& tokens, std::uint32_t guid, std::int16_t kind, std::uint16_t flags, std::int16_t count,
                           std::uint16_t category) {
    if (count < 1) {
        return false;
    }
    const auto held = std::ranges::find_if(tokens, [&](const auto& t) { return t->guid == guid && property(*t, 1) == kind; });
    if (held != tokens.end()) {
        setProperty(**held, 0, static_cast<std::int16_t>(std::min<std::int32_t>(property(**held, 0) + count, 0x7FFF)));
        return true;
    }
    auto made = std::make_shared<InventoryToken>();
    made->guid = guid;
    made->flags = flags;
    made->category = category;
    made->properties = {count, kind};
    tokens.push_back(std::move(made));
    return true;
}

// Counted tokens are kept per GUID and kind (property 1, from byte 9). Property 0 is the count.
template <typename Index, typename Value, typename Result>
bool Execution::countedTokens(Inventory& inventory, std::uint8_t op, std::uint32_t guid, const std::array<std::uint8_t, 16>& o,
                   Index index, Value value, Result result, Frame& f, int kind, std::int16_t id) {
    TokenList& tokens = inventory.counted;
    SimObject& self = me();
    const std::uint8_t tokenKind = o[9];
    const auto newFlags = static_cast<std::uint16_t>((o[0] & 0x70) >> 4);
    auto find = [&](std::uint32_t g, std::int16_t k) -> std::optional<std::size_t> {
        for (std::size_t i = 0; i < tokens.size(); ++i) {
            if (tokens[i]->guid == g && property(*tokens[i], 1) == k) {
                return i;
            }
        }
        return std::nullopt;
    };
    auto add = [&](std::uint32_t g, std::int16_t k, std::uint16_t flags, std::int16_t n) { return addCounted(tokens, g, k, flags, n, 0); };
    auto remove = [&](std::uint32_t g, std::int16_t k, std::int16_t n) {
        if (n < 1) {
            return false;
        }
        const auto i = find(g, k);
        if (!i) {
            return false;
        }
        auto& t = *tokens[*i];
        const std::int32_t left = property(t, 0) - n;
        if (left > 0) {
            setProperty(t, 0, static_cast<std::int16_t>(left));
        } else {
            tokens.erase(tokens.begin() + static_cast<std::ptrdiff_t>(*i));
        }
        return true;
    };
    auto at = [&](std::int16_t i) -> InventoryToken* {
        return i >= 0 && static_cast<std::size_t>(i) < tokens.size() ? tokens[static_cast<std::size_t>(i)].get() : nullptr;
    };
    switch (op) {
    case 0:  // add [value] of the GUID and kind
        return add(guid, tokenKind, newFlags, value());
    case 1: {  // add [value] to the token at the index
        const InventoryToken* t = at(index());
        const std::int16_t n = value();
        if (t == nullptr) {
            return false;
        }
        add(t->guid, property(*t, 1), newFlags, n);
        return true;
    }
    case 2:  // remove [value] of the GUID and kind
        return remove(guid, tokenKind, value());
    case 3: {  // remove [value] from the token at the index
        const InventoryToken* t = at(index());
        const std::int16_t n = value();
        if (t == nullptr) {
            return false;
        }
        remove(t->guid, property(*t, 1), n);
        return true;
    }
    case 4: {  // remove the token of the GUID and kind
        const auto i = find(guid, tokenKind);
        if (!i) {
            return false;
        }
        tokens.erase(tokens.begin() + static_cast<std::ptrdiff_t>(*i));
        return true;
    }
    case 5: {  // remove the token at the index
        const std::int16_t i = index();
        if (i < 0) {
            throw Stop{Outcome::Error, "inventory index out of range", std::to_string(i)};
        }
        if (at(i) == nullptr) {
            return false;
        }
        tokens.erase(tokens.begin() + i);
        return true;
    }
    case 6: {  // find the token of the GUID and kind: its count, and its position into the index
        const auto i = find(guid, tokenKind);
        if (!i) {
            return false;
        }
        result(property(*tokens[*i], 0));
        write(o[10], word(o, 11), f, checkedResult(static_cast<std::int32_t>(*i) + 1));
        return true;
    }
    case 7: {  // copy the token of the GUID and kind into the object's token
        const auto i = find(guid, tokenKind);
        if (!i) {
            return false;
        }
        copyToObject(self, *tokens[*i], kind, id, true, *i);
        return true;
    }
    case 8: {  // copy the token at the index into the object's token
        const std::int16_t i = index();
        const InventoryToken* t = at(i);
        if (t == nullptr) {
            return false;
        }
        copyToObject(self, *t, kind, id, true, static_cast<std::size_t>(i));
        return true;
    }
    case 9: {  // the next token of the kind after the 1-based position at the index: its position
               // goes back to the index, its GUID (low, then high) to the value and the slot after it
        const auto start = static_cast<std::int32_t>(read(o[10], word(o, 11), f));
        for (std::size_t i = static_cast<std::size_t>(std::max(start, 0)); i < tokens.size(); ++i) {
            if (property(*tokens[i], 1) == static_cast<std::int16_t>(tokenKind)) {
                write(o[10], word(o, 11), f, checkedResult(static_cast<std::int32_t>(i) + 1));
                write(o[13], word(o, 14), f, static_cast<std::int16_t>(tokens[i]->guid & 0xFFFF));
                write(o[13], static_cast<std::uint16_t>(word(o, 14) + 1), f, static_cast<std::int16_t>(tokens[i]->guid >> 16));
                return true;
            }
        }
        return false;
    }
    case 10:  // how many counted tokens there are
        result(static_cast<std::int32_t>(tokens.size()));
        return true;
    case 11: {  // add as many as the token at the index counts to the second inventory (see secondInventory)
        const auto second = secondInventory(o, true, value);
        const InventoryToken* t = second ? at(index()) : nullptr;
        if (t == nullptr) {
            return false;
        }
        const InventoryToken copy = *t;
        return addCounted(world().inventory(second->kind, second->id)->counted, copy.guid, property(copy, 1), copy.flags, property(copy, 0),
                          copy.category);
    }
    default:
        return false;
    }
}

} // namespace ts2::sim::vm_detail
