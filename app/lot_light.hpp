#pragma once

#include "content/lighting.hpp"
#include "lot_casters.hpp"
#include "scene/assets.hpp"
#include "scene/lot_light_objects.hpp"
#include "scene/scene.hpp"
#include "street_shadow.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ts2::content {
struct Lot;
}

namespace app {

// What Graphics options change in a lot's light from the next time it is worked out: the buildings'
// sun shadow over the lot (heightMapShadows, off with Shadows Off) and light through windows
// (portalLighting, off at Low Lighting Quality). With `sunApart` (Sun Shadows at Realistic, not in the
// original game) a played lot's light keeps the sun apart (see lotlightmaps::Sunlight::apart).
// With `lampShadows` (Lamp Shadows, not in the original game) the scene is given its lit lamps.
struct LotLightOptions {
    bool sunShadow = true, portals = true, sunApart = false, lampShadows = false;
    bool operator==(const LotLightOptions&) const = default;
};
void setLotLightOptions(const LotLightOptions& options);
bool portalLighting();
std::string lotLightOptionsText();

// Not in the original game, which lights each lot by its own front: with this on, lights point the
// way Lighting.txt gives them in the neighborhood, so lots turned differently cast shadows the same
// way. Set once at the start.
void setNeighborhoodSun(bool on);
bool neighborhoodSun();
// A lot shown without its simulation has every lamp off. With this they are all on, for pictures.
void setLampsOnWithoutPlay(bool on);
// Where a lot stands in its neighborhood, for the neighborhood's sun. With `casters`, it and the lots
// near it shadow each other.
struct LotStanding {
    std::uint32_t id = 0;
    ts2::scene::Transform place;
    std::shared_ptr<LotCasters> casters;
};

// What lighting a lot needs that does not change with the lighting state, kept from when the lot was
// first lit so that it can be lit again in another state while it is played.
struct LotLightBase;
// The lighting settings the lot is lit by, its own lighting file's among them.
const ts2::content::Lighting& lotLighting(const LotLightBase& base);
// A lot's light in one lighting state, gathered from the game's files and then worked out.
struct LotLight;

// The game's lighting state for drawing a lot as its neighbors see it, in its imposter (Lighting.txt).
inline constexpr const char* kImposterLighting = "neighbourhoodImposter";
// Create a Sim's studio keeps the original light even with objectlights::setLightsByType on, as its
// spot lamps light the whole room.
inline constexpr const char* kCreateSimLighting = "CAS";

// The lighting state the game lights a lot with at the hour its clock was saved at.
std::string savedLightingState(const ts2::content::Lighting& lighting, const ts2::content::Lot& saved);

// Works out a lot's light the way the game does in lighting state `state` (lamps off until the
// lot's own scripts switch them, see LotDaylight) and fills the scene's floor and wall light maps
// and its objects' lights with it. `saved` is the lot as loaded from `lotPackage`. Returns what
// lighting the lot again needs, or null when there is nothing to light. With `skirt` the lamps' light
// and the sun's shadow past the lot's edge are worked out too. `standing` turns its lights with
// setNeighborhoodSun on. `band` takes the sun's shadow on the ground around the lot.
std::shared_ptr<LotLightBase> lightLot(ts2::scene::Assets& assets, ts2::scene::Scene& scene, const ts2::content::Lot& saved,
                                       const std::filesystem::path& lotPackage, const std::string& state, bool skirt = true,
                                       const LotStanding* standing = nullptr, LotShadowBand* band = nullptr);

// What lighting the lot needs after it changed while played (walls built or taken out, ground
// levelled): `lot` as it is now in `scene`, which keeps its light maps' layout. Null when it gives
// nothing to light.
std::shared_ptr<LotLightBase> lotLightChanged(ts2::scene::Assets& assets, const LotLightBase& was, const ts2::scene::Scene& scene,
                                              const ts2::content::Lot& lot);

// Lighting the lot again in another state, in three steps. First the lot's lamps, windows and doors
// in `state`, read from the game's files (on the thread that uses `assets`), or null without that state.
// `strength` gives how strongly each object's lights shine now, by the id and type GUID the lot
// saved, all off without it. `roomPercent` gives each room's light percent, the lot's saved ones
// without it. Lamps in a room below 100 stay off. The skybox isn't read again when it is `shownSky`
// (a lotLightSky name), the one the scene shows.
// The names of the materials each object's model wears in the scene, by object id. The scene must
// outlive the function.
std::function<std::vector<std::string>(std::uint32_t object)> wornMaterials(const ts2::scene::Scene& scene);
std::shared_ptr<LotLight> gatherLotLight(ts2::scene::Assets& assets, std::shared_ptr<LotLightBase> base, const std::string& state,
                                         const std::function<float(std::uint32_t object, std::uint32_t guid)>& strength = {},
                                         const std::function<std::int16_t(std::int16_t room)>& roomPercent = {},
                                         const std::string& shownSky = {},
                                         const std::function<std::vector<std::string>(std::uint32_t object)>& lampMaterials = {},
                                         const std::vector<ts2::scene::lotlightobjects::LiveObject>* live = nullptr);
// Then the light worked out, on any thread (one at a time for a lot).
void workOutLotLight(LotLight& light);
// Then put into the lot's scene (`place` is where the lot stands in it): its sky, its light maps and
// the sun on what scripts don't move. LotLife::relightAll lights the scripted objects.
struct PutLight {
    std::vector<int> images;            // for the renderer (Renderer::setImages)
    std::vector<std::size_t> instances; // lit anew (Renderer::setLights)
    bool sky = false;                   // the skybox changed (Renderer::setSkybox)
};
// With `replaced`, only light maps whose pixels changed are put in, and each one put in is kept
// there as it was before.
PutLight putLotLight(ts2::scene::Scene& scene, const LotLight& light, const ts2::scene::Transform& place,
                     std::map<int, ts2::scene::Image>* replaced = nullptr);
// The outdoor lights on objects in that state, placed by `place`.
ts2::scene::ObjectLighting outdoorLotLight(const LotLight& light, const ts2::scene::Transform& place);
const std::string& lotLightState(const LotLight& light);
// The skybox the light shows, by its texture's name and the Sky option.
const std::string& lotLightSky(const LotLight& light);
// The state's environment colour (see content::Lighting::State::environment).
const std::array<float, 3>& lotLightEnvironment(const LotLight& light);

} // namespace app
