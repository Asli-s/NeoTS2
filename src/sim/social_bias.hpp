#pragma once

#include "sim/find_best_interaction.hpp"
#include "sim/world.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace ts2::sim {

// Whether an object is on a tile inside the lot's bounds, for free will and effects.
bool onLotForAutonomy(const World& world, const SimObject& object);

class SocialBias {
public:
    SocialBias(World& world, const SimObject& me, const AutonomyTunings& tunings);

    float factor(const SimObject& object, const ttab::Interaction* line) const;
    // How much more an object is worth to me when I own it, 1 when I don't.
    float ownership(const SimObject& object) const;

private:
    void gather();
    std::int16_t groupOf(const SimObject& sim) const;
    void noteGroup();
    void addInfluence(std::int16_t neighbor, float weight, float start, float end, bool furious);

    World& world_;
    const SimObject& me_;
    const AutonomyTunings& tunings_;
    struct Influence {
        double x, y;  // in tiles
        std::int32_t level;
        std::int16_t room;
        float weight, start, end;
        bool furious;
    };
    std::set<std::int16_t> furious_;  // neighbor ids
    std::int16_t group_ = 0;          // neighbor id
    std::map<std::pair<std::int16_t, std::int16_t>, std::set<std::int16_t>> joined_;
    std::vector<Influence> influences_;
};

} // namespace ts2::sim
