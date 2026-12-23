#pragma once

#include "content/cameras.hpp"
#include "scene/builder.hpp"
#include "scene/neighborhood_lighting.hpp"
#include "scene/neighborhood_plumbobs.hpp"
#include "scene/neighborhood_scene.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <vector>

namespace app {

// The lots households live on (the neighborhood's families with a lot and members, not the game's
// own families from id 32000 up).
std::vector<std::uint32_t> livedInLots(const std::filesystem::path& folder);

// How many neighborhood tiles the ground around a lot reaches in lot view: the newest product's
// lotSkirtSizeIncrease (Res/Config/globalProps.xml), or 9 when it isn't set.
int lotSkirtMargin(const std::filesystem::path& install);

// How the neighborhood looks by day or by night, from the lighting state the game picks for each:
// "neighbourhood" by day, "neighborhoodnight" by night.
struct NeighborhoodTime {
    ts2::scene::NeighborhoodLight terrain;  // what the terrain's light map is made with
    std::optional<ts2::scene::ObjectLighting> objects;
    std::array<float, 3> imposters{1, 1, 1};  // the state's environment colour, which lot imposters take
    std::vector<ts2::scene::Image> sky;      // the sky cube's six faces, empty to keep the one built
};
struct NeighborhoodTimes {
    NeighborhoodTime day;
    std::optional<NeighborhoodTime> night;  // none when the install's lighting has no night state
    bool atNight = false;                   // the neighborhood's saved Day/Night Toggle
    const NeighborhoodTime& now() const { return atNight && night ? *night : day; }
};

// The effect state bits the neighborhood plays its effects with: bit 0 by day, bit 11 as its camera is always
// outside, and those of its season and weather.
std::uint32_t neighborhoodEffectState(bool night, const ts2::weather::Weather& weather = {});

// A neighborhood's id from the identity record in its own package, none when it can't be read.
std::optional<std::int32_t> neighborhoodId(const std::filesystem::path& hoodPackage);

// Each sub-neighborhood chooser's button has a version with a plus for a neighborhood without that kind.
constexpr std::uint32_t kUniversityChooser = 0x00000004, kDowntownChooser = 0x00000006, kVacationChooser = 0x00000008,
                        kShoppingChooser = 0x10000003;
// Only Open for Business's own shopping districts count for its chooser, though other packs add
// neighborhoods of the same type.
std::set<std::uint32_t> choosersWithoutPlus(const std::filesystem::path& folder);

// Adds a neighborhood (its own package, see scene::addNeighborhood) to the scene with the install's paint
// rules, lighting, road materials, imposter lift and object catalog, and its decorations' ground decals.
// `variantSeed` fixes the ground's texture variants and decal picks. It is lit by day or night as saved,
// and `times` gets both looks. Imposters take the High pictures kept in `highImposters` when given.
ts2::scene::NeighborhoodSceneStats buildNeighborhood(ts2::scene::SceneBuilder& builder, const std::filesystem::path& install,
                                                     const std::filesystem::path& hoodPackage, ts2::content::EffectsFiles& effects,
                                                     std::optional<std::uint32_t> variantSeed = std::nullopt,
                                                     NeighborhoodTimes* times = nullptr, const std::filesystem::path& highImposters = {});

// Not in the original game: how bright the pool-style sea is in the look shown now, by day 1 and less
// at night, from how the light map lights flat ground (see scene::PaintedTerrain::seaLight).
float seaLight(const NeighborhoodTimes& times);

// Adds to `plumbobs` the effects the game shows over lots: over a lot a household lives on, the
// green plumbob (fxNeighborhoodPlumbob), or EP3_NhoodPlumbobNoGlow while the household is away. An
// apartment building shows EP8_NhoodApartment while a family is at home in it, else
// EP8_NhoodApartmentNoGlow. Each lot with an imposter gets both effects of its kind, and
// showPlumbobs picks the one shown. Lots without an imposter get none.
void addPlumbobs(ts2::scene::SceneBuilder& builder, ts2::content::EffectsFiles& effects, const std::filesystem::path& folder,
                 const ts2::scene::NeighborhoodSceneStats& stats, ts2::scene::NeighborhoodPlumbobs& plumbobs);
// Shows the effect each lot's households call for now, read from the neighborhood's families, and
// hides the rest.
void showPlumbobs(const std::filesystem::path& folder, const ts2::scene::NeighborhoodSceneStats& stats, ts2::scene::NeighborhoodPlumbobs& plumbobs);
// Adds the effects addPlumbobs gives one lot, for a lot placed after the neighborhood was built.
void addLotPlumbobs(ts2::scene::SceneBuilder& builder, ts2::content::EffectsFiles& effects, const ts2::scene::LotFootprint& lot,
                    ts2::scene::NeighborhoodPlumbobs& plumbobs);

} // namespace app
