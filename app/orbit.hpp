#pragma once

#include "edge_scroll.hpp"

#include "formats/camera_config.hpp"
#include "render/irenderer.hpp"
#include "scene/hood_drift.hpp"
#include "scene/neighborhood_scene.hpp"

#include "platform/platform.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <optional>

namespace app {

using ts2::render::Vec3;

constexpr float kPi = 3.14159265358979f;

// Eases `value` toward `goal` for `ms` milliseconds, as the game eases its camera's values: each
// step is 0.02/`period` of the way left per millisecond, at least `least` units (the length of
// the step for several values), and lands on the goal once it would reach or pass it.
template <std::size_t N>
void easeToward(std::array<float, N>& value, const std::array<float, N>& goal, float ms, float period, float least) {
    std::array<float, N> left{}, step{};
    float leftSq = 0, stepSq = 0;
    const float f = ms * 0.02f / period;
    for (std::size_t k = 0; k < N; ++k) {
        left[k] = goal[k] - value[k];
        step[k] = left[k] * f;
        leftSq += left[k] * left[k];
        stepSq += step[k] * step[k];
    }
    if (stepSq >= least * least ? leftSq < stepSq : leftSq <= least * least) {
        value = goal;
        return;
    }
    if (stepSq < least * least) {
        const float scale = least / std::sqrt(leftSq);
        for (std::size_t k = 0; k < N; ++k) {
            step[k] = left[k] * scale;
        }
    }
    for (std::size_t k = 0; k < N; ++k) {
        value[k] += step[k];
    }
}

// Eases the scalar `value` toward `goal` the same way.
inline void easeToward(float& value, float goal, float ms, float period, float least) {
    const float left = goal - value;
    const float step = ms * left * 0.02f / period;
    if (step * step < least * least) {
        value = left * left <= least * least ? goal : value + (left > 0 ? least : left < 0 ? -least : 0.0f);
    } else {
        value = left * left < step * step ? goal : value + step;
    }
}

// An angle in radians brought into [0, 2 pi). An angle that isn't finite gives 0.
inline float wrapAngle(float a) {
    if (!std::isfinite(a)) {
        return 0;
    }
    a = std::fmod(a, 2 * kPi);
    if (a < 0) {
        a += 2 * kPi;
    }
    return a < 2 * kPi ? a : 0.0f;
}

// Eases the angle `value` toward `goal` the same way, the short way round.
inline void easeAngleToward(float& value, float goal, float ms, float period, float least) {
    value = wrapAngle(value);
    const float left = std::remainder(wrapAngle(goal) - value, 2 * kPi);
    float eased = value;
    easeToward(eased, value + left, ms, period, least);
    value = eased;
}

// The last frames' lengths in seconds. Cameras move by their average, as the time between frames can
// swing widely while the screen still shows them evenly.
class FrameTimes {
public:
    FrameTimes() { recent_.fill(1.0f / 60); }

    // The average with this frame, `dt` seconds, added. Over time it adds up to the same as the
    // frames themselves.
    float average(float dt) {
        recent_[next_] = dt;
        next_ = (next_ + 1) % recent_.size();
        float sum = 0;
        for (const float frame : recent_) {
            sum += frame;
        }
        return sum / static_cast<float>(recent_.size());
    }

private:
    std::array<float, 8> recent_{};
    std::size_t next_ = 0;
};

// A camera circling a point: its distance, and its angles around and above the point. Quarter
// turns ease toward `yawGoal`.
struct Orbit {
    Vec3 target{0, 0, 0};
    float distance = 30, yaw = -kPi / 4, pitch = 0.7f;
    float yawGoal = -kPi / 4;
    float minDistance = 1, maxDistance = 300;  // how near and far the camera may zoom
    float minFar = 500;                       // the least distance it sees to
    // A camera from the game's camera files: when set, it gives the field of view and clipping,
    // and the pitch follows the distance.
    std::optional<ts2::camera::Config> rig;
    // Where the target is easing to, for a camera that eases its moves as the lot camera does.
    // Without one, moves take the target at once.
    std::optional<Vec3> goal;
    double easeCarry = 0;  // milliseconds not yet eased
    // The scroll speed along the ground, in units, from a right-button drag or the scroll keys.
    // Each frame the goal is set `zoomPeriod` times this far ahead of the target.
    std::array<float, 2> dragSpeed{0, 0};
    // The scroll keys' screen offset in pixels (y down), easing toward 50 pixels each way a key
    // is held. While it is not zero it sets the scroll speed each frame as a drag would, and the
    // step it reaches zero stops the scroll.
    Vec3 keyOffset{0, 0, 0};
    bool keyScrolling = false;
    // Which way the scroll keys ask for along each axis (-1, 0 or 1, twice that for an arrow pressed
    // with Shift), and which of them were held at the last step, in the order of kScrollKeys.
    std::array<float, 2> keyGoal{0, 0};
    std::array<bool, 8> scrollKeysHeld{};
    // The window's pixels in one of the game's. The system shows the game, which doesn't know about
    // display scaling, a scaled-down window. The scroll keys' offset and the mouse's turn count those
    // pixels, so they keep the game's speed at any display scale.
    float gamePixel = 1;
    bool keysOn = true;  // off while a menu over the view takes the keys
    bool keysTaken = false;  // a text box being typed into has the keyboard
    bool cameraHeld = false;  // a dialog is open: the camera's keys, the wheel and drags do nothing
    // Where the pitch sits between the rig's minimum and maximum pitch at this zoom (0 to 1), and
    // where it is easing to.
    float pitchBlend = 0, pitchBlendGoal = 0;
    // How far above the target the camera aims and circles (the camera file's
    // pivotheightabovefloor), so the target sits below the middle of the screen.
    float pivotHeight = 0;
    // A middle-button drag's mouse movement since the last frame, in pixels, from the press point
    // the pointer is put back to after each move. Moves between frames are added up, as Windows
    // merges them before the game sees one.
    std::array<float, 2> turnMove{0, 0};
    // That movement still to be turned by, in pixels, and how much of it each step takes. A frame
    // holds one step or two, so taking it all in a frame's first step would make a steady drag
    // move the view unevenly.
    std::array<float, 2> turnLeft{0, 0}, turnRate{0, 0};
    // What the steps took and no turn has used yet. The game ignores the mouse move after each turn,
    // the one putting the pointer back causes, so it turns at most every second step, each time by
    // the movement since the last.
    std::array<float, 2> turnGathered{0, 0};
    bool turnSkipStep = false;
    // The yaw a step before `previous`. The view is drawn by the average of two steps, as a slow turn
    // taken every second step would otherwise move in stairs.
    float yawBeforePrevious = 0;
    FrameTimes frameTimes;  // for a camera with a goal
    // Added to the yaw where the camera stands, by the neighborhood camera's drift.
    float yawOffset = 0;
    // Where the zoom distance is easing to, for a camera with a goal.
    float distanceGoal = 30;
    // Set by the wheel, which leaves the zoom between the rig's levels. A step in then only clears
    // it, a step out clears it and steps, as in the game.
    bool freeZoom = false;
    // The lot and neighborhood cameras' keys. Z and the keypad's + step one zoom level in a press, X
    // and the keypad's - one level out, and comma and period turn while held. Other cameras zoom
    // while Z and X are held and don't turn by key.
    bool levelKeys = false;
    // Which way comma and period ask to turn: -1 comma, 1 period, by what is printed on them. As in
    // the game, the last pressed wins and letting go of either stops the turn. Their offset eases toward the
    // keyboardrotation speed each way a key is held (0 when let go) and is sent each step as a
    // middle-button turn of that many pixels, so the turn eases in and out. The defaults are the
    // Live camera's settings.
    int turnKey = 0;
    float turnKeyOffset = 0;
    // The puck's zoom button held: -1 in, 1 out, 0 none. Each step it moves the zoom goal by
    // `puckZoomShare` of (zoom + 10), as a free zoom, as the game's puck does while held. The share
    // is 0.02 times the camera file's keyboardzoomscale: 0.04 on a lot, 0.06 over the neighborhood.
    int puckZoom = 0;
    float puckZoomShare = 0.04f;
    // A held = (-1) or - (1), at the speed of the puck's buttons. Letting go of either key stops it.
    int zoomKey = 0;
    // The controller's scroll stick (right and down positive, each -1 to 1) and its zoom (-1 in, 1
    // out), both added to the keys' and the puck's. 0 without a controller.
    std::array<float, 2> padScroll{0, 0};
    float padZoom = 0;
    EdgeScroll edgeScroll;
    // The puck's arrow held: -1 the left one, 1 the right one, 0 none. They turn as comma and period
    // do, the left one as comma.
    int puckTurn = 0;
    float turnKeySpeed = 200, turnKeyPeriod = 1, turnKeyMinChange = 0.5f;
    // The least step of each eased value (the camera file's defaultminchange), and the scroll keys'
    // ease period, least step and offset in pixels (keyboardtranslationlerpsteps, -lerpminchange
    // and -speed). The defaults are the Live camera's.
    float minChange = 0.02f;
    float keyPeriod = 1, keyMinChange = 0.001f, keySpeed = 50;
    // Keeps a scrolled goal where the camera may go (the lot camera: near the lot).
    std::function<void(Vec3&)> limitGoal;
    // The neighborhood camera's hill rule: true when the camera, looking at a goal from a zoom level
    // (0 is the farthest), would come too near the ground. Other cameras have none.
    std::function<bool(const Orbit&, const Vec3&, std::size_t)> tooNearGround;
    // A camera with a goal moves in steps 120 times a second, as the game's camera steps, so it
    // moves at the same speed at any frame rate. It is drawn between the step before (`previous`)
    // and the last one, `between` (0 to 1) of the way. `stepTime` is the time not yet stepped.
    struct Pose {
        Vec3 target{0, 0, 0};
        float yaw = 0, pitch = 0, distance = 0;
    };
    std::optional<Pose> previous;
    float between = 1, stepTime = 0;
    // What the camera tracks (a Sim's root_trans in the world), none while it tracks nothing.
    // Scrolling and changing storey end the tracking, turning and zooming don't.
    std::function<std::optional<Vec3>()> subject;
    // Not in the original game, an option: the goal stays on the subject every step, so the camera
    // glides after it instead of jumping each time the subject leaves the dead zone.
    bool smoothFollow = false;

    // The camera file's `smoothing` and `wheel`, by default the game's own values for a file without them.
    // The first number of `smoothing` slows the zoom and also speeds up scrolling.
    float zoomPeriod = 7, yawPeriod = 8, wheelScale = 2;

    // Takes the easing settings from the camera file.
    void useRigEasing() {
        if (rig) {
            const auto [zoom, turn] = rig->smoothing.value_or(std::array<int, 2>{});
            zoomPeriod = zoom > 0 ? static_cast<float>(zoom) : 7.0f;
            yawPeriod = turn > 0 ? static_cast<float>(turn) : 8.0f;
            wheelScale = rig->wheel && *rig->wheel > 0 ? *rig->wheel : 2.0f;
            // A negative least step would ease away from the goal and never settle.
            minChange = std::max(0.0f, rig->param("defaultminchange", minChange));
            keyPeriod = std::max(1.0f, rig->param("keyboardtranslationlerpsteps", keyPeriod));
            keyMinChange = std::max(0.0f, rig->param("keyboardtranslationlerpminchange", keyMinChange));
            keySpeed = rig->param("keyboardtranslationspeed", keySpeed);
            turnKeySpeed = rig->param("keyboardrotationspeed", turnKeySpeed);
            turnKeyPeriod = std::max(1.0f, rig->param("keyboardrotationlerpsteps", turnKeyPeriod));
            turnKeyMinChange = std::max(0.0f, rig->param("keyboardrotationlerpminchange", turnKeyMinChange));
            // A broken file's scale is kept from 0 to 50, so the zoom buttons never turn around.
            puckZoomShare = std::clamp(rig->param("keyboardzoomscale", puckZoomShare / 0.02f), 0.0f, 50.0f) * 0.02f;
        }
    }

    // For where a key's release can't be seen.
    void letGoOfKeys() { turnKey = zoomKey = 0; }

    void zoomTo(float d) {
        distance = std::clamp(d, minDistance, maxDistance);
        if (rig) {
            pitch = ts2::camera::pitchAt(*rig, distance, pitchBlend) * kPi / 180;
        }
    }

    std::array<float, 2> turnSeen{0, 0};
    // Two moves can come before the pointer is put back to `from`, and putting it back is no move.
    std::array<float, 2> turnMoved(float x, float y, const std::array<float, 2>& from) {
        const std::array<float, 2> now{x, y};
        const std::array<float, 2> moved = now == from ? std::array<float, 2>{} : std::array<float, 2>{x - turnSeen[0], y - turnSeen[1]};
        turnSeen = now;
        return moved;
    }

    // Not in the original game, an option. A turn into a hill does nothing.
    void turnWithMouse(float dx, float dy) {
        const float turn = dx / gamePixel * 0.003f, from = yawGoal;
        const auto blocked = [&] { return goal && tooNearGround && tooNearGround(*this, *goal, 0); };
        const bool wasBlocked = blocked();
        yawGoal = wrapAngle(yawGoal + turn);
        if (!wasBlocked && blocked()) {
            yawGoal = from;
        } else {
            yaw = wrapAngle(yaw + turn);
            yawBeforePrevious = wrapAngle(yawBeforePrevious + turn);
            if (previous) {
                previous->yaw = wrapAngle(previous->yaw + turn);
            }
        }
        const float blend = std::clamp(pitchBlend - dy / gamePixel * 0.005f, 0.0f, 1.0f), tilt = pitch;
        pitchBlendGoal = std::clamp(pitchBlendGoal + blend - pitchBlend, 0.0f, 1.0f);
        pitchBlend = blend;
        zoomTo(distance);
        if (previous) {
            previous->pitch += pitch - tilt;
        }
    }

    ts2::render::Camera camera() const {
        ts2::render::Camera c;
        Vec3 at = target;
        float turn = yaw + yawOffset, tilt = pitch, away = distance;
        if (previous && between < 1) {
            const auto& p = *previous;
            const float t = between;
            for (std::size_t k = 0; k < 3; ++k) {
                at[k] = p.target[k] + (at[k] - p.target[k]) * t;
            }
            const float last = std::remainder(yaw - p.yaw, 2 * kPi), before = std::remainder(yawBeforePrevious - p.yaw, 2 * kPi);
            turn = p.yaw + yawOffset + before / 2 + (last - before) / 2 * t;
            tilt = p.pitch + (tilt - p.pitch) * t;
            away = p.distance + (away - p.distance) * t;
        }
        c.target = {at[0], at[1], at[2] + pivotHeight};
        c.farPlane = std::max(minFar, away * 3);
        if (rig && !rig->levels.empty()) {
            const auto& level = rig->levels.front();
            c.fovX = ts2::camera::fovAt(*rig, away) * kPi / 180;
            // The near clip shrinks with the zoom (1 m far out, 0.1 m closest in LiveCamera.txt).
            c.nearPlane = ts2::camera::nearClipAt(*rig, away);
            c.farPlane = level.farClip;
        }
        c.eye = {c.target[0] + away * std::cos(tilt) * std::cos(turn), c.target[1] + away * std::cos(tilt) * std::sin(turn),
                 c.target[2] + away * std::sin(tilt)};
        return c;
    }

    // The way the camera looks, along the ground.
    std::array<float, 2> facing() const { return {-std::cos(yaw), -std::sin(yaw)}; }

    // Moves the target along the ground: `right` and `forward` as seen on screen.
    void pan(float right, float forward) {
        const float c = std::cos(yaw), s = std::sin(yaw);
        Vec3& moved = goal ? *goal : target;
        moved[0] += -s * right - c * forward;
        moved[1] += c * right - s * forward;
    }

    // Sets the scroll speed for a screen offset of `dx`, `dy` pixels (y down) on a `width` x
    // `height` view: that offset in ground units at the target's distance. A drag passes a
    // quarter of the mouse's offset from where it started.
    void scrollBy(float dx, float dy, int width, int height) {
        const auto c = camera();
        const float aspect = static_cast<float>(width) / static_cast<float>(std::max(height, 1));
        const float fovY = c.fovX > 0 ? 2 * std::atan(std::tan(c.fovX / 2) / aspect) : c.fovY;
        const float perPixel = 2 * distance * std::tan(fovY / 2) / static_cast<float>(std::max(height, 1));
        const float right = dx * perPixel, forward = -dy * perPixel;
        const float co = std::cos(yaw), si = std::sin(yaw);
        dragSpeed = {-si * right - co * forward, co * right - si * forward};
        subject = nullptr;
    }

    // Where the scroll takes the goal.
    Vec3 scrolledGoal() const {
        return {target[0] + dragSpeed[0] * zoomPeriod, target[1] + dragSpeed[1] * zoomPeriod, goal ? (*goal)[2] : target[2]};
    }

    // Ends any tracking and eases the target to `point`, kept where the camera may go.
    void centreOn(const Vec3& point) {
        subject = nullptr;
        Vec3& moved = goal ? *goal : target;
        moved = point;
        if (goal && limitGoal) {
            limitGoal(*goal);
        }
    }

    // Sets the zoom goal one of the rig's levels nearer (`in`) or farther, as the game's zoom keys
    // do: from the level the goal is at, and no further than the first and last levels.
    void stepZoom(bool in) {
        if (!rig || rig->levels.empty()) {
            return;
        }
        const bool wasFree = freeZoom;
        freeZoom = false;
        if (in && wasFree) {
            return;
        }
        const int last = static_cast<int>(rig->levels.size()) - 1;
        const int level = std::clamp(ts2::camera::zoomLevelAt(*rig, distanceGoal) + (in ? 1 : -1), 0, last);
        distanceGoal = std::clamp(rig->levels[static_cast<std::size_t>(level)].distance, minDistance, maxDistance);
    }

    // The nearest view at 45 degrees to the lot's grid, `quarters` turns on.
    void turn(int quarters) {
        yawGoal = std::round((yawGoal + kPi / 4) / (kPi / 2)) * (kPi / 2) - kPi / 4 + static_cast<float>(quarters) * kPi / 2;
    }
};

// Where a point of the world shows on a `width` x `height` view, in pixels. A point behind the
// camera gives (-1, -1).
inline std::array<float, 2> screenPoint(const ts2::render::Camera& c, int width, int height, const Vec3& p) {
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const float tx = c.fovX > 0 ? std::tan(c.fovX / 2) : std::tan(c.fovY / 2) * aspect;
    const float ty = tx / aspect;
    const Vec3 f = ts2::render::normalize(ts2::render::sub(c.target, c.eye));
    const Vec3 s = ts2::render::normalize(ts2::render::cross(f, {0, 0, 1}));
    const Vec3 u = ts2::render::cross(s, f);
    const Vec3 d = ts2::render::sub(p, c.eye);
    const float depth = ts2::render::dot(d, f);
    if (depth <= 1e-6f) {
        return {-1, -1};
    }
    const float nx = ts2::render::dot(d, s) / depth / tx, ny = ts2::render::dot(d, u) / depth / ty;
    return {(nx + 1) / 2 * static_cast<float>(width), (1 - ny) / 2 * static_cast<float>(height)};
}

// One step of the camera's tracking, as the game's lot camera tracks a Sim: once the subject's
// floor point (its root_trans less the pivot height) shows more than 30 pixels from the target's
// goal on screen, the goal moves under it.
inline void followSubject(Orbit& orbit, int width, int height) {
    constexpr float kDeadZone = 30;
    const auto at = orbit.subject();
    if (!at || !orbit.goal || width <= 0 || height <= 0) {
        return;
    }
    const Vec3 floor = {(*at)[0], (*at)[1], (*at)[2] - orbit.pivotHeight};
    const auto camera = orbit.camera();
    const auto goal = screenPoint(camera, width, height, *orbit.goal);
    const auto subject = screenPoint(camera, width, height, floor);
    if (orbit.smoothFollow || std::hypot(subject[0] - goal[0], subject[1] - goal[1]) > kDeadZone * orbit.gamePixel) {
        (*orbit.goal)[0] = floor[0];
        (*orbit.goal)[1] = floor[1];
        if (orbit.limitGoal) {
            orbit.limitGoal(*orbit.goal);
        }
    }
}

// The closest the camera may zoom where it is heading: the closest zoom level that is not too near the
// ground. Without a hill rule it is the camera's least distance.
inline float closestZoom(const Orbit& orbit) {
    if (!orbit.tooNearGround || !orbit.goal || !orbit.rig || orbit.rig->levels.empty()) {
        return orbit.minDistance;
    }
    const auto& levels = orbit.rig->levels;
    std::size_t level = levels.size() - 1;
    // BUGFIX: where every level is too near, the original reads in front of its list of levels. Here it
    // is the farthest.
    while (level > 0 && orbit.tooNearGround(orbit, *orbit.goal, level)) {
        --level;
    }
    return std::clamp(levels[level].distance, orbit.minDistance, orbit.maxDistance);
}

// `held` is -1 (in) to 1 (out), 1 being full speed.
inline void zoomByHeld(Orbit& orbit, float held) {
    const float z = orbit.distanceGoal;
    orbit.distanceGoal = std::clamp(z + held * orbit.puckZoomShare * (z + 10), closestZoom(orbit), orbit.maxDistance);
    orbit.freeZoom = true;
}

struct ScrollKey {
    ts2::platform::Key key;
    std::size_t axis;
    float way;
    bool arrow;
};
inline constexpr std::array<ScrollKey, 8> kScrollKeys{{{ts2::platform::Key::D, 0, 1, false},
                                                       {ts2::platform::Key::Right, 0, 1, true},
                                                       {ts2::platform::Key::A, 0, -1, false},
                                                       {ts2::platform::Key::Left, 0, -1, true},
                                                       {ts2::platform::Key::S, 1, 1, false},
                                                       {ts2::platform::Key::Down, 1, 1, true},
                                                       {ts2::platform::Key::W, 1, -1, false},
                                                       {ts2::platform::Key::Up, 1, -1, true}}};

// How fast a scroll key pressed with these modifiers scrolls: 1, or 2 for an arrow with Shift. 0 when
// the game binds nothing to the two together.
inline float scrollSpeed(const ScrollKey& key, bool shift, bool ctrl, bool alt) {
    if (ctrl || alt) {
        return 0;
    }
    return !shift ? 1.0f : key.arrow ? 2.0f : 0.0f;
}

inline void startScroll(Orbit& orbit, const ScrollKey& key, bool shift, bool ctrl, bool alt) {
    if (const float speed = scrollSpeed(key, shift, ctrl, alt); speed != 0) {
        orbit.keyGoal[key.axis] = key.way * speed;
    }
}

// A held scroll key's repeat takes the speed for the modifiers held by then, as the game does.
inline void repeatScroll(Orbit& orbit, const ts2::platform::Event& e) {
    for (std::size_t i = 0; i < kScrollKeys.size(); ++i) {
        if (kScrollKeys[i].key == e.scancode && orbit.scrollKeysHeld[i]) {
            startScroll(orbit, kScrollKeys[i], e.shift, e.ctrl, e.alt);
        }
    }
}

// Turns, pans and zooms the camera for a mouse event: middle-drag turns, right-drag pans (a camera
// with a goal scrolls by its drag speed instead), the wheel zooms. Returns whether the event was used.
inline bool orbitEvent(Orbit& orbit, const ts2::platform::Event& e) {
    using ts2::platform::Event;
    using ts2::platform::MouseButton;
    if (e.type == Event::Type::MouseMotion) {
        if (e.held(MouseButton::Middle) && orbit.goal) {
            return true;  // the drag's movement is added to turnMove by whoever holds the pointer
        }
        if (e.held(MouseButton::Middle)) {
            orbit.yaw -= e.xrel * 0.005f;
            orbit.yawGoal = orbit.yaw;
            if (!orbit.rig) {
                orbit.pitch = std::clamp(orbit.pitch + e.yrel * 0.005f, 0.05f, 1.55f);
            }
            return true;
        }
        if (e.held(MouseButton::Right) && !orbit.goal) {
            // Drag the ground along, scaled to how far away the camera is.
            const float s = orbit.distance * 0.0015f;
            orbit.pan(-e.xrel * s, e.yrel * s);
            return true;
        }
    } else if (e.type == Event::Type::MouseWheel && orbit.goal) {
        // As the game's lot camera: each notch moves the zoom goal by a share of the distance plus
        // 10 (0.02 times the camera file's wheel scaling), within the zoom levels.
        const float z = orbit.distanceGoal;
        orbit.distanceGoal = std::clamp(z - (z + 10) * e.wheel * orbit.wheelScale * 0.02f, closestZoom(orbit), orbit.maxDistance);
        orbit.freeZoom = true;
        return true;
    } else if (e.type == Event::Type::MouseWheel) {
        orbit.zoomTo(orbit.distance * std::pow(0.9f, e.wheel));
        return true;
    }
    return false;
}

// One step of a camera with a goal, `ms` milliseconds long, as the game's lot camera steps: the
// keys, the drag's turn, then everything easing toward its goal.
inline void orbitGameStep(Orbit& orbit, float ms, int width, int height) {
    using ts2::platform::Key;
    using ts2::platform::keyHeld;
    // As the game's keys: along each axis the last key pressed wins, and letting go of any key stops
    // that axis, even with the opposite key still held.
    const bool keysWork = orbit.keysOn && !orbit.keysTaken && !orbit.cameraHeld;
    for (std::size_t i = 0; i < kScrollKeys.size(); ++i) {
        const ScrollKey& k = kScrollKeys[i];
        const bool held = keysWork && keyHeld(k.key);
        if (held == orbit.scrollKeysHeld[i]) {
            continue;
        }
        orbit.scrollKeysHeld[i] = held;
        if (held) {
            startScroll(orbit, k, keyHeld(Key::Shift), ts2::platform::ctrlHeld(), ts2::platform::altHeld());
        } else {
            orbit.keyGoal[k.axis] = 0;
        }
    }
    const auto scrollGoal = [&](std::size_t k) {
        const float most = std::max(1.0f, std::abs(orbit.keyGoal[k]));
        return keysWork ? std::clamp(orbit.keyGoal[k] + orbit.padScroll[k], -most, most) : orbit.keyGoal[k];
    };
    easeToward(orbit.keyOffset, {scrollGoal(0) * orbit.keySpeed, scrollGoal(1) * orbit.keySpeed, 0}, ms, orbit.keyPeriod, orbit.keyMinChange);
    if (orbit.keyOffset[0] != 0 || orbit.keyOffset[1] != 0) {
        orbit.scrollBy(orbit.keyOffset[0] * orbit.gamePixel, orbit.keyOffset[1] * orbit.gamePixel, width, height);
        orbit.keyScrolling = true;
    } else if (orbit.keyScrolling) {
        orbit.dragSpeed = {0, 0};
        orbit.keyScrolling = false;
    }
    int zoom = orbit.puckZoom;
    if (keysWork) {
        zoom += orbit.zoomKey + (orbit.levelKeys ? 0 : int{keyHeld(Key::X)} - int{keyHeld(Key::Z)});
    }
    if (const float held = static_cast<float>(std::clamp(zoom, -1, 1)) + (keysWork ? orbit.padZoom : 0.0f); held != 0) {
        zoomByHeld(orbit, held);
    }
    if (orbit.levelKeys) {
        const int keys = keysWork ? orbit.turnKey : 0;
        const int turn = std::clamp(keys + orbit.puckTurn, -1, 1);
        easeToward(orbit.turnKeyOffset, static_cast<float>(turn) * orbit.turnKeySpeed, ms, orbit.turnKeyPeriod, orbit.turnKeyMinChange);
        // The turn goes in whole pixels, the offset's fraction dropped.
        if (const float pixels = std::trunc(orbit.turnKeyOffset); pixels != 0) {
            orbit.yawGoal = wrapAngle(orbit.yaw + std::clamp(pixels * 0.003f, -3.0f, 3.0f));
        }
    }
    for (std::size_t k = 0; k < 2; ++k) {
        const float taken = std::min(std::abs(orbit.turnLeft[k]), orbit.turnRate[k]);
        const float signedTaken = orbit.turnLeft[k] < 0 ? -taken : taken;
        orbit.turnLeft[k] -= signedTaken;
        orbit.turnGathered[k] += signedTaken;
    }
    if (orbit.turnSkipStep) {
        orbit.turnSkipStep = false;
    } else if (orbit.turnGathered[0] != 0 || orbit.turnGathered[1] != 0) {
        // As the game's lot camera: the larger of the two moves wins, 0.003 radians of turn (at most
        // 3) and 0.005 of the pitch range a pixel.
        float dx = orbit.turnGathered[0], dy = orbit.turnGathered[1];
        orbit.turnGathered = {0, 0};
        orbit.turnSkipStep = true;
        if (dx != 0 && dy != 0) {
            const float ratio = std::abs(dx / dy);
            if (ratio > 1) {
                dy = 0;
            } else if (ratio < 1) {
                dx = 0;
            }
        }
        if (dx != 0) {
            // Our yaw (where the eye stands) turns the other way to the game's camera angle.
            orbit.yawGoal = wrapAngle(orbit.yaw + std::clamp(dx * 0.003f, -3.0f, 3.0f));
        }
        if (dy != 0) {
            orbit.pitchBlendGoal = std::clamp(orbit.pitchBlend - dy * 0.005f, 0.0f, 1.0f);
        }
    }
    const auto lens = orbit.camera();
    if (EdgeScroll::Way ahead; orbit.edgeScroll.step(orbit.distance, lens.fovX > 0 ? lens.fovX : lens.fovY, ahead)) {
        (*orbit.goal)[0] = orbit.target[0];
        (*orbit.goal)[1] = orbit.target[1];
        orbit.pan(ahead[0], ahead[1]);
        if (orbit.limitGoal) {
            orbit.limitGoal(*orbit.goal);
        }
        orbit.subject = nullptr;
    }
    if (std::hypot(orbit.dragSpeed[0], orbit.dragSpeed[1]) > 0.001f) {
        Vec3 goal = orbit.scrolledGoal();
        if (orbit.tooNearGround) {
            // A scroll that would bring the camera too near a hill is cut back a fifth at a time.
            // After five tries the camera stays where it is.
            const float back = orbit.zoomPeriod / 5;
            for (int tries = 0; tries < 5 && orbit.tooNearGround(orbit, goal, 0); ++tries) {
                goal[0] -= orbit.dragSpeed[0] * back;
                goal[1] -= orbit.dragSpeed[1] * back;
            }
        }
        (*orbit.goal)[0] = goal[0];
        (*orbit.goal)[1] = goal[1];
        if (orbit.limitGoal) {
            orbit.limitGoal(*orbit.goal);
        }
    }
    // The limit is not kept in the goal, so a zoom level comes back once the camera has left the hill.
    const float distanceGoal = std::max(orbit.distanceGoal, closestZoom(orbit));
    if (orbit.yaw != orbit.yawGoal && orbit.tooNearGround && orbit.tooNearGround(orbit, *orbit.goal, 0)) {
        orbit.yawGoal = orbit.yaw;  // a turn into a hill stops
    }
    easeAngleToward(orbit.yaw, orbit.yawGoal, ms, orbit.yawPeriod, orbit.minChange);
    easeToward(orbit.pitchBlend, orbit.pitchBlendGoal, ms, 7, orbit.minChange);
    float distance = orbit.distance;
    easeToward(distance, distanceGoal, ms, orbit.zoomPeriod, orbit.minChange);
    orbit.zoomTo(distance);
    if (orbit.subject) {
        followSubject(orbit, width, height);
    }
    // Smooth follow eases with no least step. The least step (2 cm in live mode) is more than a
    // walking Sim moves in a step, so the camera would catch up in jumps and buzz.
    easeToward(orbit.target, *orbit.goal, ms, 7, orbit.subject && orbit.smoothFollow ? 0.0f : orbit.minChange);
}

// Takes this frame's mouse turn, to be spread over the camera steps of `stepSeconds` each at the
// speed it arrived at. Once the mouse stops, what the skipped step held is lost, as the game sees no
// later move to carry it. What is left goes on top of the goal, as a new goal set from where the
// camera is now would cut short the turn still easing there.
inline void takeMouseTurn(Orbit& orbit, float frameTime, float stepSeconds) {
    // Movement too small for one of the game's pixels waits for more, so a slow drag loses nothing.
    const std::array<float, 2> move{std::round(orbit.turnMove[0] / orbit.gamePixel), std::round(orbit.turnMove[1] / orbit.gamePixel)};
    orbit.turnMove[0] -= move[0] * orbit.gamePixel;
    orbit.turnMove[1] -= move[1] * orbit.gamePixel;
    const float share = std::min(1.0f, stepSeconds / std::max(frameTime, stepSeconds));
    for (std::size_t k = 0; k < 2; ++k) {
        if (move[k] != 0) {
            continue;
        }
        orbit.turnGathered[k] = 0;
        if (k == 0) {
            orbit.yawGoal = wrapAngle(orbit.yawGoal + std::clamp(orbit.turnLeft[0] * 0.003f, -3.0f, 3.0f));
        } else {
            orbit.pitchBlendGoal = std::clamp(orbit.pitchBlendGoal - orbit.turnLeft[1] * 0.005f, 0.0f, 1.0f);
        }
        orbit.turnLeft[k] = 0;
    }
    for (std::size_t k = 0; k < 2; ++k) {
        orbit.turnLeft[k] += move[k];
        orbit.turnRate[k] = std::abs(move[k]) * share;
    }
}

// Moves the camera by the keys held for `dt` seconds (WASD or arrows pan, Z/X or +/- zoom) and
// eases quarter turns along. A camera with a goal moves as the game's lot camera does, in steps
// 120 times a second on a `width` x `height` view, `beforeStep` running before each.
inline void orbitStep(Orbit& orbit, float dt, int width = 0, int height = 0, const std::function<void()>& beforeStep = {}) {
    if (orbit.goal) {
        constexpr float kStep = 1.0f / 120;
        const float frameTime = orbit.frameTimes.average(dt);
        takeMouseTurn(orbit, frameTime, kStep);
        orbit.stepTime += frameTime;
        while (orbit.stepTime >= kStep) {
            orbit.stepTime -= kStep;
            if (beforeStep) {
                beforeStep();
            }
            orbit.yawBeforePrevious = orbit.previous ? orbit.previous->yaw : orbit.yaw;
            orbit.previous = Orbit::Pose{orbit.target, orbit.yaw, orbit.pitch, orbit.distance};
            // The game eases by whole milliseconds. The rest carries to the next step.
            orbit.easeCarry += 1000.0 / 120;
            const auto ms = static_cast<float>(std::floor(orbit.easeCarry));
            orbit.easeCarry -= ms;
            orbitGameStep(orbit, ms, width, height);
        }
        orbit.between = orbit.stepTime / kStep;
        return;
    }
    using ts2::platform::Key;
    const auto keyHeld = [&](Key k) { return !orbit.keysTaken && ts2::platform::keyHeld(k); };
    const float step = orbit.distance * 0.8f * dt;
    const int right = (keyHeld(Key::D) || keyHeld(Key::Right)) - (keyHeld(Key::A) || keyHeld(Key::Left));
    const int up = (keyHeld(Key::W) || keyHeld(Key::Up)) - (keyHeld(Key::S) || keyHeld(Key::Down));
    orbit.pan(static_cast<float>(right) * step, static_cast<float>(up) * step);
    const int zoom = (keyHeld(Key::X) || keyHeld(Key::Minus) || keyHeld(Key::PadMinus)) -
                     (keyHeld(Key::Z) || keyHeld(Key::Equals) || keyHeld(Key::PadPlus));
    if (zoom != 0) {
        orbit.zoomTo(orbit.distance * std::exp(static_cast<float>(zoom) * 1.5f * dt));
    }
    orbit.yaw += (orbit.yawGoal - orbit.yaw) * (1 - std::exp(-12 * dt));
}

// Applies one step of the neighborhood camera's drift: the sway folded into the yaw when a new
// drift begins, the new sway, and the new goal kept where the camera may go.
inline void applyDrift(Orbit& orbit, const ts2::scene::HoodDrift::Step& step) {
    if (step.foldSway) {
        orbit.yaw = wrapAngle(orbit.yaw + orbit.yawOffset);
        orbit.yawBeforePrevious = wrapAngle(orbit.yawBeforePrevious + orbit.yawOffset);
        if (orbit.previous) {
            orbit.previous->yaw = wrapAngle(orbit.previous->yaw + orbit.yawOffset);
        }
        orbit.yawGoal = wrapAngle(orbit.yawGoal + orbit.yawOffset);
        orbit.yawOffset = 0;
    }
    if (step.sway) {
        orbit.yawOffset = *step.sway;
    }
    if (step.goal && orbit.goal) {
        Vec3 goal{(*step.goal)[0], (*step.goal)[1], (*step.goal)[2]};
        if (orbit.limitGoal) {
            orbit.limitGoal(goal);
        }
        *orbit.goal = goal;
    }
}

// The game's neighborhood camera, easing as the lot camera does with its own file's settings and
// keeping its target inside the file's margins. It starts where the neighborhood was saved (or
// over its middle at the rig's default zoom). `user` is the save folder, whose camera files count too.
void neighborhoodCamera(Orbit& orbit, const std::filesystem::path& install, const ts2::scene::NeighborhoodSceneStats& stats,
                        const std::filesystem::path& user = {});

} // namespace app
