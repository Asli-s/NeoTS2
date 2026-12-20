#include "content/lighting_state.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <string_view>

namespace ts2::content {

namespace {

bool sameName(const std::string& a, const std::string& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

constexpr int kFarEast = 5, kMountains = 6, kTropics = 7;  // neighborhood types

// The day's state: Seasons' weather and season, or without it the vacation neighborhood.
std::string dayState(const Lighting& lighting, const LightingConditions& c) {
    std::string name = "day";
    if (c.season) {
        if (c.overcast) {
            name = "overcast";
        } else if (*c.season == 0) {
            name = "spring";
        } else if (*c.season == 2) {
            name = "autumn";
        } else if (*c.season == 3) {
            name = "winter";
        }
    } else if (c.neighborhoodType == kFarEast) {
        name = "spring";
    } else if (c.neighborhoodType == kMountains) {
        name = "autumn";
    }
    return findState(lighting, name) ? name : "day";
}

} // namespace

LightingConditions lightingConditions(const weather::Weather& weather, bool seasons, int neighborhoodType) {
    LightingConditions out;
    if (seasons || weather.version > 0) {
        out.season = weather.values[weather::Weather::kSeason];
        out.overcast = weather.values[weather::Weather::kSkyClarity] == 1;
    }
    out.neighborhoodType = neighborhoodType;
    return out;
}

double fadeInSeconds(const Lighting::State& state) {
    constexpr double kDefault = 2.0;
    return state.transitionTimes ? std::max(0.0, static_cast<double>((*state.transitionTimes)[0])) : kDefault;
}

const Lighting::State* findState(const Lighting& lighting, const std::string& name, std::string* key) {
    if (const auto exact = lighting.states.find(name); exact != lighting.states.end()) {
        if (key) *key = exact->first;
        return &exact->second;
    }
    for (const auto& [stateName, state] : lighting.states) {
        if (sameName(stateName, name)) {
            if (key) *key = stateName;
            return &state;
        }
    }
    return nullptr;
}

namespace {
std::atomic<bool> gRealisticNights{false};

// A colour at `gain` times its brightness, in a faint moonlight tint.
std::array<float, 3> moonlit(const std::array<float, 3>& c, float gain) {
    const float brightness = (0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]) * gain;
    return {0.80f * brightness, 0.93f * brightness, 1.20f * brightness};
}
constexpr float kOutdoor = 0.65f;  // how much of the game's night light outdoors is kept
} // namespace

std::array<float, 3> realisticNightColor(const std::array<float, 3>& color) { return moonlit(color, kOutdoor); }

void setRealisticNights(bool on) { gRealisticNights = on; }

bool realisticNights() { return gRealisticNights; }

void makeNightsRealistic(Lighting& lighting) {
    constexpr float kUnlitRoom = 0.2f, kSimFill = 0.3f;
    for (auto& [name, state] : lighting.states) {
        if (stateTime(name) != StateTime::Night) {
            continue;
        }
        for (const char* light : {"sun", "sky", "fill1", "fill2"}) {
            if (const auto found = state.lights.find(light); found != state.lights.end()) {
                found->second.color = moonlit(found->second.color, kOutdoor);
            }
        }
        // The fill lights only Sims get outdoors, so that a Sim in the dark is dark too.
        for (const char* light : {"simFill1", "simFill2"}) {
            if (const auto found = state.lights.find(light); found != state.lights.end()) {
                found->second.color = moonlit(found->second.color, kSimFill);
            }
        }
        state.skylight = moonlit(state.skylight, kOutdoor);
        state.environment = moonlit(state.environment, kOutdoor);
        // A room with a lamp on keeps the game's own, as its Sims and furniture would else go dim
        // under the lamp.
        if (state.unlitRoom) {
            state.unlitRoom->lampLit = state.unlitRoom->color;
            state.unlitRoom->color = moonlit(state.unlitRoom->color, kUnlitRoom);
        }
    }
}

StateTime stateTime(const std::string& state) {
    constexpr std::string_view kNoPortals = "NoPortals";
    std::string name = state;
    if (name.size() > kNoPortals.size() && sameName(name.substr(name.size() - kNoPortals.size()), std::string(kNoPortals))) {
        name.resize(name.size() - kNoPortals.size());
    }
    for (const char* night : {"night", "demoNight", "neighborhoodnight", "vacationNight"}) {
        if (sameName(name, night)) {
            return StateTime::Night;
        }
    }
    if (sameName(name, "morning")) {
        return StateTime::Morning;
    }
    if (sameName(name, "evening")) {
        return StateTime::Evening;
    }
    return StateTime::Day;
}

std::string lotSkybox(StateTime time) {
    // The morning plays the sky effects' night group, as the night does.
    return time == StateTime::Night || time == StateTime::Morning ? "skymap-generic-night-envcube" : "skymap-generic-day-highres-envcube";
}

std::string lotLightingState(const Lighting& lighting, int timeOfDay, const LightingConditions& c) {
    const auto setting = lighting.values.find("morningEvening");
    const bool morningEvening = setting == lighting.values.end() || !(sameName(setting->second, "false") || setting->second == "0");
    std::string name = "day";
    bool day = false;
    switch (timeOfDay) {
    case 0:
        day = true;
        break;
    case 1:
        day = !morningEvening;
        name = morningEvening ? "evening" : name;
        break;
    case 2:
        name = "night";
        break;
    case 3:
        name = morningEvening ? "morning" : "night";
        break;
    default:
        break;
    }
    if (day) {
        name = dayState(lighting, c);
    } else if (c.neighborhoodType >= kFarEast && c.neighborhoodType <= kTropics) {
        name = "vacationNight";
    }
    std::string key;
    if (!c.portalLighting && findState(lighting, name + "NoPortals", &key)) {
        return key;
    }
    return findState(lighting, name, &key) ? key : std::string();
}

} // namespace ts2::content
