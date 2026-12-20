#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// The game's cutscenes (resource 0x4D51F042, named "..._cine"): a first kiss, a birthday, a wedding.
// A scene names the camera's animations and the actors. The Cinematic primitive starts one by name
// with the Sims and objects that play it, and the Sims' own scripts animate them.
namespace ts2::cinematic {

constexpr std::uint32_t kType = 0x4D51F042;

struct Actor {
    std::string name;       // "kisser", for people to read
    bool required = false;  // the scene doesn't start without it
    // What the actor is called in the scene's animations, such as "auskel::2".
    std::string sceneName;
    // The render groups the actor is in while the scene plays, which its lights go by: 1 Cinematic1, 2 Cinematic2 and
    // 4 Cinematic3. 0 leaves it in its usual ones.
    std::uint32_t renderGroups = 0;
    bool created = false;   // made for the scene and deleted after it, not given by the script
    bool atOrigin = false;  // put where the scene's origin actor stands
    std::string model;      // the model a created actor shows, "" for its own
    // The animations it plays one after another with the camera's ("..._anim"). Sims have none here,
    // as their scripts animate them.
    std::vector<std::string> animations;
};

struct Scene {
    std::string name;    // "firstKiss_cine"
    std::string camera;  // "o-cinecam-firstKiss"
    std::vector<Actor> actors;
    std::uint32_t origin = 0;  // the actor the camera's animations are placed at, an index into actors
    std::uint32_t cameraClips = 0;

    // The name of a camera animation, without "_anim". Scenes with more than one number them from 1.
    std::string cameraClip(std::uint32_t index) const;
};

// Throws std::runtime_error for broken data.
Scene parse(std::span<const std::uint8_t> data);

} // namespace ts2::cinematic
