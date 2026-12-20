#pragma once

#include "content/lighting.hpp"
#include "formats/weather.hpp"

#include <array>
#include <optional>
#include <string>

namespace ts2::content {

// What besides the clock decides a lot's lighting state.
struct LightingConditions {
    // Seasons' weather, when the game has it: the season (0 spring, 1 summer, 2 autumn, 3 winter)
    // and whether the sky is overcast.
    std::optional<int> season;
    bool overcast = false;
    // The type of the neighborhood the lot is in (global 0x36). Types 5 to 7 are Bon Voyage's
    // vacation neighborhoods: Far East, mountains and tropics.
    int neighborhoodType = 0;
    // The game's portal lighting (off at the Low lighting option uses the "...NoPortals" states).
    bool portalLighting = true;

    bool operator==(const LightingConditions&) const = default;
};

// The conditions on a lot with this weather, in a neighborhood of this type. Without Seasons
// (`seasons` false and no weather record) there is no season.
LightingConditions lightingConditions(const weather::Weather& weather, bool seasons, int neighborhoodType);

// How long the lot's light takes to fade into this state, in seconds: the first of its
// "transitionTimes", 2 when it has none.
double fadeInSeconds(const Lighting::State& state);

// A lighting state by name, any case (the files write "Winter", the game asks for "winter").
const Lighting::State* findState(const Lighting& lighting, const std::string& name, std::string* key = nullptr);

// The name of the lighting state the game lights a lot with at `timeOfDay` (the Time Of Day global:
// 0 day, 1 evening, 2 night, 3 morning), as written in the light files. Empty when the light files
// have none of the states it could pick. With "morningEvening" off (as shipped), morning is lit as
// night and evening as day.
std::string lotLightingState(const Lighting& lighting, int timeOfDay, const LightingConditions& conditions = {});

// The part of the day a lighting state belongs to, as the game sorts states for its sky and
// effects: "night", "demoNight", "neighborhoodnight" and "vacationNight" are night, "morning" and
// "evening" their own, and every other state day. A "...NoPortals" state goes with its own.
enum class StateTime { Morning, Day, Evening, Night };
StateTime stateTime(const std::string& state);

// Realistic nights, which the original game doesn't have: the light files' night states are read
// with their blue taken down to a faint moonlight tint, the outdoor light and the fill light on Sims
// dimmed, and the light given to rooms nothing lights almost gone. Set before the light files are read.
void setRealisticNights(bool on);
bool realisticNights();
// Changes the night states of `lighting` that way.
void makeNightsRealistic(Lighting& lighting);
// A night colour of the game's as realistic nights show it outdoors.
std::array<float, 3> realisticNightColor(const std::array<float, 3>& color);

// The skybox texture behind a lot (the lot sky effects' plain-weather skyboxes). The morning has the
// night's sky and the evening the day's. Seasons and weather pick other day skies.
std::string lotSkybox(StateTime time);

} // namespace ts2::content
