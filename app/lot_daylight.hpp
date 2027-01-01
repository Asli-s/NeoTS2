#pragma once

#include "content/lighting_state.hpp"
#include "lot_light.hpp"
#include "render/irenderer.hpp"
#include "scene/assets.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace app {

class LotLife;

// Keeps a played lot lit for its time of day. When the clock's lighting state changes (7 am and 7 pm as
// shipped), the light is worked out again in the background with the new sky and skirt colours, and
// the lights of things outdoors and in rooms and the light maps fade to it over a few real seconds,
// as the game's do. The lot is relit when a script changes a lamp (Change Light) or a lamp is bought,
// moved or sold, over the light files' lamp fade time, and on its first play, as lamps are off until
// scripts run.
class LotDaylight {
public:
    // `state` is what the lot was lit with (with `environment`, its environment colour), `place`
    // where the lot stands in the scene. Without `followsClock` the state never changes.
    LotDaylight(std::shared_ptr<LotLightBase> base, std::string state, const std::array<float, 3>& environment,
                const ts2::scene::Transform& place, bool followsClock = true);
    ~LotDaylight();
    LotDaylight(const LotDaylight&) = delete;
    LotDaylight& operator=(const LotDaylight&) = delete;

    // Once a frame, after the simulation's update, with the real seconds since the last frame.
    void update(double seconds, std::span<const std::int16_t> globals, ts2::scene::Assets& assets, ts2::scene::Scene& scene,
                ts2::render::IRenderer& renderer, LotLife& life);

    // Works the light out again at the next update, for a Graphics option changed.
    void lightAgain() { again_ = true; }
    // The lot changed while played (walls built or taken out, ground levelled), `lot` as it is now in
    // `scene`. Its light is worked out again at the next update, the sun's shadow too, and the light
    // maps fade into it over the state's transition time, as the game's do.
    void lotChanged(ts2::scene::Assets& assets, const ts2::scene::Scene& scene, const ts2::content::Lot& lot);

    // The lighting state the lot is lit with, or being lit with.
    const std::string& state() const { return state_; }
    // Waits for light being worked out and puts it in with its fade done (for pictures).
    void settle(ts2::scene::Scene& scene, ts2::render::IRenderer& renderer, LotLife& life);
    // Lights the lot in `state` whatever its clock shows, until letGo.
    void hold(const std::string& state, std::span<const std::int16_t> globals, ts2::scene::Assets& assets, ts2::scene::Scene& scene,
              ts2::render::IRenderer& renderer, LotLife& life);
    void letGo(std::span<const std::int16_t> globals, ts2::scene::Assets& assets, ts2::scene::Scene& scene, ts2::render::IRenderer& renderer,
               LotLife& life);

private:
    std::vector<ts2::scene::lotlightobjects::LiveObject> liveObjects(ts2::scene::Assets& assets, const ts2::scene::Scene& scene, LotLife& life);
    void put(LotLight& light, ts2::scene::Scene& scene, ts2::render::IRenderer& renderer, LotLife& life);
    // Bounce light (not in the original game): starts filling the objects' grid beside the game
    // from the objects as they are lit now, or once the one being filled is done.
    void startObjectBounce(const ts2::scene::Scene& scene);
    // Puts a grid that is done into the scene's lit ground.
    void takeObjectBounce(ts2::scene::Scene& scene);

    std::shared_ptr<LotLightBase> base_;
    std::string state_;  // the state the lot is lit with, or being lit with
    std::string skyShown_;  // the skybox put in last (lotLightSky)
    ts2::scene::Transform place_;
    bool followsClock_ = true;
    std::string held_, heldFrom_;
    int timeOfDay_ = -1;
    ts2::content::LightingConditions conditions_;  // what the state was picked for
    // Each object with lights of its own and how strongly they shone when the light was gathered.
    // Empty and not read until the lot's scripts have run.
    struct Lamp {
        std::uint32_t object = 0, guid = 0;
        float strength = 0;
    };
    std::vector<Lamp> lamps_;
    bool lampsRead_ = false;
    std::vector<ts2::scene::lotlightobjects::LiveObject> live_;
    std::map<std::string, bool> lightModels_;
    std::optional<std::uint64_t> liveFor_;  // the world's objects version live_ was read at
    bool again_ = false;  // the lot changed
    std::uint64_t roomLightsVersion_ = 0;  // the world's room light version last lit
    std::future<std::shared_ptr<LotLight>> working_;
    // The outdoor lights fading from one state's to the next's.
    ts2::scene::ObjectLighting from_, to_;
    std::array<float, 3> environmentFrom_{1, 1, 1}, environment_{1, 1, 1};  // lot imposters' light
    std::array<float, 3> environmentNow() const;
    // While a fade runs, what moves or is made is lit part way between the lights before and the new ones.
    void fadeThingLights(ts2::scene::Scene& scene, const ts2::scene::ThingLights& before, const ts2::scene::OpeningLights& openingsBefore);
    // Lets what was lit part way go on fading where it stands.
    void fadeWhatMoved(ts2::scene::Scene& scene);
    void endThingFade(ts2::scene::Scene& scene, ts2::render::IRenderer& renderer, LotLife& life);
    ts2::scene::ThingLights thingLights_;  // the new light's own, while a fade runs
    ts2::scene::OpeningLights openingLights_;
    struct ThingFade {
        struct Lit {
            ts2::scene::ObjectLighting shown;
            ts2::scene::LightSetFade fade;
        };
        // A light of none is the daylight, `from` and `to`.
        ts2::scene::ObjectLighting light(const ts2::scene::ObjectLighting* before, const ts2::scene::ObjectLighting* now, bool sim,
                                         const std::array<float, 3>& at);

        ts2::scene::ObjectLighting from, to;
        float t = 0;
        int kept = 0;  // the fades before this one it goes on from
        bool newest = true;
        std::vector<Lit> lit;  // since the last frame
        std::size_t known = 0;  // the scene's light sets then, each fading or done
        bool missed = false;  // something lit part way couldn't fade on, so it is lit again at the end
    };
    std::shared_ptr<ThingFade> thingFade_;  // while a fade runs
    double fade_ = 1;  // 0 .. 1, 1 when done
    double fadeSeconds_ = 0;  // the fade running
    double workingFade_ = 0;  // the fade the light being worked out gets
    // The light maps the running fade goes from, by image, kept so that a fade begun while it runs
    // starts from the light seen then.
    std::map<int, ts2::scene::Image> fadeFrom_;
    std::future<std::shared_ptr<const ts2::scene::LitGround::Grid>> objectBounce_;
    bool objectBounceAgain_ = false;  // the objects were lit again while their grid was filled
};

} // namespace app
