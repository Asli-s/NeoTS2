#pragma once

#include "formats/cinematic_scene.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ts2::sim {

class World;
struct SimObject;

// The type of the stand-in object ("Cinematic Placeholder") the game makes for each of a scene's props.
constexpr std::uint32_t kCutsceneProp = 0xCD87F642;

// A cutscene the Cinematic primitive loaded. It waits for the first Animate Sim of one of its actors,
// so the camera and the Sims start together, and is over when the camera's last animation is.
struct Cutscene {
    std::shared_ptr<const cinematic::Scene> scene;
    // One for each of the scene's actors, in its order.
    struct Actor {
        std::int16_t object = 0;  // 0 for an optional one that isn't there
        bool created = false;
        std::size_t clipsStarted = 0;
        double nextClipMs = 0;
    };
    std::vector<Actor> actors;
    std::vector<std::int16_t> carried;  // what sat in the actors' own slots as the scene loaded
    bool flipped = false;      // every animation mirrored sideways, as the Sims' own are
    bool wholeHouse = false;   // the house shown whole, with its roof, in place of a cutaway
    bool solidObjects = false;  // what stands between the camera and the actors doesn't fade
    struct CameraClip {
        std::string name;  // without "_anim"
        double startMs = 0;
        double endMs = 0;
    };
    std::vector<CameraClip> camera;  // one after another, their times on the world's clock once it plays
    bool playing = false;
    std::uint32_t number = 0;  // tells one cutscene from the next

    bool has(std::int16_t object) const;
    // Whether the object always shows in the scene: an actor, or something one carried into it.
    bool shows(std::int16_t object) const;
    // Plumbobs and skill meters go while the scene plays, as it brings plumbobs of its own.
    bool hides(const SimObject& object) const;
    std::int16_t originObject() const { return scene->origin < actors.size() ? actors[scene->origin].object : std::int16_t{0}; }
};

// The scene of this name ("firstKiss_cine"), null when the game has none.
using CutsceneScenes = std::function<std::shared_ptr<const cinematic::Scene>(const std::string& name)>;

// Starts the actors' next animations and ends the scene once the camera's are over. Runs each tick.
void stepCutscene(World& world, double nowMs);
// Ends the scene at once: its props are deleted.
void endCutscene(World& world);

} // namespace ts2::sim
