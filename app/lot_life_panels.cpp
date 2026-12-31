// What the live-mode panels read from the lot: pie menus, the queue, wants, names, relationships,
// inventories, memories, motives and portraits.
#include "lot_life.hpp"

#include "content/neighborhood.hpp"
#include "content/text_tokens.hpp"
#include "content/ui_text.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/image.hpp"
#include "formats/objd.hpp"
#include "formats/resource_types.hpp"
#include "sim/career_rewards.hpp"
#include "sim/chemistry.hpp"
#include "sim/ground_click.hpp"
#include "sim/lot_value.hpp"
#include "sim/motives.hpp"
#include "sim/own_texts.hpp"
#include "sim/pie_menu.hpp"
#include "sim/selection.hpp"
#include "sim/want_refill.hpp"

#include <algorithm>
#include <climits>
#include <format>
#include <limits>
#include <map>
#include <set>
#include <string_view>

namespace app {

namespace token_flag = ts2::sim::token_flag;

std::int16_t LotLife::aspiration() {
    constexpr std::size_t kAspiration = 46;
    const auto* sim = sim_->world().find(sim_->globals()[ts2::sim::global::kSelectedPerson]);
    return sim ? sim->personData[kAspiration] : 0;
}

namespace {
constexpr std::size_t kAspirationScore = 0xA0, kAgeDaysLeft = 0x5B, kAgeDuration = 0x9C;  // person data
constexpr const char* kHandleDelete = "CT - Handle Delete For Personal Inventory";
} // namespace

ts2::sim::SimObject* LotLife::lotObject(std::uint32_t id) {
    return id > 0 && id <= static_cast<std::uint32_t>(INT16_MAX) ? sim_->world().find(static_cast<std::int16_t>(id)) : nullptr;
}

const ts2::sim::Inventory* LotLife::ownInventory(std::int16_t sim) {
    const std::int16_t self = neighborId(sim);
    return self ? sim_->world().inventory(ts2::sim::InventoryKind::Neighbor, self) : nullptr;
}

bool LotLife::hoverable(std::uint32_t object, bool shift) {
    auto* found = lotObject(object);
    auto* actor = sim_->world().find(selected());
    if (found == nullptr || actor == nullptr) {
        return false;
    }
    sim_->world().markShiftClick(*found, shift);
    const bool debug = found->shiftClicked && sim_->world().testingCheats;
    return !ts2::sim::pieMenu(sim_->vm(), sim_->code(), *actor, *found, {.debug = debug, .firstOnly = true}).choices.empty();
}

bool LotLife::isSim(std::uint32_t object) {
    const auto* found = lotObject(object);
    return found != nullptr && found->isPerson();
}

std::uint32_t LotLife::partAt(std::uint32_t object, const std::array<float, 3>& scenePoint, const ts2::scene::Scene& scene) {
    const auto* found = lotObject(object);
    const auto multiTile = [](const ts2::sim::SimObject& o) { return o.definition.field(ts2::objd::field::kMultiTileMasterId) != 0; };
    if (found == nullptr || !multiTile(*found) || !scene.floorHeight) {
        return object;
    }
    const std::int16_t lead = found->data[ts2::sim::kLeadTileField];
    std::uint32_t best = object;
    float nearest = std::numeric_limits<float>::max();
    sim_->world().nextAfter(0, [&](const ts2::sim::SimObject& o) {
        if (o.data[ts2::sim::kLeadTileField] != lead || !multiTile(o) || o.removed || o.x == ts2::sim::kOffLot || o.y == ts2::sim::kOffLot) {
            return false;
        }
        const float x = static_cast<float>(o.y) / 65536.0f;  // the lot's x and y are the position's y and x
        const float y = static_cast<float>(o.x) / 65536.0f;
        float spot[3] = {x, y, scene.floorHeight(o.level, x, y)};
        lotFrame_.apply(spot, true);
        const float dx = spot[0] - scenePoint[0], dy = spot[1] - scenePoint[1], dz = spot[2] - scenePoint[2];
        const float d = dx * dx + dy * dy + dz * dz;
        if (d < nearest) {
            nearest = d;
            best = static_cast<std::uint32_t>(o.id);
        }
        return false;
    });
    return best;
}

std::vector<ts2::sim::PieChoice> LotLife::pieMenu(std::uint32_t object, bool shift) {
    auto* found = lotObject(object);
    auto* actor = sim_->world().find(selected());
    if (found == nullptr || actor == nullptr || !takesOrders()) {
        return {};
    }
    sim_->world().markShiftClick(*found, shift);
    const bool debug = found->shiftClicked && sim_->world().testingCheats;
    return ts2::sim::pieMenu(sim_->vm(), sim_->code(), *actor, *found, {.debug = debug}).choices;
}

LotLife::GroundMenu LotLife::groundPieMenu(const std::array<float, 3>& scenePoint, int storey) {
    const auto* actor = sim_->world().find(selected());
    if (actor == nullptr || !takesOrders()) {
        return {};
    }
    const auto [x, y] = routePoint(scenePoint);
    auto* made = ts2::sim::groundDestination(sim_->vm(), sim_->world(), actor, {x, y, storey});
    if (made == nullptr) {
        return {};
    }
    ts2::diag::step(std::format("ground clicked at {:.2f} {:.2f} level {}: destination {}", made->x / 65536.0, made->y / 65536.0, made->level,
                                made->id));
    return {static_cast<std::uint32_t>(made->id), ts2::sim::pieMenu(sim_->vm(), sim_->code(), *sim_->world().find(selected()), *made).choices};
}

bool LotLife::showsFloorMenu(std::uint32_t object) {
    constexpr int kRugType = 0x13;
    constexpr std::size_t kCategoryData = 0x3B;
    constexpr std::int16_t kGardenPlot = 0xA7;
    const auto* found = lotObject(object);
    return found != nullptr && found->definition.field(ts2::objd::field::kType) == kRugType && found->data[kCategoryData] != kGardenPlot;
}

std::optional<std::uint32_t> LotLife::choose(std::uint32_t object, const ts2::sim::PieChoice& choice) {
    auto* found = choice.joined ? sim_->world().find(choice.joined->object) : lotObject(choice.object != 0 ? choice.object : object);
    auto* actor = sim_->world().find(choice.joined ? choice.joined->sim : selected());
    if (found == nullptr || actor == nullptr) {
        return std::nullopt;
    }
    if (ts2::sim::runsAtOnce(sim_->code(), *found, choice)) {
        ts2::diag::step(std::format("Sim {} does \"{}\" on {} {} at once", actor->id, choice.name, found->definition.name, found->id));
        const std::int16_t actorId = actor->id;
        const auto r = ts2::sim::runAtOnce(sim_->vm(), sim_->code(), sim_->world(), *actor, *found, choice);
        if (r.outcome != ts2::sim::Outcome::True && r.outcome != ts2::sim::Outcome::False) {
            ts2::diag::warning(std::format("simulation: \"{}\" stopped: {} {}", choice.name, r.reason, r.detail));
        }
        sim_->settleFailedRun(actorId);
        return 0;
    }
    if (const auto queued = ts2::sim::queuedChoice(sim_->code(), sim_->world(), *found, choice)) {
        ts2::diag::step(std::format("Sim {} is told to \"{}\" on {} {}", actor->id, choice.name, found->definition.name, found->id));
        sim_->vm().queueInteraction(*actor, *queued);
        return actor->id == selected() ? actor->nextInteractionId : 0;
    }
    return std::nullopt;
}

std::vector<LotLife::QueuedAction> LotLife::queue(std::int16_t sim) {
    // A part of a multi-tile object shows its lead (object data 0x13). With no picture named, an
    // object whose OBJD field 0x37 is 0 shows the picture its object data 0 names.
    constexpr std::size_t kGraphicField = 0x00, kGraphicPictureField = 0x37;
    std::vector<QueuedAction> out;
    const auto* person = sim_->world().find(sim);
    if (person == nullptr) {
        return out;
    }
    auto add = [&](const ts2::sim::QueuedInteraction& q, bool running, std::int16_t object, std::uint32_t guid, std::uint32_t index,
                   const std::string& name) {
        if (!ts2::sim::queueShows(sim_->world(), object, guid)) {
            return;
        }
        QueuedAction a{q.id, running, q.cancelled, q.nested, 0, index, 0, name};
        if (a.name.empty()) {
            const auto* target = sim_->world().find(q.object);
            a.name = target ? ts2::sim::interactionName(sim_->code(), *target, q.index) : std::string();
        }
        if (guid != 0 && guid != UINT32_MAX) {
            a.guid = guid;
        } else {
            const auto* icon = sim_->world().find(object);
            if (icon->isPerson()) {
                a.neighbor = sim_->world().neighborIdOf(*icon);
            } else {
                const auto* lead = icon->data[ts2::sim::kLeadTileField] != 0 ? sim_->world().find(icon->data[ts2::sim::kLeadTileField]) : nullptr;
                const auto& shown = lead ? *lead : *icon;
                a.guid = shown.definition.guid();
                if (a.index == 0 && shown.definition.field(kGraphicPictureField) == 0) {
                    a.index = static_cast<std::uint16_t>(shown.data[kGraphicField]);
                }
            }
        }
        out.push_back(a);
    };
    // The running interaction's icon is lit when it is a top-level one, its sub-interaction's when
    // it is nested.
    if (person->running) {
        add(*person->running, !person->running->nested, person->actionIconObject, person->actionIconGuid, person->actionIconIndex, person->actionString);
    }
    if (person->runningSub) {
        add(*person->runningSub, person->runningSub->nested, person->runningSub->icon(), person->runningSub->iconGuid, person->runningSub->iconIndex,
            person->runningSub->name);
    }
    for (const auto& q : person->queue) {
        add(q, false, q.icon(), q.iconGuid, q.iconIndex, q.name);
    }
    return out;
}

bool LotLife::takesOrders() {
    const auto* person = sim_->world().find(selected());
    return person != nullptr && (controlPets_ || ts2::sim::obeysPlayer(*person));
}

bool LotLife::mayCancelActions(std::int16_t sim) {
    const auto* person = sim_->world().find(sim);
    return person != nullptr && (petActionCancel_ || ts2::sim::obeysPlayer(*person));
}

bool LotLife::cancelInteraction(std::int16_t sim, std::uint32_t id) {
    auto* person = sim_->world().find(sim);
    if (person == nullptr || !mayCancelActions(sim) || !sim_->vm().cancelInteraction(*person, id)) {
        return false;
    }
    ts2::diag::step(std::format("Sim {} is told to stop interaction {}", sim, id));
    return true;
}

ts2::content::AgeProgress LotLife::ageProgress(std::int16_t sim) {
    const auto* object = sim_->world().find(sim);
    return object ? ts2::content::ageProgress(object->personData[kAgeDuration], object->personData[kAgeDaysLeft]) : ts2::content::AgeProgress{};
}

const std::vector<ts2::swaf::Want>& LotLife::wants(std::int16_t sim) {
    static const std::vector<ts2::swaf::Want> none;
    const std::int16_t id = neighborId(sim);
    return id ? sim_->world().neighborWants(id) : none;
}

const std::vector<ts2::swaf::Want>& LotLife::fears(std::int16_t sim) {
    static const std::vector<ts2::swaf::Want> none;
    const std::int16_t id = neighborId(sim);
    return id ? sim_->world().neighborFears(id) : none;
}

bool LotLife::wantsRefilling(std::int16_t sim) {
    const std::int16_t id = neighborId(sim);
    return id && ts2::sim::wantRefillWaiting(sim_->world(), id);
}

const std::map<std::size_t, std::uint32_t>& LotLife::satisfiedWantPlaces(std::int16_t sim) {
    static const std::map<std::size_t, std::uint32_t> none;
    const std::int16_t id = neighborId(sim);
    const auto& satisfied = sim_->world().wantsState().satisfied;
    const auto it = satisfied.find(id);
    return it != satisfied.end() ? it->second : none;
}

ts2::swaf::Slots LotLife::wantSlots(std::int16_t sim) {
    const std::int16_t id = neighborId(sim);
    return id ? sim_->world().wantSlots(id) : ts2::swaf::Slots{};
}

std::optional<LotLife::NeighborName> LotLife::neighborName(std::int16_t id) {
    auto& world = sim_->world();
    const auto* neighbor = world.neighbor(id);
    if (neighbor == nullptr) {
        return std::nullopt;
    }
    auto& code = sim_->code();
    NeighborName name;
    name.female = world.neighborPersonValue(id, ts2::sim::kGenderPersonData) == 1;
    if (const auto* type = code.objectType(neighbor->guid)) {
        const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
        name.first = code.catalogString(type->group, set, 0).value_or("");
        name.last = code.catalogString(type->group, set, 2).value_or("");
    }
    if (auto given = world.neighborFirstName(id)) {
        name.first = std::move(*given);
    }
    if (auto taken = world.neighborSurname(id)) {
        name.last = std::move(*taken);
    }
    return name;
}

LotLife::SimName LotLife::simName(std::int16_t sim) {
    constexpr std::size_t kTitle = 0xE6;
    auto& world = sim_->world();
    const auto* object = world.find(sim);
    if (object == nullptr) {
        return {};
    }
    SimName name;
    const std::int16_t neighbor = world.neighborIdOf(*object);
    if (auto known = neighborName(neighbor)) {
        name.first = std::move(known->first);
        name.last = std::move(known->last);
    } else if (const auto* type = sim_->code().objectType(object->definition.guid())) {
        const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
        name.first = sim_->code().catalogString(type->group, set, 0).value_or("");
    }
    name.title = object->personData[kTitle];
    return name;
}

std::string LotLife::bio(std::int16_t sim) {
    constexpr std::uint16_t kBioLine = 1;
    auto& world = sim_->world();
    const auto* object = world.find(sim);
    if (object == nullptr) {
        return {};
    }
    const std::int16_t neighbor = world.neighborIdOf(*object);
    if (auto edited = world.neighborBio(neighbor)) {
        return *edited;
    }
    const auto* n = world.neighbor(neighbor);
    const auto* type = sim_->code().objectType(n != nullptr ? n->guid : object->definition.guid());
    if (type == nullptr) {
        return {};
    }
    const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
    return sim_->code().catalogString(type->group, set, kBioLine).value_or("");
}

std::string LotLife::objectDescription(std::uint32_t guid) {
    auto& code = sim_->code();
    const auto* type = code.objectType(guid);
    if (type == nullptr) {
        return {};
    }
    const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
    return code.catalogString(type->group, set, 1).value_or("");
}

std::string LotLife::objectName(std::uint32_t guid) {
    auto& code = sim_->code();
    const auto* type = code.objectType(guid);
    if (type == nullptr) {
        return {};
    }
    const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
    return code.catalogString(type->group, set, 0).value_or("");
}

std::string LotLife::shownObjectText(std::uint32_t object, std::uint16_t line,
                                     const std::function<std::string(std::int16_t, const std::string&)>& title) {
    constexpr std::size_t kSimAttribute = 1;
    auto& code = sim_->code();
    const auto* o = lotObject(object);
    const auto* type = o != nullptr ? code.objectType(o->definition.guid()) : nullptr;
    if (type == nullptr) {
        return {};
    }
    if (type->definition.field(ts2::objd::field::kNamedAfterSim) != 1) {
        const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
        const std::string own = line == 0 ? ts2::sim::ownName(*o) : line == 1 ? ts2::sim::ownDescription(*o) : std::string();
        const std::string note = line == 1 ? ts2::sim::descriptionNote(*o) : std::string();
        return (own.empty() ? code.catalogString(type->group, set, line).value_or("") : own) + (note.empty() ? "" : "\n" + note);
    }
    return textNamedAfter(*type, line, kSimAttribute < o->attributes.size() ? o->attributes[kSimAttribute] : std::int16_t{0}, title);
}

std::string LotLife::textNamedAfter(const ts2::sim::ObjectType& type, std::uint16_t line, std::int16_t id, const TitledName& title) {
    constexpr std::uint16_t kTitle = 0xE6, kNoSimLine = 2;
    const auto set = static_cast<std::uint16_t>(type.definition.field(ts2::objd::field::kCatalogStringsId));
    const auto text = [&](std::uint16_t at) { return sim_->code().catalogString(type.group, set, at).value_or(""); };
    const auto name = neighborName(id);
    if (!name) {
        return text(kNoSimLine);
    }
    return ts2::content::formatted(text(line), {line != 0 ? name->first : title(sim_->world().neighborPersonValue(id, kTitle), ts2::content::fullName(name->first, name->last))});
}

void LotLife::fulfilWant(std::int16_t id, std::size_t index, bool fear) {
    auto& world = sim_->world();
    if (id == 0 || !world.neighbors()) {
        return;
    }
    const auto& list = fear ? world.neighborFears(id) : world.neighborWants(id);
    if (index < list.size() && list[index].guid != 0) {
        const ts2::swaf::Want want = list[index];
        sim_->vm().fulfilWant(id, want);
    }
}

void LotLife::toggleHold(std::int16_t id, std::size_t index, bool fear) {
    constexpr std::uint8_t kHeld = 0x01;
    if (id == 0) {
        return;
    }
    auto& world = sim_->world();
    auto& wants = world.neighborWants(id);
    auto& fears = world.neighborFears(id);
    auto& list = fear ? fears : wants;
    if (index >= list.size() || list[index].guid == 0) {
        return;
    }
    auto [order, fresh] = holds_.try_emplace(id);
    if (fresh) {
        for (const bool f : {false, true}) {
            for (const auto& w : f ? fears : wants) {
                if (w.flags & kHeld) {
                    order->second.push_back({f, w.guid});
                }
            }
        }
    }
    auto& held = order->second;
    auto& want = list[index];
    want.flags = static_cast<std::uint8_t>(want.flags ^ kHeld);
    const Hold hold{fear, want.guid};
    // Holds on wants fulfilled or gone since no longer count.
    std::erase_if(held, [&](const Hold& h) {
        const auto& from = h.fear ? fears : wants;
        return h == hold || std::none_of(from.begin(), from.end(), [&](const auto& w) { return w.guid == h.guid && (w.flags & kHeld); });
    });
    if (want.flags & kHeld) {
        held.push_back(hold);
        while (held.size() > world.wantSlots(id).holds) {
            auto& from = held.front().fear ? fears : wants;
            for (auto& w : from) {
                if (w.guid == held.front().guid) {
                    w.flags = static_cast<std::uint8_t>(w.flags & ~kHeld);
                }
            }
            held.pop_front();
            ts2::diag::step("released the oldest hold");
        }
    }
    ts2::diag::step(std::string(want.flags & kHeld ? "held " : "released ") + (fear ? "a fear" : "a want"));
}

std::int16_t LotLife::aspirationScore(std::int16_t sim) {
    const auto* object = sim_->world().find(sim);
    return object ? object->personData[kAspirationScore] : 0;
}

std::span<const std::int16_t> LotLife::personData(std::int16_t sim) {
    const auto* object = sim_->world().find(sim);
    return object ? std::span<const std::int16_t>(object->personData) : std::span<const std::int16_t>{};
}

std::vector<LotLife::Relationship> LotLife::relationships(std::int16_t sim) {
    constexpr std::size_t kFamily = 0x3D, kSpecies = 0xBA, kHidden = 0x44, kLikesMale = 0x16, kLikesFemale = 0x17;
    constexpr std::size_t kAttraction = 8;
    constexpr std::uint16_t kAttractionTuning = 0x115;
    auto& world = sim_->world();
    const auto* object = world.find(sim);
    const std::int16_t self = object ? world.neighborIdOf(*object) : 0;
    if (self == 0 || object->personData[kFamily] == 0) {
        return {};
    }
    std::set<std::int16_t> household;
    std::map<std::int16_t, const ts2::sim::SimObject*> onLot;  // by neighbor id
    for (const std::int16_t member : sim_->household()) {
        if (const auto* m = world.find(member)) {
            household.insert(world.neighborIdOf(*m));
        }
    }
    for (const auto* p = world.nextAfter(0, [](const auto& o) { return o.isPerson(); }); p != nullptr;
         p = world.nextAfter(p->id, [](const auto& o) { return o.isPerson(); })) {
        onLot.emplace(world.neighborIdOf(*p), p);
    }
    const auto withWhom = [&](const ts2::sim::Boxed<ts2::sim::QueuedInteraction>& q) -> std::int16_t {
        const auto* icon = q ? world.find(q->icon()) : nullptr;
        return icon && icon->isPerson() ? world.neighborIdOf(*icon) : std::int16_t{0};
    };
    const std::int16_t withNow = withWhom(object->running), withNested = withWhom(object->runningSub);
    const auto* tuning = sim_->code().constants(ts2::sim::kGlobalGroup, kAttractionTuning);
    const auto lotValue = [&](std::int16_t neighbor, std::size_t index) {
        const auto it = onLot.find(neighbor);
        return it != onLot.end() ? it->second->personData[index] : world.neighborPersonValue(neighbor, index);
    };
    std::vector<Relationship> out;
    for (const std::int16_t other : world.neighborRelationshipTargets(self)) {
        if (other == self || world.neighbor(other) == nullptr) {
            continue;
        }
        auto value = [&](std::size_t i) { return world.neighborRelationshipValue(self, other, i); };
        auto person = [&](std::size_t i) { return world.neighborPersonValue(other, i); };
        Relationship r;
        r.neighbor = other;
        r.daily = value(0);
        r.flags = value(1);
        r.lifetime = value(2);
        r.familyTie = value(3) != 0;
        r.coins = (value(9) & 1) != 0;
        r.species = person(kSpecies);
        r.lifeStage = person(ts2::sim::kLifeStagePersonData);
        r.female = person(ts2::sim::kGenderPersonData) == 1;
        r.skip = (person(kHidden) & 1) != 0;
        r.household = household.contains(other);
        r.onLot = onLot.contains(other);
        r.rank = other == withNow ? 0 : other == withNested ? 1 : r.onLot ? 2 : 3;
        ts2::sim::ChemistryPair pair;
        pair.flags = r.flags;
        pair.family = r.familyTie;
        pair.mine = value(kAttraction);
        pair.theirs = world.neighborRelationshipValue(other, self, kAttraction);
        const std::int16_t both[2]{self, other};
        for (std::size_t i = 0; i < 2; ++i) {
            pair.species[i] = world.neighborPersonValue(both[i], kSpecies);
            pair.age[i] = lotValue(both[i], ts2::sim::kLifeStagePersonData);
            pair.gender[i] = world.neighborPersonValue(both[i], ts2::sim::kGenderPersonData);
            pair.likesMale[i] = lotValue(both[i], kLikesMale);
            pair.likesFemale[i] = lotValue(both[i], kLikesFemale);
        }
        const auto chemistry = ts2::sim::chemistryOf(pair, tuning ? std::span<const std::int16_t>(*tuning) : std::span<const std::int16_t>{});
        r.chemistry = chemistry.level;
        r.chemistryKey = chemistry.key;
        out.push_back(r);
    }
    return out;
}

void LotLife::setRelationshipValue(std::int16_t sim, std::int16_t neighbor, std::size_t index, int value) {
    auto& world = sim_->world();
    const std::int16_t self = neighborId(sim);
    const auto* values = self != 0 ? world.neighborRelationshipValues(self, neighbor) : nullptr;
    if (values != nullptr && index < values->size()) {
        world.neighborRelationship(self, neighbor)[index] = value;
    }
}

std::string LotLife::inventoryObjectName(const ts2::sim::InventoryToken& token, std::int16_t neighbor, const TitledName& title, bool& mayRead) {
    for (const auto& made : madeFromTokens_) {
        if (made.token.lock().get() == &token && lotObject(made.object) != nullptr) {
            return shownObjectText(made.object, 0, title);
        }
    }
    const auto* type = sim_->code().objectType(token.guid);
    if (type == nullptr) {
        return {};
    }
    ts2::sim::StoredName stored;
    if (token.value2 != 0) {
        const auto& world = sim_->world();
        const std::int16_t owner = world.archiveOwner(ts2::sim::InventoryKind::Neighbor, neighbor);
        auto known = storedNames_.find({owner, token.value2});
        const bool onFile = world.findPendingArchive(token.value2, owner) == nullptr;
        if (known == storedNames_.end() && (mayRead || !onFile)) {
            mayRead = mayRead && !onFile;
            known = storedNames_.emplace(std::pair(owner, token.value2), ts2::sim::storedName(world, token.value2, owner)).first;
        }
        if (known != storedNames_.end()) {
            stored = known->second;
        }
    }
    if (type->definition.field(ts2::objd::field::kNamedAfterSim) == 1) {
        return textNamedAfter(*type, 0, stored.sim, title);
    }
    return stored.own.empty() ? objectName(token.guid) : stored.own;
}

std::vector<LotLife::InventoryObject> LotLife::inventoryObjects(std::int16_t sim, const TitledName& title) {
    const auto* inventory = ownInventory(sim);
    std::vector<InventoryObject> out;
    if (inventory == nullptr) {
        return out;
    }
    std::vector<const ts2::sim::InventoryToken*> last;
    for (const auto& token : inventory->singular) {
        if ((token->flags & (token_flag::kShown | token_flag::kMemory | token_flag::kDeleted)) != token_flag::kShown) {
            continue;
        }
        // Not in the original game: items of removed content stay in the save, hidden, so they come back with
        // the content.
        if (sim_->code().objectType(token->guid) == nullptr) {
            continue;
        }
        const auto same = std::find_if(out.begin(), out.end(), [&](const InventoryObject& o) { return o.guid == token->guid; });
        if (same != out.end()) {
            ++same->count;
            last[static_cast<std::size_t>(same - out.begin())] = token.get();
        } else {
            out.push_back({token->guid, 1, {}});
            last.push_back(token.get());
        }
    }
    const std::int16_t neighbor = neighborId(sim);
    bool mayRead = true;
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i].name = inventoryObjectName(*last[i], neighbor, title, mayRead);
    }
    return out;
}

std::optional<std::uint32_t> LotLife::inventoryTake(std::int16_t sim, std::uint32_t guid, std::optional<std::size_t> place) {
    const std::int16_t neighbor = neighborId(sim);
    auto* inventory = neighbor ? sim_->world().inventory(ts2::sim::InventoryKind::Neighbor, neighbor) : nullptr;
    if (inventory == nullptr) {
        return std::nullopt;
    }
    const auto& tokens = inventory->singular;
    const auto stacked = [&](const auto& token) {
        return token && token->guid == guid && (token->flags & (token_flag::kShown | token_flag::kMemory | token_flag::kDeleted)) == token_flag::kShown;
    };
    std::size_t later = 0;
    if (place) {
        const auto count = static_cast<std::size_t>(std::ranges::count_if(tokens, stacked));
        if (*place >= count) {
            return std::nullopt;
        }
        later = count - 1 - *place;
    }
    for (std::size_t i = tokens.size(); i-- > 0;) {
        const auto& token = tokens[i];
        if (!stacked(token) || later-- > 0) {
            continue;
        }
        for (const auto& made : madeFromTokens_) {
            if (made.token.lock() == token && lotObject(made.object) != nullptr) {
                return made.object;
            }
        }
        // The Load functions get 1, the inventory's kind and owner, and the token's index.
        const std::array<std::int16_t, 4> params{1, static_cast<std::int16_t>(ts2::sim::InventoryKind::Neighbor), neighbor,
                                                 static_cast<std::int16_t>(i)};
        const std::shared_ptr<ts2::sim::InventoryToken> held = token;
        const std::int16_t id = sim_->vm().objectFromToken(held->guid, held->value2, params);
        if (id == 0 || lotObject(static_cast<std::uint32_t>(id)) == nullptr) {
            return std::nullopt;
        }
        madeFromTokens_.push_back({held, neighbor, static_cast<std::uint32_t>(id)});
        return static_cast<std::uint32_t>(id);
    }
    return std::nullopt;
}

bool LotLife::inventoryPlaced(std::uint32_t object) {
    for (const auto& made : madeFromTokens_) {
        if (made.object == object) {
            if (const auto token = made.token.lock()) {
                token->flags |= token_flag::kDeleted;
            }
            return true;
        }
    }
    return false;
}

void LotLife::inventoryUnplaced(std::uint32_t object) {
    for (const auto& made : madeFromTokens_) {
        if (made.object == object) {
            if (const auto token = made.token.lock()) {
                token->flags = static_cast<std::uint16_t>((token->flags & ~token_flag::kDeleted) | token_flag::kShown);
            }
            return;
        }
    }
}

std::optional<int> LotLife::saleValue(std::uint32_t object) {
    constexpr std::size_t kBroken = 0x0F;
    const std::uint32_t lead = handLead(object);
    const auto* o = lotObject(lead);
    if (o == nullptr) {
        return std::nullopt;
    }
    const bool partBroken = std::ranges::any_of(handGroup(lead), [&](std::int16_t id) {
        const auto* part = sim_->world().find(id);
        return part != nullptr && part->data[kBroken] != 0;
    });
    return ts2::sim::saleValue(*o, partBroken);
}

std::uint32_t LotLife::changedGraphic(std::uint32_t object) {
    constexpr std::size_t kGraphic = 0;  // object data
    const auto* o = lotObject(object);
    const std::int16_t row = o != nullptr ? o->data[kGraphic] : std::int16_t{0};
    return row > 0 && row != o->definition.field(ts2::objd::field::kDefaultModel) ? static_cast<std::uint32_t>(row) : 0;
}

bool LotLife::isAspirationReward(std::uint32_t object) {
    constexpr std::size_t kRewardKind = 0x28;  // OBJD field
    constexpr std::uint16_t kAspirationReward = 0x400;
    const auto* o = lotObject(object);
    return o != nullptr && (o->definition.field(kRewardKind) & kAspirationReward) != 0;
}

bool LotLife::spendRewardPoints(std::int16_t sim, std::uint32_t object, bool refund) {
    constexpr std::size_t kRewardPoints = 0xA1;  // person data
    auto* person = sim_->world().find(sim);
    const auto worth = saleValue(object);
    if (!worth || !isAspirationReward(object) || person == nullptr || person->personData.size() <= kRewardPoints) {
        return false;
    }
    auto& points = person->personData[kRewardPoints];
    const int change = (refund ? -*worth : *worth) / 10;
    points = static_cast<std::int16_t>(std::clamp(points - change, 0, 0x7FFF));
    return true;
}

ts2::sim::Inventory* LotLife::lotInventory() {
    auto& world = sim_->world();
    const auto lot = world.lotNumber();
    return lot ? world.inventory(ts2::sim::InventoryKind::Lot, *lot) : nullptr;
}

bool LotLife::carriesPurchases(std::int16_t sim) {
    const auto* inventory = lotInventory();
    const std::int16_t buyer = neighborId(sim);
    return inventory != nullptr && buyer != 0 && !ts2::sim::ShoppingCart::carriedBy(*inventory, buyer).empty();
}

void LotLife::openCart(std::int16_t sim) {
    const std::int16_t buyer = sim != 0 ? neighborId(sim) : std::int16_t{0};
    if (buyer != cartBuyer_) {
        closeCart();
        cartBuyer_ = buyer;
    }
    if (const auto* inventory = buyer != 0 ? lotInventory() : nullptr) {
        cart_.update(*inventory, buyer);
    }
}

void LotLife::closeCart() {
    auto& world = sim_->world();
    for (const auto& token : cart_.close()) {
        auto* inventory = lotInventory();
        if (inventory == nullptr) {
            break;
        }
        const auto at = std::ranges::find(inventory->singular, token);
        if (at == inventory->singular.end() || (token->flags & token_flag::kDeleted) == 0) {
            continue;
        }
        tellTakenFromCart(*token, static_cast<std::int16_t>(at - inventory->singular.begin()));
        std::erase(inventory->singular, token);
        if (token->value2 != 0) {
            const std::int16_t owner = world.archiveOwner(ts2::sim::InventoryKind::Lot, *world.lotNumber());
            world.deleteArchive(token->value2, owner);
            world.takePendingArchive(token->value2, owner);
        }
    }
    cartBuyer_ = 0;
}

// Runs the trees the item's object has for being taken out of a cart, which gets the token's first 8
// values, and for being deleted from a Sim's inventory. A delete tree that takes a place isn't run: the
// place counts in the lot's inventory, but the tree would write there in the buyer's own.
void LotLife::tellTakenFromCart(const ts2::sim::InventoryToken& token, std::int16_t place) {
    const auto* type = sim_->code().objectType(token.guid);
    constexpr std::uint16_t kFirstOwnTree = 0x1000, kFirstSemiTree = 0x2000;
    const auto removed = type != nullptr ? sim_->code().treeNamed(type->group, "CT - User Removed Item From Shopping Cart") : std::nullopt;
    auto deleted = type != nullptr ? sim_->code().treeNamed(type->group, kHandleDelete) : std::nullopt;
    const std::uint32_t group = !deleted ? 0 : *deleted >= kFirstSemiTree ? sim_->code().semiGlobalGroup(type->group) : *deleted >= kFirstOwnTree ? type->group : ts2::sim::kGlobalGroup;
    if (const auto tree = deleted ? sim_->code().behavior(group, *deleted) : nullptr; tree == nullptr || tree->argCount != 0) {
        deleted.reset();
    }
    if (!removed && !deleted) {
        return;
    }
    auto& world = sim_->world();
    const std::array<std::int16_t, 4> load{1, static_cast<std::int16_t>(ts2::sim::InventoryKind::Lot),
                                           static_cast<std::int16_t>(world.lotNumber().value_or(0)), place};
    const std::int16_t id = sim_->vm().objectFromToken(token.guid, token.value2, load);
    auto* object = id != 0 ? world.findIncludingRemoved(id) : nullptr;
    if (object == nullptr) {
        return;
    }
    if (removed) {
        std::array<std::int16_t, 8> values{};
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = ts2::sim::propertyOf(token, i);
        }
        sim_->vm().runOnObjectNow(*object, object->group, *removed, object->id, values);
    }
    if (deleted) {
        sim_->vm().runOnObjectNow(*object, object->group, *deleted, object->id, {});
    }
    if (!object->removed) {
        handDrop(static_cast<std::uint32_t>(id));
    }
}

void LotLife::inventoryCommit() {
    closeCart();
    auto& world = sim_->world();
    std::set<std::int16_t> owners;
    std::vector<MadeFromToken> away;
    // An object whose token was marked was put down in the world. The rest never were.
    for (const auto& made : madeFromTokens_) {
        owners.insert(made.neighbor);
        const auto* object = lotObject(made.object);
        const auto token = made.token.lock();
        if (object != nullptr && (!token || (token->flags & token_flag::kDeleted) == 0)) {
            away.push_back(made);
        }
    }
    for (const auto& put : putIntoInventory_) {
        const auto token = put.token.lock();
        const bool counted = std::ranges::any_of(madeFromTokens_, [&](const MadeFromToken& made) { return made.token.lock() == token; });
        if (token && !counted && world.findPendingArchive(token->value2, put.neighbor) != nullptr) {
            away.push_back(put);
        }
    }
    // The marked tokens leave, and the next save deletes the archives they name from the Sim's
    // character file.
    for (const std::int16_t owner : owners) {
        if (auto* inventory = world.inventory(ts2::sim::InventoryKind::Neighbor, owner)) {
            std::erase_if(inventory->singular, [&](const auto& t) {
                if (!t || (t->flags & token_flag::kDeleted) == 0) {
                    return false;
                }
                if (t->value2 != 0) {
                    world.deleteArchive(t->value2, owner);
                    world.takePendingArchive(t->value2, owner);
                }
                return true;
            });
        }
    }
    madeFromTokens_.clear();
    putIntoInventory_.clear();
    for (const auto& from : away) {
        deleteInventoried(from);
    }
}

// An object with a "CT - Handle Delete For Personal Inventory" runs that instead of being deleted. It
// gets the neighbor and the token's place in the inventory, counted from 1. An urnstone's notes that
// the grave is on no lot and deletes it in a way that keeps its Sim. A plain delete unlinks the Sim.
void LotLife::deleteInventoried(const MadeFromToken& from) {
    auto& world = sim_->world();
    const auto token = from.token.lock();
    auto* object = world.findIncludingRemoved(static_cast<std::int16_t>(from.object));
    const auto* inventory = world.inventory(ts2::sim::InventoryKind::Neighbor, from.neighbor);
    if (object == nullptr) {
        return;
    }
    const auto tree = sim_->code().treeNamed(object->group, kHandleDelete);
    if (tree && token && inventory != nullptr) {
        const auto at = std::ranges::find(inventory->singular, token);
        const std::array<std::int16_t, 4> args{from.neighbor, static_cast<std::int16_t>(at - inventory->singular.begin() + 1), 0, 0};
        world.restoreKept(*object);
        sim_->vm().runOnObjectNow(*object, object->group, *tree, object->id, args);
        if (!object->removed) {
            ts2::diag::warnOnce("inventory: an object's \"" + std::string(kHandleDelete) + "\" left it in the world, it is put aside");
            world.keepSold(*object);
        }
    }
    // An archive not saved yet keeps the objects themselves, so they are put away again. A copied one
    // made new ones, which go.
    if (const auto* pending = token ? world.findPendingArchive(token->value2, from.neighbor) : nullptr; pending && !pending->copied) {
        for (const auto& kept : pending->objects) {
            for (const std::int16_t id : kept.parts) {
                if (auto* part = world.find(id)) {
                    world.keepSold(*part);
                }
            }
        }
    } else if (!object->removed) {
        handDrop(from.object);
    }
}

std::optional<std::int16_t> LotLife::inventoryValue(std::int16_t sim, std::uint32_t guid) {
    const auto* inventory = ownInventory(sim);
    if (inventory == nullptr) {
        return std::nullopt;
    }
    for (const auto* list : {&inventory->singular, &inventory->counted}) {
        for (const auto& token : *list) {
            if (token->guid == guid && !token->properties.empty()) {
                return token->properties[0];
            }
        }
    }
    return std::nullopt;
}

std::vector<std::int16_t> LotLife::inventoryValues(std::int16_t sim, std::uint32_t guid) {
    const auto* inventory = ownInventory(sim);
    if (inventory == nullptr) {
        return {};
    }
    for (const auto* list : {&inventory->singular, &inventory->counted}) {
        for (const auto& token : *list) {
            if (token->guid == guid) {
                return token->properties;
            }
        }
    }
    return {};
}

bool LotLife::hasInventoryToken(std::int16_t sim, std::uint32_t guid) {
    const auto* inventory = ownInventory(sim);
    if (inventory == nullptr) {
        return false;
    }
    for (const auto* list : {&inventory->singular, &inventory->counted}) {
        for (const auto& token : *list) {
            if (token->guid == guid && (token->flags & token_flag::kDeleted) == 0 && token->category == 0) {
                return true;
            }
        }
    }
    return false;
}

std::int16_t LotLife::familyFriends(std::int16_t sim) {
    // Families from 0x7D00 on are the game's own.
    constexpr std::size_t kFamily = 0x3D;
    constexpr std::uint32_t kOwnFamilies = 0x7D00;
    const auto data = personData(sim);
    const auto family = static_cast<std::uint32_t>(static_cast<std::uint16_t>(kFamily < data.size() ? data[kFamily] : 0));
    auto& world = sim_->world();
    return family < kOwnFamilies && world.hasFamily(family) ? world.familyFriends(family) : mutualFriends(sim);
}

std::vector<std::vector<std::int16_t>> LotLife::inventoryTokenValues(std::int16_t sim, std::uint32_t guid, bool singularOnly) {
    std::vector<std::vector<std::int16_t>> out;
    const auto* inventory = ownInventory(sim);
    if (inventory == nullptr) {
        return out;
    }
    for (const auto* list : {&inventory->singular, &inventory->counted}) {
        if (singularOnly && list == &inventory->counted) {
            break;
        }
        for (const auto& token : *list) {
            if (token->guid == guid) {
                out.push_back(token->properties);
            }
        }
    }
    return out;
}

bool LotLife::hasCountedToken(std::int16_t sim, std::uint32_t guid) {
    const auto* inventory = ownInventory(sim);
    return inventory != nullptr &&
           std::any_of(inventory->counted.begin(), inventory->counted.end(), [&](const auto& token) { return token->guid == guid; });
}

void LotLife::useCareerReward(std::int16_t sim, std::uint32_t guid, bool giveBack) {
    const std::int16_t neighbor = neighborId(sim);
    auto* inventory = neighbor ? sim_->world().inventory(ts2::sim::InventoryKind::Neighbor, neighbor) : nullptr;
    if (inventory == nullptr) {
        return;
    }
    if (giveBack) {
        ts2::sim::giveCareerReward(sim_->world(), neighbor, guid);
        return;
    }
    // A counted token's count is its first property.
    auto& tokens = inventory->counted;
    const auto token = std::find_if(tokens.begin(), tokens.end(), [&](const auto& t) { return t && t->guid == guid; });
    if (token != tokens.end()) {
        auto& count = (*token)->properties;
        if (!count.empty() && count[0] > 1) {
            --count[0];
        } else {
            tokens.erase(token);
        }
    }
}

std::vector<LotLife::Memory> LotLife::memories(std::int16_t sim) {
    // A memory token: flags 0x1 (visible) and 0x2 (memory), at least 12 values. Value 0 is the kind
    // (4 to 6 bad), values 6:5 the subject's GUID. The memory object must be of type 0x0F.
    constexpr std::uint16_t kMemoryFlags = 0x3;
    constexpr std::size_t kMemoryValues = 12;
    constexpr std::uint16_t kMemoryType = 0x0F;
    auto& world = sim_->world();
    auto& code = sim_->code();
    const auto* inventory = ownInventory(sim);
    if (inventory == nullptr) {
        return {};
    }
    // Line `line` of an object's catalog strings (0 its name, 1 its description, and for a Sim 2 its
    // last name), the women's set (the next string table) when asked for and not empty.
    auto catalog = [&](const ts2::sim::ObjectType& type, std::size_t line, bool female) {
        const auto set = static_cast<std::uint16_t>(type.definition.field(ts2::objd::field::kCatalogStringsId));
        std::string text = female ? code.catalogString(type.group, static_cast<std::uint16_t>(set + 1), line).value_or("") : "";
        return text.empty() ? code.catalogString(type.group, set, line).value_or("") : text;
    };
    auto filled = [&](std::uint32_t group, std::string text, const std::string& subject) {
        const auto constant = [&](int id, int index) -> std::optional<std::int16_t> {
            const auto* table = id >= 0 && id <= UINT16_MAX ? code.constants(group, static_cast<std::uint16_t>(id)) : nullptr;
            const bool known = table != nullptr && index >= 0 && static_cast<std::size_t>(index) < table->size();
            return known ? std::optional((*table)[static_cast<std::size_t>(index)]) : std::nullopt;
        };
        return ts2::content::putConstants(ts2::content::replaceToken(std::move(text), "$Subject", subject), constant);
    };
    std::vector<Memory> out;
    for (auto it = inventory->singular.rbegin(); it != inventory->singular.rend(); ++it) {
        const auto& token = **it;
        if ((token.flags & kMemoryFlags) != kMemoryFlags || token.properties.size() < kMemoryValues) {
            continue;
        }
        const auto* type = code.objectType(token.guid);
        if (type == nullptr || type->definition.field(ts2::objd::field::kType) != kMemoryType) {
            continue;
        }
        Memory m;
        m.guid = token.guid;
        m.subject = static_cast<std::uint32_t>(static_cast<std::uint16_t>(token.properties[6])) << 16 | static_cast<std::uint16_t>(token.properties[5]);
        m.good = token.properties[0] < 4 || token.properties[0] > 6;
        m.pictureGroup = type->group;
        const auto* subject = m.subject ? code.objectType(m.subject) : nullptr;
        std::string subjectName = subject ? catalog(*subject, 0, false) : "";
        bool female = false;
        if (subject != nullptr && subject->definition.field(ts2::objd::field::kType) == ts2::sim::kPersonType) {
            m.subjectNeighbor = world.neighborIdWithGuid(m.subject);
            female = m.subjectNeighbor != 0 && world.neighborPersonValue(m.subjectNeighbor, ts2::sim::kGenderPersonData) == 1;
            std::string last = catalog(*subject, 2, false);
            if (auto now = neighborName(m.subjectNeighbor)) {
                subjectName = std::move(now->first);
                last = std::move(now->last);
            }
            m.subjectFullName = ts2::content::fullName(subjectName, last);
        } else if (subject != nullptr) {
            // Some shipped Sims' objects aren't of the person type, as a stray Nervous Subject's in
            // Strangetown isn't. When a neighbor has that GUID, its portrait still shows.
            m.subjectNeighbor = world.neighborIdWithGuid(m.subject);
        }
        m.name = filled(type->group, catalog(*type, 0, female), subjectName);
        m.description = filled(type->group, catalog(*type, 1, female), subjectName);
        out.push_back(std::move(m));
    }
    return out;
}

std::int16_t LotLife::lifeStage(std::int16_t sim) {
    const auto* object = sim_->world().find(sim);
    return object ? object->personData[ts2::sim::kLifeStagePersonData] : 0;
}

std::array<int, 16> LotLife::motives(std::int16_t sim) {
    std::array<int, 16> out{};
    if (const auto* object = sim_->world().find(sim)) {
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i] = ts2::sim::wholeMotive(*object, i);
        }
    }
    return out;
}

void LotLife::setMotive(std::int16_t sim, std::size_t motive, int value) {
    if (auto* object = sim_->world().find(sim); object != nullptr && motive < object->motives.size()) {
        object->motives[motive] = static_cast<float>(value);
    }
}

void LotLife::setPersonData(std::int16_t sim, std::size_t field, std::int16_t value) {
    if (auto* object = sim_->world().find(sim); object != nullptr && object->isPerson() && field < object->personData.size()) {
        object->personData[field] = value;
    }
}

int LotLife::mood(std::int16_t sim) {
    const auto* object = sim_->world().find(sim);
    return object ? ts2::sim::wholeMotive(*object, ts2::sim::motive::kMood) : 0;
}

namespace {
// The image in a Sim's character file that pictures the Sim at its life stage, from its person data.
template <typename PersonData> std::optional<std::uint32_t> portraitImageOf(const PersonData& personData) {
    constexpr std::size_t kYoungAdultPersonData = 0xAF;
    if (personData.size() <= ts2::sim::kLifeStagePersonData) {
        return std::nullopt;
    }
    const bool youngAdult = personData.size() > kYoungAdultPersonData && personData[kYoungAdultPersonData] != 0;
    return ts2::content::portraitImage(personData[ts2::sim::kLifeStagePersonData], youngAdult);
}
} // namespace

std::optional<ts2::tga::Pixels> LotLife::portrait(std::int16_t sim) {
    const auto* object = sim_->world().find(sim);
    const auto image = object ? portraitImageOf(object->personData) : std::nullopt;
    const auto data = image ? sim_->simImage(sim, *image) : std::vector<std::uint8_t>{};
    return data.empty() ? std::nullopt : ts2::image::decode(data);
}

std::int16_t LotLife::neighborId(std::int16_t sim) {
    const auto* object = sim_->world().find(sim);
    return object ? sim_->world().neighborIdOf(*object) : 0;
}

// A Sim's portrait is the one for its life stage. A dead Sim's is the first portrait its character
// file holds instead, whatever its life stage says, so a file left holding several (some shipped
// ones do) shows the one the game shows. So is that of a Sim whose person data names no life stage,
// as shipped Knut Futa's in Strangetown is.
std::optional<LotLife::PortraitFile> LotLife::neighborPortrait(std::int16_t neighbor) {
    constexpr std::size_t kDeadPersonData = 0x44;
    // Portraits are images whose instance is a life stage's flag. Their silhouettes are the flag
    // moved up 8 bits.
    constexpr std::uint32_t kPortraitInstances = 0xFF;
    const auto* n = sim_->world().neighbor(neighbor);
    if (n == nullptr || n->personData.size() <= std::max(ts2::sim::kLifeStagePersonData, kDeadPersonData)) {
        return std::nullopt;
    }
    const bool dead = (n->personData[kDeadPersonData] & 1) != 0;
    const auto image = portraitImageOf(n->personData);
    auto file = sim_->characterFile(neighbor);
    if (!file) {
        return std::nullopt;
    }
    std::error_code ec;
    const auto written = std::filesystem::last_write_time(*file, ec);
    const bool read = filePictures_.contains(*file);
    auto& known = filePictures_[*file];
    if (!read || ec || known.written != written) {
        known = {written, {}, 0};
        try {
            const ts2::dbpf::Package package(*file);
            for (const auto& e : package.entries()) {
                if (e.key.type == ts2::types::kImage) {
                    known.images.insert(e.key.instance);
                    if (known.firstPortrait == 0 && e.key.instance != 0 && (e.key.instance & ~kPortraitInstances) == 0) {
                        known.firstPortrait = e.key.instance;
                    }
                }
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("portraits: a character file that can't be read has none: ") + ex.what());
        }
    }
    if (dead || !image) {
        return known.firstPortrait != 0 ? std::optional<PortraitFile>(PortraitFile{std::move(*file), known.firstPortrait}) : std::nullopt;
    }
    return known.images.contains(*image) ? std::optional<PortraitFile>(PortraitFile{std::move(*file), *image}) : std::nullopt;
}

std::optional<ts2::tga::Pixels> LotLife::npcPortrait(std::int16_t neighbor) {
    const auto* n = sim_->world().neighbor(neighbor);
    if (n == nullptr || n->personData.size() <= ts2::sim::kLifeStagePersonData || sim_->characterFile(neighbor)) {
        return std::nullopt;
    }
    if (const auto known = npcPortraits_.find(neighbor); known != npcPortraits_.end()) {
        return known->second;
    }
    auto& portrait = npcPortraits_[neighbor];
    const auto image = portraitImageOf(n->personData);
    const auto* type = sim_->code().objectType(n->guid);
    if (image && type != nullptr) {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, type->group);
        const auto bytes = assets_.byKey({ts2::types::kImage, type->group, *image, 0});
        portrait = bytes ? ts2::image::decode(*bytes, ts2::content::kMaxPortraitSide) : std::nullopt;
    }
    return portrait;
}

std::optional<ts2::tga::Pixels> LotLife::characterObjectPortrait(std::uint32_t guid) {
    if (const auto known = characterObjectPortraits_.find(guid); known != characterObjectPortraits_.end()) {
        return known->second;
    }
    auto& portrait = characterObjectPortraits_[guid];
    const auto* type = sim_->code().objectType(guid);
    if (type == nullptr) {
        return portrait;
    }
    constexpr std::int16_t kLifeStages[] = {1, 2, 3, 16, 19, 51};
    int count = 0;
    for (const std::int16_t stage : kLifeStages) {
        if (auto image = sim_->code().image(type->group, *ts2::content::portraitImage(stage, false), ts2::content::kMaxPortraitSide)) {
            portrait = std::move(image);
            ++count;
        }
    }
    if (count != 1) {
        portrait.reset();
    }
    return portrait;
}

} // namespace app
