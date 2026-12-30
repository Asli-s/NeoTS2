#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::sim {

// The Animate primitives' operands. Animate Sim (0x6A) plays on the Sim running it and waits:
//   bytes 0-1  animation: an entry of the animation list, or (flag 0x04) the parameter holding it
//   byte 2     flags: 0x01 flipped, 0x02 speed from temp 2, 0x04 entry from a parameter,
//              0x08 interruptible, 0x10 start at the clip's event numbered temp 0, 0x20 back to idle after,
//              0x40 no blend out, 0x80 no blend in
//   byte 3     speed, in 32nds (32 = as authored)
//   bytes 4-5  the tree run for the animation's events (0: none). Byte 7 says whose (0 private,
//              1 semi-global, 2 global)
//   byte 6     the animation list: the string table (0x81 adult animations, 0x86 objects...)
//   byte 8     more flags: 0x01 flip flag from temp 3, 0x02 sync to the last animation run,
//              0x04 turned by temp 4, 0x10 the controlling object's list,
//              0x20 not hurryable
//   byte 9, bytes 10-11  the object used for IK (owner, data)
//   byte 12    priority (0 low, 1 medium, 2 high, 3 highest, above 3 taken as 3)
//   byte 13    weight in the mix, in hundredths (outside 1 to 100: the whole weight)
// Animate Object (0x69), Animate Overlay (0x6B) and Animate Stop (0x6C) start or stop an animation
// and carry on at once.
struct AnimateOperands {
    std::uint16_t entry = 0;
    bool entryFromParam = false;
    bool flipped = false;
    bool flipFromTemp = false;  // byte 8 flag 0x01: flipped when temp 3 isn't 0 (instead of byte 2's flag)
    bool speedFromTemp = false;
    std::int8_t speed = 32;
    std::uint16_t eventTree = 0;
    std::uint8_t eventTreeScope = 0;
    std::uint8_t list = 0;
    std::uint8_t priority = 0;
    float weight = 1;
    // The clip's IK object: the value of byte 9 (owner) and bytes 10-11 (data), read when either isn't 0.
    std::uint8_t ikOwner = 0;
    std::uint16_t ikData = 0;
};
AnimateOperands animateOperands(std::span<const std::uint8_t> operands);

// A moment a clip marks: a SimAntics event ("event=N") with its number, a sound ("sound_name=...")
// with its name in `sound`, or an effect (see effectEvent).
struct AnimationEvent {
    float timeMs = 0;
    int id = 0;
    // The sound's name for a type 1014 mark; empty for a SimAntics event.
    std::string sound;
};

// An animation playing on an object, started by an Animate primitive.
// What a Sim's animation hangs from: the seat or holder the Sim was in when it started, and the
// name hash (hash::crc32 of the lowercase name) of that object's slot bone. A load hangs the clip
// from that bone again. Both 0 for an animation started outside any container.
struct AnimationAnchor {
    std::int32_t object = 0;
    std::uint32_t name = 0;
};

// The clip rate for a Hurry Speed (object data 0x55): above 0 that many percent faster, below 0 slower
// by the same share. None at 0.
std::optional<float> hurriedRate(std::int16_t hurrySpeed);

struct ClipPace {
    // 1 until hurried. 0 for a clip Hurry Speed never changes: not hurryable, a walk, a turn or a reach.
    float hurryRate = 0;
    std::optional<double> fromMs;
    // How much of each fade runs past the clip's ends: 0, 0.5 or 1.
    float fadesPast = 0;
};

double msToReach(double atMs, double lengthMs, float speed);

struct PlayingAnimation {
    std::string name;
    double startMs = 0;   // on the world's clock
    float speed = 1;      // 1: as authored
    float lengthMs = 0;   // at that speed, 0 when its length isn't known (it ends at once)
    bool flipped = false;
    bool loops = false;   // plays over and over (a walk) instead of holding its last pose
    std::int16_t plays = 1;  // -1 until stopped
    // An Animate Sim clip fades out over its last fadeOutMs, unless byte 2 flag 0x40 says to drop it
    // at its end. Then it is gone, and the joints it drove keep their last pose.
    bool blendsOut = true;
    // An Animate Sim clip fades in unless byte 2 flag 0x80 says not to.
    bool blendsIn = true;
    // A locomotion clip's base heading: its root and limb controls play turned to it (the heading
    // where a turn in place starts, the path's heading for a walk's clips). None for other clips.
    std::optional<float> baseHeading;
    // Radians the clip's root and limb targets are turned about the Sim (Animate Sim byte 8 flag 0x04).
    float turn = 0;
    // Weight in the mix once faded in, above 0 to 1. Alone on a joint even a light clip shows in full.
    float weight = 1;
    // Where the clip's IK object stands, for its limb targets on that object (a reach clip's: the
    // object grabbed, or where the held one goes): route coordinates, level and height above that
    // level's floor. None: such targets are in the Sim's own space.
    struct IkObject {
        float x = 0, y = 0;
        std::int16_t level = 1;
        float height = 0;
        // The Sim's heading as the clip started. The targets face that way turned by the clip's root
        // turn (header), whichever way the object faces: a half turn for a counter, none for the floor.
        float heading = 0;
        // Without its turn about the up axis.
        std::array<float, 4> tilt{0, 0, 0, 1};
    };
    std::optional<IkObject> ikObject;
    // The object Animate Sim names as the clip's IK object, whose bones its targets can name (a
    // hug's other Sim), 0 for none.
    std::int16_t ikTarget = 0;
    // The anchor a save gave it. A clip started since takes the Sim's container (see SimObject::anchor).
    std::optional<AnimationAnchor> savedAnchor;
    // The mixer layer it plays on: twice its priority (0 low .. 6 highest), between the overlays'
    // odd layers. Walks and turns play on 0.
    int layer = 0;
    std::uint8_t category = 1;  // see content::animationCategory
    // Where the primitive that started it is (so that it is that primitive that waits for it).
    std::size_t frame = 0;
    std::uint32_t group = 0;
    std::uint16_t tree = 0;
    std::uint16_t pc = 0;
    // Animate Sim's or Animate Object's event tree (0: none), from the code owner of the tree that
    // started it, with the stack object it had then, and how many of the clip's events it has been told.
    std::uint16_t eventTree = 0;
    std::uint32_t eventCodeOwner = 0;
    std::int16_t eventStackObject = 0;
    std::size_t eventsTold = 0;
    // A clip restored from a save: the world's time it was loaded at. The game doesn't tell its events
    // from before then again.
    std::optional<double> restoredAtMs;
    // An Animate Sim or Animate Object clip also tells its tree when it starts fading out
    // (kBlendingOutEvent), then kBlendedOutEvent and kEndEvent at its end, as an overlay does. Cars
    // drive on from their end event.
    bool tellsEnd = false;
    int endEventsTold = 0;  // 0 none, 1 the fade out, 2 all (a clip Animate Stop ends tells none)
    // An Animate Sim clip with no fade out tells no kBlendingOutEvent, only the two at its end.
    // Whether an Animate Object clip with none does the same is not known yet.
    bool skipsBlendingOut = false;
    // When the next Animate Sim started while this clip still played out its fade: its tree hears
    // kKilledEvent then, and its end events still at its own end.
    std::optional<double> replacedAtMs;
    bool replacedTold = false;

    // Set for an Animate Sim clip: it fades in over fadeInMs from its start and out over its last
    // fadeOutMs (see animateFades), on its own whatever plays after it. It holds its full weight
    // between.
    bool fades = false;
    float fadeInMs = 0, fadeOutMs = 0;
    bool interrupted = false;

    ClipPace pace;
    double clipStartMs() const { return pace.fromMs.value_or(startMs); }

    bool finished(double nowMs) const { return nowMs - startMs >= lengthMs; }
    // Whether it has begun fading out: Animate Sim lets the script go on from then.
    bool fadingOut(double nowMs) const { return nowMs - startMs >= lengthMs - fadeOutMs; }
};

// How long an Animate Sim clip playing `lengthMs` fades in and out: kAnimateFadeMs each (none where
// the operands turn it off), both shortened alike to fit a clip shorter than the two together. The
// game's blend time, the float nearest 700/3 ms, which Animate Object, Animate Stop and Reach/Put
// blend over too.
constexpr float kAnimateFadeMs = 233.333328f;
struct AnimateFades {
    float inMs = 0, outMs = 0;
};
AnimateFades animateFades(float lengthMs, bool fadesIn, bool fadesOut);

// An animation laid over a Sim or an object by Animate Overlay (0x6B), playing while scripts go on.
// Its event tree hears kBlendingOutEvent, then kBlendedOutEvent and kEndEvent, with the percent played.
// One Animate Stop ends hears kKilledEvent first, and param 4 is 1 from then on.
//   bytes 0-1  the entry of the animation list, or with byte 2 flag 0x04 the parameter holding it
//   byte 2     flags: 0x01 flipped, 0x02 speed from temp 2, 0x04 entry from a parameter, 0x10 start at
//              the clip's event numbered temp 0, 0x20 times to play from temp 1, 0x40 no blending out,
//              0x80 no blending in
//   byte 3     speed, in 32nds
//   bytes 4-5  the tree told of its events (0: none)
//   byte 6, 7-8  the object it plays on (owner, data), mostly "my object id" (a bed's own clip)
//   byte 9     the animation list (0x81 adult animations...)
//   byte 10    weight, in hundredths (outside 0-100: whole)
//   byte 11    priority 0-4 (low, medium, high, highest, under everything)
//   byte 12    flag 0x01 not hurryable
//   byte 15    flags: 0x01 flipped if temp 3 (in place of byte 2's flag), 0x04 on an object the list is
//              for the Sim in temp 5, 0x08 the IK object is the one temp 6 names, 0x10 start where
//              my last Animate Sim clip ends, 0x20 where that one began fading out (each when within
//              140 ms of now), 0x40 on an object the list is the running tree's, not the object's own
struct PlayingOverlay {
    std::string name;
    double startMs = 0;   // on the world's clock
    float lengthMs = 0;   // at its speed, all its plays
    float speed = 1;
    bool flipped = false;
    std::int16_t plays = 1;          // -1: until stopped (it never ends by itself)
    float weight = 1;
    std::uint8_t priority = 0;
    bool blendsIn = true, blendsOut = true;
    std::uint16_t eventTree = 0;
    std::uint32_t codeOwner = 0;     // whose code the event tree is looked up in
    // The event tree's stack object. The tree runs as the object playing the overlay, even when another
    // object's tree started it: a carried baby's put-down clip snaps the baby itself to the floor.
    std::int16_t stackObject = 0;
    bool blendingOut = false;        // kBlendingOutEvent told
    std::size_t eventsTold = 0;      // its clip's own SimAntics events told so far
    std::optional<double> restoredAtMs;  // see PlayingAnimation::restoredAtMs
    std::uint8_t category = 1;       // see content::animationCategory
    bool stopped = false;
    // Its share of its weight (0-1, by its fades) as Animate Stop ended it. It falls from there to none
    // over the stop's blend and doesn't go on fading in.
    std::optional<float> stoppedAt;
    struct Stopped {
        double clipMs = 0;      // as authored
        float lengthMs = 0;
        bool repeats = false;
        bool toldKilled = false, toldClipEnd = false;
    };
    std::optional<Stopped> stop;
    // How long it fades in at its start and out before its end, when not kOverlayBlendMs.
    std::optional<float> blendInMs, blendOutMs;
    std::int16_t ikTarget = 0;  // as PlayingAnimation::ikTarget
    // A Reach/Put grasp's: the reach's IK object, so the hand holds to where the object is or goes.
    std::optional<PlayingAnimation::IkObject> ikObject;
    std::optional<AnimationAnchor> savedAnchor;  // as PlayingAnimation::savedAnchor
    // Tells two overlays with the same clip and start apart while their events are told.
    std::uint32_t serial = 0;
    ClipPace pace;
    double clipStartMs() const { return pace.fromMs.value_or(startMs); }
};
constexpr std::int16_t kBlendingOutEvent = 9997, kBlendedOutEvent = 9998, kEndEvent = 9999, kKilledEvent = -1;
// How long an overlay fades in and out when its own fades aren't set (see PlayingOverlay::blendInMs).
constexpr float kOverlayBlendMs = kAnimateFadeMs;

void hurryClip(PlayingAnimation& clip, float rate, double nowMs);
void hurryClip(PlayingOverlay& clip, float rate, double nowMs);

// How long an animation lasts as authored, in milliseconds, by name (without "_anim"), nullopt when
// the animation isn't known. Supplied by whoever has the game's animation files.
using AnimationLengths = std::function<std::optional<float>(const std::string& name)>;
// Whether an animation, by name, is a carry pose by its clip (a target of type 2): what an entry
// without a kind is (see content::animationCategory).
using AnimationCarries = std::function<bool(const std::string& name)>;
// Whether an animation, by name, moves a skeleton by its clip (a target of type 1). A save gives
// such a clip the higher of its two kinds (see lot_save_scene.cpp).
using AnimationMovesSkeleton = std::function<bool(const std::string& name)>;
// How far an animation has turned its root about the up axis after some milliseconds as authored,
// in radians, nullopt when the animation isn't known.
using AnimationTurns = std::function<std::optional<float>(const std::string& name, float ms)>;

} // namespace ts2::sim
