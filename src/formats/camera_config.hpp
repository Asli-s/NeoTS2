#pragma once

#include <array>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::camera {

// One zoom level of a camera from the game's camera files (TSData/Res/UserData/Cameras). Angles are in
// degrees. `distance` is the straight-line distance from the camera to what it looks at.
struct ZoomLevel {
    float distance = 0;
    float fov = 0;  // across the screen
    float nearClip = 0, farClip = 0;
    float pitchMin = 0, pitchMax = 0;
};

struct Config {
    std::string name, controller;
    int defaultZoom = 0;
    std::vector<ZoomLevel> levels;  // as listed: farthest first
    int defaultOrientation = 0;
    std::vector<float> orientations;  // yaw angles
    // A camera without zoom levels (the free camera) gives one near and far clip.
    std::optional<std::array<float, 2>> clip;
    // Create a Sim's cameras, which have no zoom levels, give one field of view too.
    std::optional<float> fov;
    // How far in from each edge of the neighborhood the camera's target is kept, as fractions of its
    // size (`constrain`). Which value is which edge is not known yet. Every file gives four equal values.
    std::optional<std::array<float, 4>> constrain;
    // How slowly the zoom and the turning ease (`smoothing`, 0 when not stated), and how far a notch of the mouse wheel zooms (`wheel`).
    std::optional<std::array<int, 2>> smoothing;
    std::optional<float> wheel;
    // The camera's named settings (`setparam <name> <value>`), by name in lower case.
    std::map<std::string, float> params;
    // As 0 is a pitch too.
    bool pitchStated = false;
    // A named setting, or `otherwise` when the file doesn't set it.
    float param(const std::string& key, float otherwise) const {
        const auto it = params.find(key);
        return it == params.end() ? otherwise : it->second;
    }
};

// Reads the `camera` blocks of one camera file (the syntax is described in cameras.txt).
std::vector<Config> parse(std::string_view text);

// Ignores case, as the game does.
bool isNamed(const Config& config, std::string_view name);
// Only what `later` states changes, without values no camera could work with.
void merge(Config& camera, const Config& later);

// The pitch, in degrees, at a distance: the game blends the pitches of the two zoom levels around
// it by distance, holding the end values beyond the first and last levels. `blend` (0 to 1) goes
// from the levels' minimum pitch to their maximum.
float pitchAt(const Config& config, float distance, float blend = 0);
// The level of detail effects play at from a distance: 1 at the first (farthest) zoom level and one more
// for each level closer, with the share of the way to the next. 1 for a camera with fewer than two levels.
float effectDetailAt(const Config& config, float distance);
// The near clip distance at a distance, blended between zoom levels the same way.
float nearClipAt(const Config& config, float distance);
// The field of view, in degrees, at a distance, blended between zoom levels the same way.
float fovAt(const Config& config, float distance);
// The zoom level a distance is at: the first level, farthest first, at or nearer than it, else the
// nearest level. -1 for a camera without levels.
int zoomLevelAt(const Config& config, float distance);

} // namespace ts2::camera
