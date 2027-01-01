#pragma once

#include "scene/scene.hpp"

#include <array>
#include <optional>
#include <vector>

namespace ts2::scene {

struct Rig;
struct Reach;

// The head's look-at chain (head -> head_grip), as the game's look-at IK strategy solves it.
// head_grip is the eye point, offset from the head along the head's own Y. A pet's head looks along
// its own Y instead of Z, and its eye is offset along Z.
struct HeadChain {
    int head = -1, grip = -1;
    bool pet = false;
};
// The rig's head chain, or one with -1s when the rig has no head with a head_grip under it.
HeadChain headChain(const Rig& rig);

constexpr std::array<float, 4> kSpineShares{0.2f, 0.08f, 0.05f, 0.1f};

// The joints a look including the spine turns: from spine0 up to the head's parent (the neck), for a
// pet neck0 and neck1. Each turns about its own Y, a pet's about its own Z. Empty when the rig has no
// such chain of at most four joints.
struct SpineChain {
    std::array<int, 4> joints{-1, -1, -1, -1};
    std::size_t count = 0;
};
SpineChain spineChain(const Rig& rig, const HeadChain& head);

// Turns the head so that a line from head_grip along the head's +Z passes through `target`, its +X
// square to the plane of the pole, the target and the head, and its +Y leaning toward the pole. For a
// pet the line runs along +Y and +Z leans toward the pole.
// `target` and `pole` are in the rig's space. Only the head's local turn changes. False (nothing
// changed) when the target is too close to the head or in line with the pole.
bool aimHead(const Rig& rig, const HeadChain& chain, const std::array<float, 3>& target, const std::array<float, 3>& pole,
             std::vector<Transform>& local, const std::vector<Transform>& world);

// aimHead at `reach`, with the head then `share` of the way from `own`, its clips' turn, to the aimed one.
// `added` goes on top of the aimed turn, null for none. False (nothing changed) also when the aimed turn
// isn't finite.
bool aimHeadPartly(const Rig& rig, const HeadChain& chain, const Reach& reach, const std::array<float, 4>& own, float share,
                   const std::array<float, 4>* added, std::vector<Transform>& local, const std::vector<Transform>& world);

// Of the rig as posed (`world`, one per node). Nullopt without a head chain with a neck above it.
std::optional<HeadPlace> headPlace(const Rig& rig, const HeadChain& chain, const std::vector<Transform>& world);

} // namespace ts2::scene
