#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

// A lot object's saved scene state (resource type 0xFA1C39F7, instance = object id): its class
// chain (cPerson -> cLocomotable -> cAnimatable -> cObject, or a shorter one) with the meshes,
// joints and blends of cObject, then the animations cAnimatable was playing when the lot was saved.
namespace ts2::cobject {

// The class tag a Sim's record starts with. The game reads a record only through the reader of the
// object's own outermost class, and each class's reader stops at a record that starts with another.
constexpr std::uint32_t kPersonTag = 0xFA34F3EB;

// A Sim's look at something. Speeds are in radians a second and times in milliseconds.
struct SavedLook {
    std::uint32_t point = 0;  // slot number, with the kind of point (see sim::LookTarget) from bit 12
    bool checksRoom = true;
    float towards = 0, away = 0;
    std::int32_t state = 0;           // 9900 to 9906 (see sim::LookState)
    std::int32_t holdLeftMs = 0;
    bool noEarlyExit = false;
    std::array<float, 3> angles{};
    float leftMs = 0;                 // until the head is back
    struct Fade {
        float from = 0, to = 0, begin = 0, length = 0;
    };
    std::optional<Fade> fade;
    static constexpr std::int32_t kUntilStopped = 0x7FFFFF00;
};

// One animation an object was playing.
struct SavedAnimation {
    enum class Kind : std::uint32_t { Clip = 1, Attached = 2 };
    Kind kind = Kind::Clip;
    std::string name;
    std::string type;                   // "ovl", "ovm", "ovh", "ovu", "osl" (overlays), "sim", "lat"...
    std::optional<std::int32_t> category;  // its kind, as its list entry gives it (see content::animationCategory)
    std::int16_t eventObject = 0;       // the event tree's stack object
    std::uint16_t eventTree = 0;
    std::uint32_t eventObjectGuid = 0;  // the type whose code holds the event tree
    float rate = 1;                     // hurried or not (negative: backwards)
    float hurryRate = 1;                // 0 for a clip Hurry Speed never changes
    std::int32_t state = 0;             // 1 playing
    std::int32_t layer = 0;
    std::int32_t plays = 1;             // -1: until stopped
    float weight = 1;
    std::optional<float> lengthMs;      // from its start to its blend curve's end, none without a curve
    float fadeInMs = 0, fadeOutMs = 0;  // its blend curve's rise at the start and fall at the end
    float fadesPast = 0;                // how much of each fade runs past the clip's ends: 0, 0.5 or 1
    std::optional<float> atMs;          // in the clip's own milliseconds
    bool flipped = false;               // played mirrored
    float turn = 0;                     // radians, about the one playing it
    std::int32_t startedMsAgo = 0;      // when the lot was saved (game ticks are milliseconds)
    std::int16_t ikObject = 0;          // the object its IK reaches for (Animate Overlay's temp 6), 0 for none
    // The seat or holder the Sim was in when it started, and the hash of the slot bone it hangs
    // from (see AnimationAnchor). Both 0 for none.
    std::int32_t anchorObject = 0;
    std::uint32_t anchorName = 0;
    std::optional<SavedLook> look;
};

// A joint of the object's model as it was posed: its place relative to its parent, which replaces
// the model's own (a dining chair pushed under a table keeps its slid seat this way).
struct SavedJoint {
    std::string name;
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{0, 0, 0, 1};  // x, y, z, w
};

// A morph of the object's model and the weight it had (a wilted flower, an eaten cake slice).
struct SavedBlend {
    std::string group, name;  // as the model's meshes name it, both empty for "no morph"
    float weight = 0;
};

// A walk set pushed onto the Sim (the walk's half or the run's): its clips by name, without "_anim",
// and each one's speed. kWalkSetStays in its id marks a set a reset leaves on while the Sim is in a
// container.
struct SavedWalkSet {
    std::uint32_t id = 0;
    std::vector<std::pair<std::string, float>> clips;
};
inline constexpr std::uint32_t kWalkSetStays = 0x80000000;

// A Sim's walk list: its pushed sets, a walk's and a run's in turn, and the entry in use, where 0 and
// 1 are the Sim's own walk and run.
struct SavedWalks {
    std::uint32_t entry = 0;
    std::vector<SavedWalkSet> sets;
};

// When a Sim's last clip or walk ended and began fading out, kNoTick once another has started, and the foot
// it left forward.
struct SavedLastClip {
    static constexpr std::int32_t kNoTick = 0x7FFFFF00;
    std::int32_t endTick = kNoTick;
    std::int32_t fadeOutTick = kNoTick;
    float foot = 0.5f;
};

struct SavedObject {
    std::vector<std::string> classes;   // outermost first
    std::uint32_t outerTag = 0;         // the outermost class's tag
    std::vector<SavedJoint> joints;     // left out of records older than version 0xF, whose layout isn't known
    std::vector<SavedBlend> blends;     // none before version 0x10
    // Where the object stood as the lot was saved, in the lot's frame (x along saved location[1]) or
    // relative to the object holding it. Empty before version 0xF or when not a number.
    std::optional<std::array<float, 3>> position;
    std::vector<SavedAnimation> animations;
    std::optional<SavedWalks> walks;  // for a Sim
    std::optional<SavedLastClip> lastClip;  // none before version 0xD
};

// Throws std::runtime_error on data it cannot read.
SavedObject parse(std::span<const std::uint8_t> data);

} // namespace ts2::cobject
