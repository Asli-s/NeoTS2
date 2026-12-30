#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

class WalkPath;

// A walk is a start clip, a walk loop and a stop clip laid along the path by distance, each mixing a
// short and a long clip to fit its distance. Clip time follows distance walked, so feet never slide.
// Speed runs: the start clip's own, a ramp to the walk's speed, a hold, a ramp down, the stop clip's.
// Distances are in tiles, times in milliseconds.

// What the planner reads from a locomotion clip's header.
struct LocoClip {
    std::string name;
    float lengthMs = 0;
    float travel = 0;     // how far the clip carries the Sim over its length
    float loopPhase = 0;  // the foot forward as the clip ends, as the walk loop's phase there (0-1)
    float match = 0;      // the value the planner matches start, stop and loop clips by (meaning not known yet)
    float speed = 0;      // tiles per millisecond the clip is made for
    float rootTurn = 0;   // radians
    std::uint16_t category = 0;  // see anim::Animation::category
};

// A walk part's two clips: the short one and the long one it is mixed with (none: the short one alone).
struct LocoPair {
    LocoClip clip;
    std::optional<LocoClip> alt;
    bool mirrored = false;
};

// One style of the walk loop (the plain walk, a second plain walk, a happy walk...) and its share.
struct LoopStyle {
    LocoPair clips;
    float share = 1;
    std::optional<LocoClip> overlay;
    std::optional<LocoPair> curve;
};

// A style's posture, added to the start and stop clips by its share. The walk loop has none.
struct StyleOverlay {
    LocoClip clip;
    float share = 1;
};

// Where the walk loop is in its cycle at a stair, and the speed there in tiles per millisecond.
struct WalkThrough {
    float phase = 0;
    float speed = 0;
};

float footOf(const LocoClip& clip, bool mirrored);

struct WalkPlanInput {
    float length = 0;  // along the path
    // From a stair or into one. Such an end has no start or stop clip.
    std::optional<WalkThrough> goesOn, goesInto;
    // The start, and the stop for the foot the start leaves forward (see turnClipsForFoot) and for
    // the other: a walk loop of an odd number of half cycles ends on the other foot.
    std::optional<LocoPair> start, stop, stopOtherFoot;
    // The walk loop's styles. Their clips are mixed by share into one loop, whose travels and match
    // values are the styles' added up by share. Shares are scaled to add up to 1. When none has a
    // share, the first style plays alone.
    std::vector<LoopStyle> loops;
    float speed = 0;  // the walk's speed, tiles per millisecond (see walkSpeed)
    // The plain walk loop's fastest clip's speed, and the fastest start or stop clip's that doesn't turn.
    float topLoopSpeed = 0;
    float topStraightSpeed = 0;
    // The Sim's size against its skeleton's own (teens 0.94). The walk loop's travels are shortened
    // by it, as the game plans. The start's and stop's travels, the match values and speeds are not.
    float scale = 1;
};

// One part of the walk, played while the distance walked is in [start, end], fading in and out
// over `blend` around those ends.
struct WalkSegment {
    enum class Kind { Start, Loop, Stop, Step };
    Kind kind = Kind::Start;
    LocoPair clips;
    float start = 0, end = 0, blend = 0;
    float weight = 1;  // its share against the parts showing with it (a step's two clips)
    // The distance the mix of its clips must travel per play: the part's distance for a start or
    // stop, the loop's stride (from `strideStart` to `strideEnd` over its last stretch).
    float strideStart = 0, strideEnd = 0;
    // Loop only: where its cycles count from at its start and at its end, and where the stride
    // starts changing (none when it doesn't).
    float originStart = 0, originEnd = 0;
    std::optional<float> changeAt;
    float changeLength = 0;  // the stretch over which the stride changes (half a cycle)
    float changeSpeedFrom = 0, changeSpeedTo = 0, changeMs = 0;
    // A loop of several styles (one part each, `weight` its share): their clips' travels and match
    // values added up by share, which every style's mix is fitted by.
    std::optional<LocoPair> styles;
    // Loop only: mixed in where the path bends (large dogs have them).
    std::optional<LocoPair> curve;
};

// A stretch of the speed curve: the speed goes linearly from `from` to `to` over `ms`.
struct SpeedPart {
    float from = 0, to = 0, ms = 0;
};

// A walk's weight fades in and out over this long, each fade centred on the walk's start and end,
// so it weighs half as it starts. A walk shorter than one fade weighs fully from its start and fades
// out after its end. A walk going into a stair fades out faster.
constexpr float kWalkFadeMs = 233.33f;
constexpr float kWalkIntoFadeMs = 0.6f * kWalkFadeMs;

struct WalkPlan {
    float length = 0;
    bool keepsFacing = false;  // a step: the Sim keeps its facing as it moves
    std::vector<WalkSegment> segments;
    std::vector<StyleOverlay> overlays;
    std::vector<SpeedPart> speed;
    float fadeOutMs = kWalkFadeMs;
    float endFoot = 0.5f;  // see LocoClip::loopPhase
};

// The walk set's speeds when its clips don't say: its walk loop's, and the share of that its
// straight starts and stops take.
constexpr float kFallbackLoopSpeed = 0.00175f;
constexpr float kFallbackStraightShare = 0.65f;

// A turning start's or stop's clips for a turn of `angle` radians (in 45-degree steps, positive
// towards positive headings) beginning on foot `foot` (0 or 0.5, see LocoClip::loopPhase), as the
// game's picker chooses among the walk set's `clips`: those turning that way that begin on that
// foot, or those turning the other way that begin on the other foot, played mirrored. The shorter
// is the short clip, the next the long one. None when no clip fits.
std::optional<LocoPair> turnClipsForFoot(std::vector<LocoClip> clips, float angle, float foot);

// The walk's speed before planning, from the walk loop's own speed: slower on paths under a tile.
float walkSpeed(float loopSpeed, float pathLength);

// Speeds of a walk from a stair at `from` or into one at `into`, fitted to its length.
struct ThroughSpeeds {
    float start = 0, walk = 0, end = 0;
};
ThroughSpeeds walkThroughSpeeds(float loopSpeed, float pathLength, std::optional<float> from, std::optional<float> into);

WalkPlan planWalk(const WalkPlanInput& in);

// A short straight move that keeps the Sim's facing is a step instead of a walk: a path shorter
// than a tile whose ends lie within 0.02 tiles of its length apart, with the facing at its end
// within 0.01 radians of the one at its start.
bool takesStep(float length, float straightLength, float turn);

// A step clip for a direction off the facing (see stepClips): its short clip with the full one,
// mirrored or not, and the direction the played clip steps in.
struct StepClip {
    LocoPair clips;
    float angle = 0;
};
using StepClipAt = std::function<std::optional<StepClip>(float angle)>;

// Plans a step of `length` tiles at `angle` off the facing, at a constant speed: that direction's step
// clip, mixed with the next 45 degrees on when between, short and full lengths mixed to cover the
// move (with `inPlace` below the short one). `scale` (teens 0.94) shortens the clips' travel. None
// when no step clip reaches that far, and the move is walked instead.
std::optional<WalkPlan> planStep(float length, float angle, float scale, const StepClipAt& clipAt, const std::optional<LocoClip>& inPlace);

// How long the walk lasts, how far along the path it is after `ms` (up to its length), and how
// fast it moves then (tiles per millisecond).
float walkMs(const WalkPlan& plan);
float walkedAt(const WalkPlan& plan, float ms);
float speedAt(const WalkPlan& plan, float ms);

// When the walk's weight starts falling, `ms` after it started. The route hands back to its script
// on the first tick from then, while the walk's clips play out their fade under what follows.
float walkFadeOutMs(const WalkPlan& plan);
// The walk's weight `ms` after it started (0.001 to 1, as the game's fades start and end).
float walkWeight(const WalkPlan& plan, float ms);

// When a walk begun at `nowMs` starts (clock ms). While the walk before still plays it starts at that one's
// end. Otherwise it starts 70 ms after a fade-out start within 140 ms, else 70 ms before an end still ahead
// within 140 ms. A short walk goes by the end alone, within 40 ms. Until its start a walk holds its first
// frame.
struct WalkStart {
    double ms = 0;
    bool carriesFoot = false;
};
WalkStart walkStart(double nowMs, double lastFadeOutMs, double lastEndMs, bool shortWalk, bool walkPlays);

// An interrupted walk that moved settles once its clips have faded: the pose the Sim is in fades
// out over kSettlePoseMs, and the walk set's walk pose (a clip with no length) plays for
// kSettleWalkPoseMs, fading in and out over half of that each (the usual fades, cut to fit). The
// route ends as the settling starts, and both play on under what follows.
constexpr float kSettlePoseMs = 121;
constexpr float kSettleWalkPoseMs = 186;
// How long the walk pose fades in, and out, when it settles a walk.
float settleWalkPoseFadeMs();

// Stops a walk soon, `ms` into it, when its route is interrupted. The playing part goes on to the next
// half cycle (a start to its end), then `straightStop` plays on the next foot down, mirrored for the
// other foot, mixed as the loop is, its travel shortened by `scale` (unlike a planned stop). Speed
// holds to the stop, then falls to the stop's own, scaled against `topLoopSpeed`. Without a stop clip
// for that foot the planned stop is dropped and the loop plays on to its end.
enum class StopSoon {
    Soon,       // the walk now ends as above
    AsPlanned,  // it goes on as planned: already in its stop, or a step
    Now,        // it isn't moving: it stops where it is
};
StopSoon stopSoon(WalkPlan& plan, float ms, const std::optional<LocoPair>& straightStop, float scale, float topLoopSpeed);

// A clip showing at a distance along the walk: how much, at which point of it (0-1), mirrored or not.
struct WalkPose {
    const LocoClip* clip = nullptr;
    float weight = 0;
    float phase = 0;
    bool mirrored = false;
    // A step clip: radians it plays turned off the Sim's facing, its own direction (none for the
    // step on the spot), so the body keeps facing forward.
    float turn = 0;
    bool overlay = false;  // added on top of the others (see StyleOverlay), its weight no share of theirs
};
// The clips showing at `distance` (none before the walk starts). Each weighs its part's eased
// weight times its share of the part, as the game weighs them, so at the walk's end, where the stop
// eases out, they weigh half. With `scaleToOne` their weights are scaled to sum to 1, as a walk
// fading in over what the Sim did before is drawn (the game's rule there is not ported yet).
// Overlays are never scaled. With the walk's `path`, a loop's turning clips take over from its
// straight ones by how sharply the path bends there, fully at the turn they are made for.
void walkPoses(const WalkPlan& plan, float distance, std::vector<WalkPose>& out, bool scaleToOne = true, const WalkPath* path = nullptr);

} // namespace ts2::sim
