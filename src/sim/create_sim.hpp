#pragma once

#include "sim/create_sim_events.hpp"
#include "sim/made_person.hpp"
#include "sim/made_pet.hpp"
#include "sim/vm.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>

namespace ts2::sim {

class LotSimulation;

void writePetPersonData(const MadePet& pet, std::span<std::int16_t> personData);

// Nothing here reaches a save.
class CreateSimLot {
public:
    CreateSimLot(LotSimulation& simulation, bool college) : simulation_(simulation), college_(college) {}

    struct Made {
        std::int16_t object = 0, neighbor = 0;
    };
    // Made out of the world, for the scripts to fetch. `known` gets the neighbor first, so the look can
    // be set. Nothing when the neighborhood is full.
    std::optional<Made> makeSim(int age, int gender, const std::function<void(std::int16_t neighbor)>& known);
    std::optional<Made> makePet(int species, int age, int gender, const std::function<void(std::int16_t neighbor)>& known);
    void takePersonality(const Made& from, MadePet& pet);
    void setPet(const Made& sim, const MadePet& pet);
    void setPerson(const Made& sim, const MadePerson& person);
    void changeSim(const Made& sim, int age, int gender);
    void removeSim(const Made& sim);

    // False, with `problem` set, when there is no backdrop or its script failed.
    bool tell(const CreateSimEvents::Raised& raised, std::string& problem);

private:
    std::optional<Made> putOnLot(std::int16_t neighbor, const std::function<void(std::int16_t)>& known);

    LotSimulation& simulation_;
    bool college_;
};

} // namespace ts2::sim
