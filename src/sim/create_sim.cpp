#include "sim/create_sim.hpp"

#include "sim/lot_simulation.hpp"

#include <array>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kBackdrop = 0x8C9971B6, kCollegeBackdrop = 0x8E8164D4;
constexpr std::uint16_t kEventTree = 0x1008;
constexpr std::size_t kLifeAgePersonData = 0x3A, kSexPersonData = 0x41, kAspirationPersonData = 0x2E, kSelectionFlags = 0x9E,
                      kYoungAdultPersonData = 0xAF;
constexpr int kYoungAdultAge = 0x40;

void set(std::vector<std::int16_t>& data, std::size_t index, std::int16_t value) {
    if (index < data.size()) {
        data[index] = value;
    }
}

} // namespace

std::optional<CreateSimLot::Made> CreateSimLot::makeSim(int age, int gender, const std::function<void(std::int16_t)>& known) {
    World& world = simulation_.world();
    const auto neighbor = simulation_.vm().addNewCharacter(age, gender);
    const auto guid = neighbor ? world.neighborGuid(*neighbor) : std::nullopt;
    if (!guid) {
        return std::nullopt;
    }
    if (auto* data = world.neighborPersonData(*neighbor)) {
        set(*data, kAspirationPersonData, 0);
    }
    known(*neighbor);
    SimObject* sim = simulation_.vm().create(*guid, true);
    if (sim == nullptr) {
        world.dropAddedNeighbor(*neighbor);
        return std::nullopt;
    }
    if (kSelectionFlags < sim->personData.size()) {
        sim->personData[kSelectionFlags] = 1;
    }
    return Made{sim->id, *neighbor};
}

void CreateSimLot::changeSim(const Made& sim, int age, int gender) {
    World& world = simulation_.world();
    const auto change = [&](auto& data) {
        if (kYoungAdultPersonData < data.size()) {
            data[kLifeAgePersonData] = newCharacterAge(age);
            data[kSexPersonData] = gender == 1 ? 1 : 0;
            if (age == kYoungAdultAge) {
                data[kYoungAdultPersonData] = 1;
            }
        }
    };
    if (auto* data = world.neighborPersonData(sim.neighbor)) {
        change(*data);
    }
    if (SimObject* object = world.find(sim.object); object != nullptr && object->isPerson()) {
        change(object->personData);
    }
}

void CreateSimLot::setPerson(const Made& sim, const MadePerson& person) {
    World& world = simulation_.world();
    if (auto* data = world.neighborPersonData(sim.neighbor)) {
        person.toPersonData(*data);
    }
    if (SimObject* object = world.find(sim.object); object != nullptr && object->isPerson()) {
        person.toPersonData(object->personData);
    }
}

void CreateSimLot::removeSim(const Made& sim) {
    World& world = simulation_.world();
    if (SimObject* object = world.find(sim.object); object != nullptr && object->isPerson()) {
        world.remove(*object);
    }
    world.dropAddedNeighbor(sim.neighbor);
}

bool CreateSimLot::tell(const CreateSimEvents::Raised& raised, std::string& problem) {
    const std::uint32_t guid = college_ ? kCollegeBackdrop : kBackdrop;
    SimObject* backdrop = simulation_.world().nextAfter(0, [&](const SimObject& o) { return !o.removed && o.definition.guid() == guid; });
    const ObjectType* type = simulation_.code().objectType(guid);
    if (backdrop == nullptr || type == nullptr) {
        problem = "the lot has no backdrop object";
        return false;
    }
    const std::array<std::int16_t, 3> args{static_cast<std::int16_t>(raised.event), raised.sim, raised.place};
    const RunResult run = simulation_.vm().runEvent(*backdrop, type->group, kEventTree, backdrop->id, args);
    if (run.outcome != Outcome::True && run.outcome != Outcome::False) {
        problem = run.reason + " " + run.detail;
        return false;
    }
    return true;
}

} // namespace ts2::sim
