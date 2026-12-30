#pragma once

#include "scene/portrait.hpp"
#include "scene/rig.hpp"
#include "scene/scene.hpp"

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ts2::scene {

// The pie menu head's turn in radians, positive to the view's right and up.
struct PieHeadTurn {
    float across = 0, up = 0;
    float eyesAcross = 0, eyesUp = 0;
    bool started = false;
    bool away = false;
    bool returning = false;
    std::optional<double> easedMs;
};

// `mouse` is how far the mouse is from the view's centre, right and up, in the view's shorter sides.
// The head follows it at once, up to 45 degrees across and 27 up or down. With none it eases to look
// ahead, and eases back to the mouse when that returns.
void turnPieHead(PieHeadTurn& turn, std::optional<std::array<float, 2>> mouse, double nowMs);

// Without "_anim", by life stage (person data 0x3A) and species (person data 0xBA).
std::string pieHeadPose(int lifeStage, int species);

// Without "_anim", by life stage and state flags (person data 0x54).
std::span<const std::string_view> pieHeadFaces(int lifeStage, int stateFlags);

struct PieHeadKind {
    bool pet = false;
    float lean = 0;  // radians about the neck's up axis
};

struct PieHeadView {
    PieHeadTurn turn;
    ViewHair hair;
    std::shared_ptr<const RigAnimation> face;
    double faceStart = 0;  // seconds, on the hair's clock
    // The pose as last drawn. What a face doesn't move stays as it was.
    std::vector<HeldJoint> held;
    std::array<float, 3> head{};                // in the stand pose
    std::array<float, 4> headTurn{0, 0, 0, 1};  // in the stand pose
    std::unordered_map<std::size_t, std::vector<float>> morphs;  // by instance
};

// Objects held here show on the menu's head. Mesh glasses are part of the face.
bool wornOnHead(const Rig& rig, int node);

// True also when there is no face.
bool pieFaceDone(const PieHeadView& view);

// The first shot puts the Sim in `pose`. What the actor holds goes to its node. False when the actor has
// no rig, no head joint or nothing skinned.
[[nodiscard]] bool pieHeadShot(const Scene& scene, const Actor& actor, const RigAnimation* pose, unsigned width, unsigned height,
                               const PieHeadKind& kind, PieHeadView& view, PortraitShot& out);

} // namespace ts2::scene
