#include "sim/lot_save_detail.hpp"
#include "formats/hash.hpp"
#include "formats/objd.hpp"
#include "formats/slot.hpp"
#include "sim/code_source.hpp"
#include "sim/overlay_events.hpp"
#include "sim/route_goals.hpp"
#include "sim/snap.hpp"
#include "sim/turn.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <functional>
#include <optional>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::sim {

using namespace lot_save_detail;

namespace {

// Whether the entry holds the clip that gives a Sim its pose, which its type names ("sil" low,
// "sim" medium, "sih" high, "siu" underlay).
bool isSimClip(const cobject::Animation& animation) {
    return animation.kind == cobject::Animation::Kind::Clip && animation.request.type.size() == 3 &&
           animation.request.type[0] == 's' && animation.request.type[1] == 'i';
}

// An animation to build another from, since most of what an entry holds is not known yet. One of
// the same clip is best, then one of the same type, then any clip, then anything else the object
// has, so that what it holds of its own is used before another object's.
const cobject::Animation* templateFor(const std::vector<cobject::Animation>& animations, const std::string& name,
                                      const std::string& type, const cobject::Animation* otherwise) {
    const cobject::Animation* any = nullptr;
    const cobject::Animation* anyKind = nullptr;
    const cobject::Animation* sameType = nullptr;
    for (const cobject::Animation& a : animations) {
        if (a.kind != cobject::Animation::Kind::Clip) {
            if (anyKind == nullptr) {
                anyKind = &a;
            }
            continue;
        }
        if (a.request.name == name) {
            return &a;
        }
        if (sameType == nullptr && a.request.type == type) {
            sameType = &a;
        }
        if (any == nullptr) {
            any = &a;
        }
    }
    if (sameType != nullptr) {
        return sameType;
    }
    if (any != nullptr) {
        return any;
    }
    return anyKind != nullptr ? anyKind : otherwise;
}

// One animation the object is playing, as the record names it.
struct Playing {
    const std::string* name = nullptr;
    std::string type;
    std::int32_t layer = 0;
    float rate = 1;
    float hurryRate = 1;
    float turn = 0;
    float weight = 1;
    std::int32_t plays = 1;
    std::int32_t playsLeft = 1;
    double playedMs = 0;
    double clipMs = 0;    // as playedMs, had it always played at its speed now
    double lengthMs = 0;  // one play, 0 or infinite when not known
    // For a hurried clip, how long all its plays take from its start.
    std::optional<double> hurriedMs;
    float fadesPast = 0;
    bool flipped = false;
    std::int32_t category = 1;
    std::int16_t eventObject = 0;
    std::uint16_t eventTree = 0;
    std::uint32_t eventCodeOwner = 0;
    std::uint32_t eventObjectGuid = 0;
    std::int16_t ikObject = 0;
    AnimationAnchor anchor;
    // How long it fades in and out, when the engine keeps its fades (see blendCurve).
    std::optional<std::pair<float, float>> fades;
    // The kind Animate Stop stops by: 3 for an Animate Sim or Animate Object clip and 4 for an
    // overlay, each 2 more for a clip that moves a skeleton. 0 when not known.
    std::int32_t kind = 0;
};

// What an animation started at `startMs` hangs from: the anchor a save gave it, else the Sim's
// container when the Sim was already in it as the animation started, else nothing.
AnimationAnchor anchorOf(const SimObject& object, const std::optional<AnimationAnchor>& saved, double startMs) {
    constexpr std::size_t kContainerField = 2;
    if (saved) {
        return *saved;
    }
    const bool inIt = object.isPerson() && object.data[kContainerField] > 0 && object.data[kContainerField] == object.anchor.object;
    return inIt && startMs >= object.anchoredAtMs ? object.anchor : AnimationAnchor{};
}

// Whether a clip played once, `playedMs` into it, has played to its end. One restored from a save
// doesn't know its length (`lengthMs` not finite), which the world's clip lengths then give.
bool clipEnded(const std::string& name, float lengthMs, float speed, double playedMs, const World& world) {
    if (!std::isfinite(lengthMs) && world.animationLengths()) {
        const auto ms = world.animationLengths()(name);
        lengthMs = ms && speed != 0 ? *ms / std::abs(speed) : lengthMs;
    }
    return std::isfinite(lengthMs) && playedMs >= lengthMs;
}

double pacedMs(const SimObject::ResumedClip& clip, const World& world) {
    const auto ms = clip.atMs && world.animationLengths() ? world.animationLengths()(clip.name) : std::nullopt;
    return ms ? msToReach(*clip.atMs, *ms, clip.speed) : clip.playedMs;
}

// A looping clip ends only where its length says: the plays it was given, or the time it played
// once Animate Stop stopped it. One played until stopped has no end before then.
bool objectClipEnded(const PlayingAnimation& clip, const World& world, double nowMs) {
    if (clip.loops) {
        return std::isfinite(clip.lengthMs) && nowMs - clip.startMs >= clip.lengthMs;
    }
    // A restored clip's length goes by its speed now, so its time does too.
    return clipEnded(clip.name, clip.lengthMs, clip.speed, nowMs - (std::isfinite(clip.lengthMs) ? clip.startMs : clip.clipStartMs()), world);
}

// What the object is playing now. A walk or a turn, which plays on layer 0, is left out: the game's
// own saves hold none. So is a clip that has ended, which the game's saves don't hold either (a chair
// a Sim sat down on keeps no clip), and which a load would play again: a Sim's clip carried over from
// a save its script never came back to held the Sim in its last pose, so its next walk slid. The overlays'
// types and layers go together as every saved lot has them.
std::vector<Playing> playingNow(const SimObject& object, const World& world, double nowMs, const std::vector<cobject::Animation>& animations,
                                const cobject::Animation* otherwise) {
    constexpr std::array<std::pair<const char*, std::int32_t>, 5> kOverlayLayers{
        {{"ovl", 1}, {"ovm", 3}, {"ovh", 5}, {"ovu", 7}, {"osl", 0}}};
    std::vector<Playing> out;
    const auto clipOf = [&](const PlayingAnimation& clip) {
        Playing p;
        p.name = &clip.name;
        p.rate = clip.speed;
        p.hurryRate = clip.pace.hurryRate;
        p.turn = clip.turn;
        p.weight = clip.weight;
        p.playedMs = nowMs - clip.startMs;
        p.clipMs = nowMs - clip.clipStartMs();
        p.lengthMs = clip.lengthMs;
        p.fadesPast = clip.pace.fadesPast;
        if (clip.pace.fromMs && std::isfinite(clip.lengthMs)) {
            p.hurriedMs = clip.lengthMs - clip.pace.fadesPast * clip.fadeOutMs;
        }
        p.flipped = clip.flipped;
        p.plays = p.playsLeft = clip.loops ? -1 : 1;
        p.category = clip.category;
        p.eventTree = clip.eventTree;
        p.eventCodeOwner = clip.eventCodeOwner;
        p.eventObject = clip.eventStackObject;
        p.ikObject = clip.ikTarget;
        if (clip.fades) {
            p.fades = std::pair{clip.fadeInMs, clip.fadeOutMs};
        }
        p.anchor = anchorOf(object, clip.savedAnchor, clip.startMs);
        // An object's own clip has a type of its own. A Sim's names the layer of its priority, as the
        // game's saves pair them: "sil" 0, "sim" 2, "sih" 4 and "siu" 6.
        constexpr std::array<const char*, 4> kSimClipTypes{"sil", "sim", "sih", "siu"};
        const int simLayer = std::clamp(clip.layer, 0, 6) & ~1;
        p.type = object.isPerson() ? kSimClipTypes[static_cast<std::size_t>(simLayer / 2)] : "obj";
        p.layer = object.isPerson() ? simLayer : 2;
        return p;
    };
    if (object.animation && (object.animation->layer != 0 || !object.isPerson()) && !objectClipEnded(*object.animation, world, nowMs)) {
        // An object's clip that the latest went over is kept before it while it still plays, as the
        // game keeps each clip in the order started: a plumbob's default pose under its turn.
        if (!object.isPerson() && object.ending && !objectClipEnded(*object.ending, world, nowMs)) {
            out.push_back(clipOf(*object.ending));
        }
        out.push_back(clipOf(*object.animation));
    } else if (object.resumedClip && !clipEnded(object.resumedClip->name, std::numeric_limits<float>::infinity(), object.resumedClip->speed,
                                                pacedMs(*object.resumedClip, world), world)) {
        Playing p;
        p.name = &object.resumedClip->name;
        p.rate = object.resumedClip->speed;
        p.hurryRate = object.resumedClip->hurryRate;
        p.turn = object.resumedClip->turn;
        p.weight = object.resumedClip->weight;
        p.playedMs = object.resumedClip->playedMs;
        p.clipMs = pacedMs(*object.resumedClip, world);
        p.fadesPast = object.resumedClip->fadesPast;
        p.anchor = object.resumedClip->anchor.value_or(AnimationAnchor{});
        const cobject::Animation* was = templateFor(animations, *p.name, "sim", otherwise);
        p.type = was != nullptr && isSimClip(*was) ? was->request.type : "sim";
        p.layer = was != nullptr && isSimClip(*was) ? was->instance.layer : 2;
        if (was != nullptr && was->request.name == *p.name) {
            p.eventTree = was->request.eventTree;
            p.eventObject = was->request.eventObject;
            p.eventObjectGuid = was->request.eventObjectGuid;
        }
        out.push_back(p);
    }
    for (const PlayingOverlay& overlay : object.overlays) {
        const auto at = std::min<std::size_t>(overlay.priority, kOverlayLayers.size() - 1);
        Playing p;
        p.name = &overlay.name;
        p.type = kOverlayLayers[at].first;
        p.layer = kOverlayLayers[at].second;
        p.rate = overlay.speed;
        p.hurryRate = overlay.pace.hurryRate;
        p.weight = overlay.weight;
        p.plays = overlay.plays;
        p.playsLeft = playsLeft(world, overlay, nowMs);
        p.playedMs = nowMs - overlay.startMs;
        p.clipMs = nowMs - overlay.clipStartMs();
        p.lengthMs = overlay.plays > 0 ? overlay.lengthMs / overlay.plays : overlay.lengthMs;
        p.fadesPast = overlay.pace.fadesPast;
        if (overlay.pace.fromMs && overlay.plays > 0) {
            const float fadeOut = overlay.blendsOut ? overlay.blendOutMs.value_or(kOverlayBlendMs) : 0.0f;
            p.hurriedMs = overlay.lengthMs - overlay.pace.fadesPast * fadeOut;
        }
        p.flipped = overlay.flipped;
        p.category = overlay.category;
        p.eventTree = overlay.eventTree;
        p.eventCodeOwner = overlay.codeOwner;
        p.eventObject = overlay.stackObject;
        p.ikObject = overlay.ikTarget;
        p.fades = std::pair{overlay.blendsIn ? overlay.blendInMs.value_or(kOverlayBlendMs) : 0.0f,
                            overlay.blendsOut ? overlay.blendOutMs.value_or(kOverlayBlendMs) : 0.0f};
        p.anchor = anchorOf(object, overlay.savedAnchor, overlay.startMs);
        out.push_back(p);
    }
    return out;
}

bool sameName(std::string_view a, std::string_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
}

// The node the game writes for a model's own materials.
constexpr cobject::Word kModelNode = 0xC;

// Puts the materials scripts gave the object's groups (Change Material) into its record, on the
// node named for its model, as the game saves the materials its model has now: a plumbob's mood
// colour, a skill meter's tube. A load draws the groups with them. A group with a hole keeps it: the
// game cuts each material set on the group again with the group's mask, named
// "<material>-cutout-<mask>", as a counter top under a sink is.
void putScriptMaterials(cobject::ObjectPart& part, const SimObject& object) {
    constexpr std::string_view kCutout = "-cutout-";
    const auto cutAt = [&](const std::string& name) {
        std::string low(name);
        std::ranges::transform(low, low.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return low.find(kCutout);
    };
    // Each group's mask, as the record was loaded with it.
    std::vector<std::pair<std::string, std::string>> masks;
    for (const auto& n : part.materials) {
        for (const auto& [material, group] : n.subsets) {
            if (const auto cut = cutAt(material); cut != std::string::npos) {
                masks.emplace_back(group, material.substr(cut + kCutout.size()));
            }
        }
    }
    auto node = std::find_if(part.materials.begin(), part.materials.end(), [&](const cobject::NodeMaterials& n) { return sameName(n.node, part.model); });
    for (const MaterialChange& change : object.materialChanges) {
        if (change.group.empty()) {
            continue;
        }
        std::string material = change.material;
        if (const auto mask = std::find_if(masks.begin(), masks.end(), [&](const auto& m) { return sameName(m.first, change.group); }); mask != masks.end()) {
            material = material.substr(0, cutAt(material)) + std::string(kCutout) + mask->second;
        }
        if (node == part.materials.end()) {
            part.materials.push_back({part.model, kModelNode, {}});
            node = part.materials.end() - 1;
        }
        std::erase_if(node->subsets, [&](const auto& s) { return sameName(s.second, change.group); });
        node->subsets.emplace_back(std::move(material), change.group);
    }
    for (const MaterialChange& hole : object.holes) {
        if (node == part.materials.end()) {
            part.materials.push_back({part.model, kModelNode, {}});
            node = part.materials.end() - 1;
        }
        const auto shown = std::ranges::find_if(node->subsets, [&](const auto& s) { return sameName(s.second, hole.group); });
        if (shown == node->subsets.end()) {
            node->subsets.emplace_back(hole.material, hole.group);
        } else if (const auto cut = cutAt(hole.material); cut != std::string::npos) {
            shown->first = shown->first.substr(0, cutAt(shown->first)) + hole.material.substr(cut);
        }
    }
}

// The handle of a clip a save writes (see ClipHandles). A Sim clip carried on from the entry of the
// same clip keeps its own. An object's Animate Object clip ("obj") has the handle every such clip of
// the game's saves has. Another object clip keeps the one of the entry it starts from, as how the
// game numbers those is not known yet.
cobject::Word clipHandle(const cobject::Animation& was, const Playing& playing, ClipHandles* handles) {
    constexpr cobject::Word kClassBits = 0xE0000000, kOverlayClass = 0x60000000, kSimClipClass = 0x40000000, kObjectClipClass = 0x20000000,
                            kMirrored = 1;
    constexpr int kSerialShift = 21;
    const cobject::Word mirrored = playing.flipped ? kMirrored : 0;
    const bool overlay = playing.type.starts_with("ov") || playing.type == "osl";
    const bool simClip = playing.type.starts_with("si");
    if (handles != nullptr && overlay) {
        return kOverlayClass | mirrored;
    }
    if (handles != nullptr && playing.type == "obj") {
        return kObjectClipClass | mirrored;
    }
    if (handles != nullptr && simClip) {
        if (was.kind == cobject::Animation::Kind::Clip && sameName(was.request.name, *playing.name) && (was.request.flags & kClassBits) == kSimClipClass) {
            return (was.request.flags & ~kMirrored) | mirrored;
        }
        return kSimClipClass | ((++handles->last & 0xFF) << kSerialShift) | mirrored;
    }
    return (was.request.flags & ~kMirrored) | mirrored;
}

// The blend curve the game saves with a clip: rising from 0.001 to its weight over its fade in,
// holding the weight, then falling to 0.001 over its fade out, the three as long as all its plays.
// One that plays until stopped holds for the game's "until stopped" length, the float just under
// 2^31. A hurried clip's fades can run past its ends, so its curve starts before the clip and ends
// after it. A load takes the clip's length and fades from the curve, so one another clip's entry held
// ended this clip at once.
cobject::Curve blendCurve(const Playing& playing, float fadeIn, float fadeOut) {
    const float kUntilStopped = std::bit_cast<float>(cobject::Word{0x4EFFFFFE});
    constexpr float kFloor = 0.001f;
    const auto word = [](float v) { return std::bit_cast<cobject::Word>(v); };
    float hold = kUntilStopped;
    if (playing.plays >= 0) {
        const double own = std::isfinite(playing.lengthMs) ? playing.lengthMs * std::max(playing.plays, 1) : 0.0;
        const double all = playing.hurriedMs.value_or(own);
        hold = static_cast<float>(std::max(0.0, all - (1.0 - playing.fadesPast) * (static_cast<double>(fadeIn) + fadeOut)));
    }
    const float weight = playing.weight;
    cobject::Curve curve;
    curve.value = 1;
    curve.start = word(playing.fadesPast > 0 ? -playing.fadesPast * fadeIn : 0.0f);
    curve.segments = {{0, {word(kFloor), word(weight)}, word(fadeIn)},
                      {1, {word(weight), word(weight)}, word(hold)},
                      {2, {word(weight), word(kFloor)}, word(fadeOut)}};
    return curve;
}

// A clip entry as the game makes a new one, before it plays: the request and the clip at their
// starting values, its three places at no move and no turn (each written with a scale of 1), and
// "never" for its ticks to come. Then the two flags every playing clip of the game's saves has: the
// clip has started, and the word after its resource name.
cobject::Animation newClipEntry() {
    const auto real = [](float v) { return std::bit_cast<cobject::Word>(v); };
    constexpr cobject::Word kNeverTick = 0x7FFFFF00, kUntilStopped = 0x4EFFFFFE;
    cobject::Animation out;
    out.kind = cobject::Animation::Kind::Clip;
    out.request.words1 = {real(-1), real(-1), 1, 1, kNeverTick, 0, 0, 0, 0, 0, 0, 0, real(1), 0xFFFFFFFF, 1};
    out.request.category = 1;
    out.instance.words2 = {0, real(1), 5};  // the third, 5, is how the clip decides it has ended
    out.instance.weight = real(1);
    out.instance.plays = 1;
    out.instance.words4 = {real(1), 0};
    for (std::size_t place = 0; place < 3; ++place) {
        out.instance.words4[2 + place * 8 + 6] = real(1);  // the rotation's w
        out.instance.words4[2 + place * 8 + 7] = real(1);  // the scale written after each place
    }
    out.instance.words5 = {1, 0, kNeverTick, kUntilStopped, 1};
    out.word = 1;
    return out;
}

// `was` with one animation the object is playing in it. Only the fields whose meaning is known are
// set, since the rest of an entry is not read yet and taking them from an animation of the object's
// own is the nearest the save can get.
cobject::Animation playedAnimation(const cobject::Animation& was, const Playing& playing, ClipHandles* handles) {
    // An empty entry or an attached one holds nothing of a clip's, so a new clip starts as the game
    // makes one. So does one an older NeoTS2 save built from either, which the game never writes: it
    // writes a scale of 1 after each place, and a playing clip's word after its resource name is
    // never 0. A load shows no clip from an entry of 0s, so the Sim playing it is invisible.
    constexpr std::size_t kFirstScale = 9;
    const bool clip = was.kind == cobject::Animation::Kind::Clip && was.instance.words4[kFirstScale] == std::bit_cast<cobject::Word>(1.0f) &&
                      was.word != 0;
    cobject::Animation out = clip ? was : newClipEntry();
    // A clip's resource is its animation's, named as the clip with "_anim" after it. One started from
    // the entry of the same clip keeps the name's letter case as that entry has it.
    if (!clip || !sameName(was.request.name, *playing.name)) {
        out.resource = *playing.name + "_anim";
        // The kind Animate Stop goes by (see Playing::kind), and for an Animate Sim or Animate
        // Object clip how it ends: 3, at its end, for one that doesn't fade out, else 5, as its
        // weight falls away. The game's own entry of the same clip keeps its own.
        if (playing.kind != 0) {
            out.request.value1 = playing.kind;
        }
        constexpr std::size_t kEndMode = 2;
        if (playing.kind == 3 || playing.kind == 5) {
            out.instance.words2[kEndMode] = playing.fades && playing.fades->second == 0 ? 3 : 5;
        }
    } else if (playing.kind != 0) {
        // An entry of the same clip from an older NeoTS2 save can hold a kind of the other class
        // (a full-body clip's on an overlay). The game's own entries keep theirs.
        const std::int32_t sameClass = playing.kind <= 4 ? playing.kind + 2 : playing.kind - 2;
        if (out.request.value1 != playing.kind && out.request.value1 != sameClass) {
            out.request.value1 = playing.kind;
        }
    }
    out.request.name = *playing.name;
    out.request.type = playing.type;
    out.request.flags = clipHandle(was, playing, handles);
    out.request.hurryRate = std::bit_cast<cobject::Word>(playing.hurryRate);
    out.instance.words4[0] = std::bit_cast<cobject::Word>(playing.rate);
    out.instance.words4[1] = std::bit_cast<cobject::Word>(playing.turn);
    out.request.category = playing.category;
    out.request.eventTree = playing.eventTree;
    out.request.eventObject = playing.eventObject;
    out.request.eventObjectGuid = playing.eventObjectGuid;
    // The entry it starts from is another clip's, so these are set for this one: the object its IK
    // reaches for, and what it hangs from.
    out.request.words1[5] = static_cast<cobject::Word>(static_cast<std::int32_t>(playing.ikObject));
    out.request.words3 = {static_cast<cobject::Word>(playing.anchor.object), playing.anchor.name};
    out.instance.state = 1;
    out.instance.layer = playing.layer;
    out.instance.plays = playing.playsLeft;
    out.instance.weight = std::bit_cast<cobject::Word>(playing.weight);
    // An object's clip carried on from the game's entry of the same clip keeps the curve the game wrote.
    const bool objectClipCarriedOn = playing.type == "obj" && clip && sameName(was.request.name, *playing.name);
    if (playing.fades && (!objectClipCarriedOn || playing.hurriedMs)) {
        out.instance.curve = blendCurve(playing, playing.fades->first, playing.fades->second);
    }
    // A load moves every tick of an entry onto its own clock by one amount, so they go together: the
    // tick the lot's clips were saved at for an entry built from an empty one, and a stop tick of
    // "never", as every playing entry of the game's saves has. A stop tick of 0 stops the clip as the
    // lot loads.
    constexpr cobject::Word kNeverTick = 0x7FFFFF00;
    if (handles != nullptr && out.instance.savedTick == 0) {
        out.instance.savedTick = handles->savedTick;
    }
    out.instance.stopTick = kNeverTick;
    // Ticks are whole milliseconds, and so is the time into a clip, as the game's saves hold it.
    const double played = std::floor(std::clamp(playing.playedMs, 0.0, 1.0e9));
    out.instance.startTick = out.instance.savedTick - static_cast<std::int32_t>(played);
    // In the clip's own milliseconds, down to 0 for one played backwards. 0 when the length isn't
    // known, as a load wraps the time by the length and never finishes when the length is 0.
    double time = 0;
    if (std::isfinite(playing.lengthMs) && playing.lengthMs > 0) {
        const double speed = std::abs(playing.rate);
        const double into = std::clamp(playing.clipMs, 0.0, 1.0e9);
        const double shown = playing.plays == 1 ? std::min(into, playing.lengthMs) : std::fmod(into, playing.lengthMs);
        // Other speeds give thirds and the like, which floats can leave a hair under a whole millisecond.
        const double rounding = speed != 1 ? 0.001 : 0.0;
        time = std::floor((playing.rate < 0 ? playing.lengthMs - shown : shown) * speed + rounding);
    }
    out.instance.time = std::bit_cast<cobject::Word>(static_cast<float>(time));
    return out;
}

} // namespace

cobject::Place standingScenePlace(const SimObject& sim, float floorHeight) {
    // The game writes the angle from 0 up to a whole turn.
    constexpr float kTurn = 6.28318530718f, kRadians = 3.14159265f / 180.0f, kHundredth = 0.01f;
    const SimObject::DrawnOffset off = sim.offsetOnLot();
    const auto moved = [](float at, std::int16_t hundredths) { return at + static_cast<float>(hundredths) * kHundredth; };
    float angle = wrapAngle(drawnHeading(sim.heading ? *sim.heading : compassHeading(sim.data[1])) + static_cast<float>(off.turn) * kRadians);
    if (angle < 0) {
        angle += kTurn;
    }
    const auto word = [](float v) { return std::bit_cast<cobject::Word>(v); };
    return {word(moved(static_cast<float>(sim.y) / 65536.0f, off.x)), word(moved(static_cast<float>(sim.x) / 65536.0f, off.y)),
            word(moved(floorHeight, off.height)), word(0.0f), word(0.0f),
            word(std::sin(angle / 2)), word(std::cos(angle / 2))};
}

cobject::Place simScenePlace(const SimObject& sim, const std::function<float(std::int32_t, float, float)>& floorHeight) {
    constexpr std::size_t kContainerField = 2;
    if (sim.data[kContainerField] > 0) {
        constexpr float kHundredth = 0.01f, kRadians = 3.14159265f / 180.0f;
        const auto word = [](float v) { return std::bit_cast<cobject::Word>(v); };
        const auto tiles = [&](std::int16_t hundredths) { return word(static_cast<float>(hundredths) * kHundredth); };
        const SimObject::DrawnOffset& off = sim.drawnOffset;
        const float half = static_cast<float>(off.turn) * kRadians / 2;
        return {tiles(off.x), tiles(off.y), tiles(off.height), 0, 0, word(std::sin(half)), word(std::cos(half))};
    }
    // A staircase piece stands at its step's height, not the floor's.
    if (sim.staircase >= 0) {
        return standingScenePlace(sim, sim.stairHeight);
    }
    const float x = static_cast<float>(sim.y) / 65536.0f, y = static_cast<float>(sim.x) / 65536.0f;
    return standingScenePlace(sim, (floorHeight ? floorHeight(sim.level, x, y) : 0.0f) + (standsOnFencePost(sim) ? 0.0f : sim.elevation));
}

namespace {

// The Sim's walk list. Its own walk and run, the first two entries, aren't written.
void putWalkSets(cobject::LocomotablePart& part, const SimObject& sim, const World& world) {
    constexpr std::size_t kSpeciesPersonData = 0xBA;
    if (sim.walkEntry) {
        part.value = static_cast<cobject::Word>(*sim.walkEntry);
    }
    part.sets.clear();
    for (const PushedWalkSet& pushed : sim.walkSets) {
        for (const WalkSet& half : pushed.parts) {
            cobject::LocomotionSet& out = part.sets.emplace_back();
            out.id = static_cast<cobject::Word>(part.sets.size() + 1) | (pushed.staysInContainer ? cobject::kWalkSetStays : 0);
            for (WalkSetClip& clip : clipsToSave(half, sim.personData[kLifeStagePersonData], sim.personData[kGenderPersonData],
                                                 world.locoClips(), sim.personData[kSpeciesPersonData])) {
                out.clips.emplace_back(std::move(clip.name) + "_anim", std::bit_cast<cobject::Word>(clip.speed));
            }
        }
    }
}

const slot::Entry* lookSlot(const ObjectType& type, const LookTarget& target) {
    const auto& slots = target.pointKind == 1 ? type.targetSlots : target.pointKind == 2 ? type.routingSlots : type.containerSlotEntries;
    return target.pointKind <= 3 && target.slot < slots.size() ? &slots[target.slot] : nullptr;
}

const LookTarget* lookTargetOf(const SimObject& sim, int request) {
    const auto it = std::find_if(sim.lookTargets.begin(), sim.lookTargets.end(), [&](const LookTarget& t) { return t.request == request; });
    return it != sim.lookTargets.end() ? &*it : nullptr;
}

std::optional<cobject::Animation> newLookEntry(const SimObject& sim, const LookRequest& look, const LookTarget& target,
                                               const TypeOwners& owners, std::int32_t savedTick) {
    constexpr cobject::Word kNeverTick = 0x7FFFFF00, kLookClass = 0x80000000;
    constexpr std::int32_t kLookValue = 7, kLookCategory = 2, kLookLayer = 8, kLookEnd = 3;
    constexpr int kPointKindShift = 12;
    const auto listed = owners.guidByGroup.find(target.codeOwner);
    const std::uint32_t codeGuid = listed != owners.guidByGroup.end() ? listed->second : target.codeGuid;
    const auto aim = owners.lookTarget ? owners.lookTarget(target) : std::nullopt;
    if (!aim || codeGuid == 0) {
        return std::nullopt;
    }
    const auto real = [](float v) { return std::bit_cast<cobject::Word>(v); };
    cobject::Animation out = newClipEntry();
    out.kind = cobject::Animation::Kind::Attached;
    out.resource = aim->name;
    out.word = 0;
    out.request.flags = kLookClass;
    out.request.name = aim->name;
    out.request.type = "lat";
    out.request.value1 = kLookValue;
    out.request.category = kLookCategory;
    out.request.eventObject = target.stackObject;
    out.request.eventTree = target.eventTree;
    out.request.eventObjectGuid = codeGuid;
    out.request.value2 = 1;
    out.request.words1 = {real(-1), real(-1), 0, 0, kNeverTick, static_cast<cobject::Word>(static_cast<std::int32_t>(target.object)),
                          real(aim->place[0]), real(aim->place[1]), real(aim->place[2]), 0, 0, 0, real(1),
                          static_cast<cobject::Word>(target.slot | target.pointKind << kPointKindShift), target.checksRoom ? 1U : 0U};
    const AnimationAnchor anchor = anchorOf(sim, std::nullopt, look.startMs);
    out.request.words3 = {static_cast<cobject::Word>(anchor.object), anchor.name};
    out.instance.stopTick = kNeverTick;
    out.instance.words2 = {0, real(1), kLookEnd};
    out.instance.layer = kLookLayer;
    out.instance.savedTick = savedTick;
    out.attached[2] = look.forever ? kNeverTick : static_cast<cobject::Word>(std::clamp(look.holdMs, 0.0f, 32767.0f));
    out.attached[6] = 1;
    return out;
}

void putLastClip(cobject::AnimatablePart& part, const SimObject& sim, double nowMs, std::int32_t savedTick) {
    constexpr double kLongestMs = 1.0e9;
    const auto tick = [&](double ms) {
        return static_cast<cobject::Word>(std::int64_t{savedTick} - std::llround(std::clamp(nowMs - ms, -kLongestMs, kLongestMs)));
    };
    constexpr auto kNone = static_cast<cobject::Word>(cobject::SavedLastClip::kNoTick);
    part.settings[2] = sim.lastClip ? tick(sim.lastClip->endMs) : kNone;
    part.settings[3] = sim.lastClip ? tick(sim.lastClip->fadeOutMs) : kNone;
    part.settings[4] = std::bit_cast<cobject::Word>(sim.lastFoot);
    if (!sim.lastStarted.empty()) {
        const auto key = hash::scenegraphKey(sim.lastStarted + "_anim");
        part.settings[5] = key.instance;
        part.settings[6] = key.instanceHigh;
    }
}

std::array<cobject::Word, 7> newSettings(const cobject::AnimatablePart& another) {
    auto settings = newAnimatableSettings();
    settings[0] = another.settings[0];
    settings[1] = another.settings[1];
    return settings;
}

// The type whose code holds a clip's event tree. Several can share that code, so the event's own object
// and the one playing the clip come first.
std::uint32_t eventCodeGuid(const Playing& p, const SimObject& object, const World& world, const TypeOwners* owners) {
    const SimObject* target = p.eventObject != 0 ? world.find(p.eventObject) : &object;
    if (p.eventTree != 0 && p.eventCodeOwner != 0) {
        for (const SimObject* o : {target, &object}) {
            if (o != nullptr && o->group == p.eventCodeOwner) {
                return o->definition.guid();
            }
        }
        if (owners != nullptr) {
            if (const auto listed = owners->guidByGroup.find(p.eventCodeOwner); listed != owners->guidByGroup.end()) {
                return listed->second;
            }
        }
    }
    return target != nullptr ? target->definition.guid() : 0;
}

} // namespace

namespace lot_save_detail {

cobject::Animation savedLook(const cobject::Animation& was, const LookController& look, double nowMs) {
    const LookRequest* r = look.current();
    if (r == nullptr) {
        return was;
    }
    constexpr cobject::Word kNeverTick = 0x7FFFFF00;
    constexpr double kTie = 0.001;
    const auto real = [](float v) { return std::bit_cast<cobject::Word>(v); };
    const auto whole = [](double ms) { return static_cast<std::int32_t>(std::floor(std::clamp(ms, 0.0, 1.0e9) + kTie)); };
    cobject::Animation out = was;
    const std::int32_t played = whole(nowMs - r->startMs);
    const auto start = static_cast<cobject::Word>(out.instance.savedTick - played);
    // A look that began at the very moment of the save has no start in its request yet.
    out.request.words1[1] = played > 0 ? 0 : real(-1);
    out.request.words1[4] = played > 0 ? start : kNeverTick;
    out.request.hurryRate = real(r->hurryRate);
    out.instance.state = 2;
    out.instance.startTick = static_cast<std::int32_t>(start);
    // 0 for a look held until stopped.
    const float elapsed = static_cast<float>(played), total = elapsed + look.leftMs();
    out.instance.words2[0] = real(r->untilStopped || !(total > 0) ? 0.0f : elapsed / total);
    out.instance.weight = real(r->weightAt(nowMs));
    out.instance.words5 = {1, 1, start, 0, 1};
    out.instance.curve.reset();
    if (const auto& e = r->envelope) {
        cobject::Curve& curve = out.instance.curve.emplace();
        curve.value = 1;
        curve.segments = {{0, {real(e->from), real(e->from)}, 0}, {1, {real(e->from), real(e->from)}, real(e->begin)}, {2, {real(e->from), real(e->to)}, real(e->length)}};
    }
    const auto& angles = look.angles();
    out.attached = {real(r->towards), real(r->away), was.attached[2], static_cast<cobject::Word>(r->state),
                    r->untilStopped ? kNeverTick : static_cast<cobject::Word>(whole(r->remainingMs)), r->noEarlyExit ? 1U : 0U, was.attached[6],
                    real(angles[0]), real(angles[1]), real(angles[2]),
                    static_cast<cobject::Word>(out.instance.savedTick - whole(nowMs - look.updatedMs())), real(look.leftMs())};
    return out;
}

std::optional<SavedLookTarget> savedLookTarget(const World& world, CodeSource& code, const LookTarget& target,
                                               const std::function<std::optional<std::array<float, 3>>(std::int16_t)>& boxPoint) {
    if (target.object == -1) {
        return SavedLookTarget{"look at camera", {}};
    }
    const SimObject* object = world.find(target.object);
    if (object == nullptr) {
        return std::nullopt;
    }
    SavedLookTarget out{object->definition.name + " (" + std::to_string(target.object) + ")", {}};
    if (target.pointKind == 0) {
        const auto place = boxPoint ? boxPoint(target.object) : std::nullopt;
        if (!place) {
            return std::nullopt;
        }
        out.name += " (bbox)";
        out.place = *place;
        return out;
    }
    // A multi-tile object's slots are its lead part's.
    const SimObject* lead = world.find(object->data[kLeadTileField]);
    const ObjectType* type = code.objectType((lead != nullptr ? lead : object)->definition.guid());
    const slot::Entry* entry = type != nullptr ? lookSlot(*type, target) : nullptr;
    // A Sim made under an older pack has fewer slots than the person it was made from.
    if (entry == nullptr && type != nullptr && object->isPerson()) {
        type = code.objectType(templateGuid(*type));
        entry = type != nullptr ? lookSlot(*type, target) : nullptr;
    }
    if (entry == nullptr) {
        return std::nullopt;
    }
    if (!isBoneSlot(*entry)) {
        out.place = {entry->x, -entry->y, entry->z};
        return out;
    }
    const auto names = slotBoneNames(code, *type, entry->bone);
    const std::string bone = names ? slotJointNames(*names).front() : std::string{};
    if (bone.empty()) {
        return std::nullopt;
    }
    out.name += " (" + bone + ")";
    return out;
}

cobject::Record sceneRecord(const cobject::Record& loaded, const SimObject& object, const World& world, double nowMs,
                            const cobject::Animation* otherwise, ClipHandles* handles, const TypeOwners* owners) {
    cobject::Record record = loaded;
    if (!object.isPerson()) {
        putScriptMaterials(record.object, object);
    } else if (record.chain == cobject::Chain::Person) {
        putWalkSets(record.locomotable, object, world);
    }
    std::vector<cobject::Animation>& animations = record.animatable.animations;
    std::vector<Playing> playing = playingNow(object, world, nowMs, animations, otherwise);
    // Each animation names the stack object of its events, which can be 0, and by GUID the type whose
    // code holds the event tree.
    for (Playing& p : playing) {
        // The time saved into a clip goes by the clip's own length where the world knows it: an
        // overlay held until stopped keeps another length, and a load wraps the time by the clip's
        // length without end when that is 0 and the time isn't (a carry pose).
        if (const auto& lengths = world.animationLengths(); lengths && p.name != nullptr) {
            if (const auto ms = lengths(*p.name)) {
                p.lengthMs = p.rate != 0 ? *ms / std::abs(p.rate) : 0.0;
            }
        }
        if (p.eventObjectGuid == 0) {
            p.eventObjectGuid = eventCodeGuid(p, object, world, owners);
        }
        const bool overlay = p.type.starts_with("ov") || p.type == "osl";
        const bool fullBody = p.type.starts_with("si") || p.type == "obj";
        if (const auto& moves = world.animationMovesSkeleton(); moves && p.name != nullptr && (overlay || fullBody)) {
            p.kind = (overlay ? 4 : 3) + (moves(*p.name) ? 2 : 0);
        }
    }
    std::vector<cobject::Animation> out;
    const LookRequest* look = object.isPerson() ? object.look.current() : nullptr;
    const LookTarget* target = look != nullptr ? lookTargetOf(object, look->id) : nullptr;
    if (target != nullptr && target->object != -1 && world.find(target->object) == nullptr) {
        look = nullptr;
    }
    bool lookWritten = false;
    std::size_t entry = 0;
    for (const cobject::Animation& a : animations) {
        if (a.kind != cobject::Animation::Kind::Attached) {
            continue;
        }
        const std::size_t at = entry++;
        const auto& restored = object.restoredLook;
        if (!object.isPerson()) {
            out.push_back(a);
        } else if (restored && restored->entry == at && look != nullptr && look->id == restored->request) {
            out.push_back(object.look.updatedMs() > restored->atMs ? savedLook(a, object.look, nowMs) : a);
            lookWritten = true;
        }
    }
    if (look != nullptr && target != nullptr && !lookWritten && owners != nullptr) {
        if (const auto started = newLookEntry(object, *look, *target, *owners, handles != nullptr ? handles->savedTick : 0)) {
            out.push_back(savedLook(*started, object.look, nowMs));
        }
    }
    for (const Playing& p : playing) {
        const cobject::Animation* was = templateFor(animations, *p.name, p.type, otherwise);
        out.push_back(playedAnimation(was != nullptr ? *was : cobject::Animation{}, p, handles));
    }
    // The game writes an empty entry for an animation it does not keep, so the list keeps its length.
    while (out.size() < animations.size()) {
        out.push_back({});
    }
    animations = std::move(out);
    if (handles != nullptr && record.chain != cobject::Chain::Object) {
        record.animatable.settings[0] = handles->saved;
        record.animatable.settings[1] = handles->second;
        if (object.isPerson()) {
            putLastClip(record.animatable, object, nowMs, handles->savedTick);
        }
    }
    return record;
}

std::optional<std::array<cobject::Word, 14>> simPlacePair(const SimObject& sim, const cobject::Place& place, const TypeOwners& owners) {
    constexpr std::size_t kContainerField = 2;
    cobject::Place world = place;
    if (sim.data[kContainerField] > 0) {
        const auto drawn = owners.drawnPlace ? owners.drawnPlace(static_cast<std::int16_t>(sim.id)) : std::nullopt;
        if (!drawn) {
            return std::nullopt;
        }
        world = *drawn;
    }
    std::array<cobject::Word, 14> pair{};
    std::copy(place.begin(), place.end(), pair.begin());
    std::copy(world.begin(), world.end(), pair.begin() + 7);
    return pair;
}

std::optional<cobject::Chain> sceneChainOf(const SimObject& object) {
    switch (object.definition.field(objd::field::kType)) {
    case 2:
    case 0x10:
        return cobject::Chain::Person;
    case 8:
    case 9:
        return cobject::Chain::Animatable;
    case 4:
    case 5:
    case 7:
    case 0xA:
    case 0xB:
    case 0xC:
    case 0xD:
    case 0x12:
    case 0x13:
        switch (object.definition.field(objd::field::kSceneClass)) {
        case 0:
            return cobject::Chain::Object;
        case 1:
            return cobject::Chain::Animatable;
        default:
            return std::nullopt;
        }
    default:
        return std::nullopt;
    }
}

std::array<cobject::Word, 7> newAnimatableSettings() {
    constexpr cobject::Word kNever = 0x7FFFFF00;
    return {0, 0, kNever, kNever, std::bit_cast<cobject::Word>(0.5f), 0, 0};
}

void putDrawnMorphs(cobject::ObjectPart& part, std::int16_t id, const TypeOwners& owners) {
    auto drawn = owners.drawnMorphs ? owners.drawnMorphs(id) : std::nullopt;
    if (!drawn) {
        return;
    }
    if (part.blends.empty()) {
        part.blends = std::move(*drawn);
        return;
    }
    for (cobject::NamedWeight& b : part.blends) {
        const auto now = std::find_if(drawn->begin(), drawn->end(), [&](const cobject::NamedWeight& d) {
            return sameName(d.first, b.first) && sameName(d.second, b.second);
        });
        if (now != drawn->end()) {
            b.weight = now->weight;
        }
    }
}

cobject::Place objectScenePlace(const SimObject& object, const TypeOwners& owners) {
    if (!owners.objectHeight) {
        return simScenePlace(object, owners.floorHeight);
    }
    return simScenePlace(object, [&](std::int32_t, float, float) { return owners.objectHeight(object); });
}

cobject::Record newObjectSceneRecord(cobject::Chain chain, const std::string& model, const cobject::AnimatablePart& another,
                                     const SimObject& object, const World& world, double nowMs, const cobject::Animation* otherwise,
                                     const TypeOwners& owners, ClipHandles* handles) {
    cobject::Record start;
    start.chain = chain;
    start.object.model = model;
    start.object.materials.push_back({model, kModelNode, {}});
    putScriptMaterials(start.object, object);
    const cobject::Place place = objectScenePlace(object, owners);
    start.object.place = place;
    // Its joints as drawn, below its own root ("<name>_objt") at its place. A clip that has ended
    // isn't saved, so they hold the pose it left: a book held open is loaded open.
    start.object.joints.push_back({object.definition.name + "_objt", place});
    if (auto drawn = owners.drawnJoints ? owners.drawnJoints(object.id) : std::nullopt) {
        start.object.joints.insert(start.object.joints.end(), drawn->begin(), drawn->end());
    }
    putDrawnMorphs(start.object, object.id, owners);
    if (chain == cobject::Chain::Object) {
        return start;
    }
    start.animatable.scale = std::bit_cast<cobject::Word>(1.0f);
    start.animatable.settings = newSettings(another);
    start.animatable.places = simPlacePair(object, place, owners);
    start.animatable.place = place;
    if (start.animatable.places) {
        std::copy(start.animatable.places->begin() + 7, start.animatable.places->end(), start.animatable.place.begin());
    }
    return sceneRecord(start, object, world, nowMs, otherwise, handles, &owners);
}

cobject::Record newSimSceneRecord(const cobject::Record& another, const SimObject& sim, const World& world, double nowMs,
                                  const cobject::Animation* otherwise, float floorHeight, const TypeOwners& owners,
                                  ClipHandles* handles) {
    cobject::Record start;
    start.chain = cobject::Chain::Person;
    start.animatable.scale = std::bit_cast<cobject::Word>(1.0f);
    start.animatable.settings = newSettings(another.animatable);
    start.locomotable.value = kOwnRunEntry;
    const cobject::Place place = simScenePlace(sim, [floorHeight](std::int32_t, float, float) { return floorHeight; });
    start.object.place = place;
    start.animatable.place = place;
    start.animatable.places = simPlacePair(sim, place, owners);
    start.object.joints.push_back({sim.definition.name + "_objt", place});
    if (auto drawn = owners.drawnJoints ? owners.drawnJoints(sim.id) : std::nullopt) {
        start.object.joints.insert(start.object.joints.end(), drawn->begin(), drawn->end());
    }
    return sceneRecord(start, sim, world, nowMs, otherwise, handles, &owners);
}

} // namespace lot_save_detail

} // namespace ts2::sim
