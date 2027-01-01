#include "sim/overlay_events.hpp"
#include "sim/vm_execution.hpp"

#include <cmath>
#include <limits>
#include <tuple>
#include <utility>

namespace ts2::sim::vm_detail {

namespace {

std::int32_t fixedTiles(float tiles) { return static_cast<std::int32_t>(std::lround(tiles * 65536.0f)); }

// How far a fade of `fadeMs` has got `ms` in (0-1), whole when there is no fade.
float fadeShare(double ms, float fadeMs) {
    return fadeMs > 0 ? static_cast<float>(std::clamp(ms / fadeMs, 0.0, 1.0)) : 1.0f;
}

// Stops an overlay at `now`: it falls from the weight its fades give it then to none over `blendMs`,
// as Animate Stop and a put's end of the carry poses both fade it.
void stopOverlay(PlayingOverlay& overlay, double now, float blendMs) {
    const double played = std::max(0.0, now - overlay.startMs);
    const float inMs = overlay.blendInMs.value_or(kOverlayBlendMs);
    const float fadedIn = overlay.blendsIn ? fadeShare(played + overlay.pace.fadesPast * inMs, inMs) : 1.0f;
    const float fadedOut = overlay.blendsOut && overlay.plays >= 0
                               ? fadeShare(overlay.lengthMs - played, overlay.blendOutMs.value_or(kOverlayBlendMs))
                               : 1.0f;
    constexpr float kHardlyShows = 0.001f;
    overlay.stoppedAt = fadedIn * fadedOut;
    if (*overlay.stoppedAt <= kHardlyShows) {
        blendMs = 0;
    }
    overlay.stop = {.clipMs = std::max(0.0, now - overlay.clipStartMs()) * std::abs(overlay.speed), .lengthMs = overlay.lengthMs, .repeats = overlay.plays != 1};
    overlay.stopped = true;
    overlay.plays = 1;
    overlay.lengthMs = static_cast<float>(played + blendMs);
    overlay.blendOutMs = blendMs;
    overlay.pace.fadesPast = 0;
}

// Like a clip Animate Stop ends, it tells no end events.
void fadeOutNow(PlayingAnimation& clip, double now) {
    clip.lengthMs = static_cast<float>(std::max(0.0, now - clip.startMs)) + kAnimateFadeMs;
    clip.fadeOutMs = kAnimateFadeMs;
    clip.fades = clip.blendsOut = clip.interrupted = true;
    clip.endEventsTold = 2;
}

// How long a clip Animate Stop ends has played. One that ended before keeps its own length. The length
// is rounded down, so the clip never outlasts one that starts at once.
float stoppedLength(const PlayingAnimation& a, double now) {
    if (a.finished(now)) {
        return a.lengthMs;
    }
    const auto played = static_cast<float>(std::max(0.0, now - a.startMs));
    return a.startMs + played > now ? std::nextafter(played, 0.0f) : played;
}

// The start an Animate primitive's start bits give a clip: the end (`atEnd`) or the fade-out start
// (`atHandOver`) of the running object's last Animate Sim clip or walk (SimObject::lastClip), when that is
// within 140 ms of now, else `otherwise`. With both bits the fade-out start alone counts.
double keptStart(const SimObject& runner, bool atEnd, bool atHandOver, double now, double otherwise) {
    constexpr double kKeptWindowMs = 140;
    const auto& kept = runner.lastClip;
    const auto near = [&](double t) { return std::abs(t - now) <= kKeptWindowMs; };
    if (atHandOver) {
        return kept && near(kept->fadeOutMs) ? kept->fadeOutMs : otherwise;
    }
    if (atEnd) {
        return kept && near(kept->endMs) ? kept->endMs : otherwise;
    }
    return otherwise;
}

std::pair<std::uint8_t, std::uint8_t> animationLists(const SimObject& sim, std::uint8_t list) {
    const std::int16_t age = sim.personData[kLifeStagePersonData], species = sim.personData[kSpeciesPersonData];
    if (list == content::animation_list::kLargeDog && species == 0) {
        throw Stop{Outcome::Error, "a dog's animation played on a Sim that is no pet", ""};
    }
    return {content::ageAnimationList(list, age, species), content::ageAnimationList(list, age, species, true)};
}

constexpr std::uint8_t kStartsAtEvent = 0x10;

template <class Clip>
void skipToEvent(Clip& clip, const ClipStart& start) {
    clip.pace.fromMs = clip.startMs - start.skippedMs;
    clip.eventsTold = start.eventsTold;
    if (clip.plays > 0) {
        clip.lengthMs = static_cast<float>(clip.lengthMs - start.skippedMs);
    }
}
} // namespace

// The animation entry [entry] of string list [list] names, from the frame's code owner, the
// template its code comes from, its semi-global code or the global code, the first that has the
// entry. Nullopt when that entry is empty or (unless `orMissing`) names an animation the game
// doesn't have.
std::optional<std::string> Execution::animationEntry(const Frame& f, std::uint16_t list, std::uint16_t entry, bool orMissing,
                                          std::uint8_t* category) {
    for (const auto group : {f.codeOwner, code_.ownCodeGroup(f.codeOwner), code_.semiGlobalGroup(f.codeOwner), kGlobalGroup}) {
        const auto text = code_.dataName(group, list, entry);
        if (!text || text->empty()) {
            continue;
        }
        std::string name = content::animationName(*text);
        if (category != nullptr) {
            *category = content::animationCategory(*text);
        }
        const auto& lengths = world().animationLengths();
        if (name.empty() || (!orMissing && lengths && !lengths(name))) {
            return std::nullopt;
        }
        return name;
    }
    return std::nullopt;
}

// A social animation: entry [entry] of list 0x83 from the code owner, its template or its semi-global code,
// named for me and the Sim or pet my interaction is with ("a2t-" + entry, see
// content::socialPrefixes). nullopt for an empty entry.
std::optional<std::string> Execution::socialAnimation(const Frame& f, const SimObject& sim, std::uint16_t entry) {
    std::optional<std::string> text;
    for (const auto group : {f.codeOwner, code_.ownCodeGroup(f.codeOwner), code_.semiGlobalGroup(f.codeOwner)}) {
        text = code_.dataName(group, content::animation_list::kSocial, entry);
        if (text && !text->empty()) {
            break;
        }
    }
    if (!text || text->empty()) {
        return std::nullopt;
    }
    const SimObject* partner = world().find(sim.interactionPartner);
    if (partner == nullptr || !partner->isPerson()) {
        throw Stop{Outcome::Error, "Trying to perform an animation from the Social Interaction list against a non person.", ""};
    }
    const auto actor = [](const SimObject& person) {
        return content::SocialActor{person.personData[kSpeciesPersonData], person.personData[kLifeStagePersonData]};
    };
    const std::string clip = content::animationName(*text);
    const auto& lengths = world().animationLengths();
    const auto prefixes = content::socialPrefixes(actor(sim), actor(*partner));
    for (const std::string& prefix : prefixes) {
        std::string name = prefix + clip;
        if (!lengths || lengths(name)) {
            return name;
        }
    }
    throw Stop{Outcome::Error, "Invalid animation type specified in animation string", prefixes.front() + clip};
}

// Animate Sim (operands: see AnimateOperands). Starts the animation on me and waits, a tick at a
// time, until it begins fading out (by the world's clock), then is true. The clip plays on to its
// end as it fades, under whatever the script starts next. The animation is entry [entry]
// of my age's string list for [list], else of the grown-up one (see content::ageAnimationList).
// List 0x80 names the clip as Animate Overlay does (specialAnimationName), list 0x83 by the social prefixes.
// The clip's SimAntics events and its end run the event tree in bytes 4-5 (see tellAnimateSimEvents).
// Byte 2 flag 0x80 turns its fade in off, 0x40 its fade out (see animateFades). With flag 0x08 it is
// interruptible: something urgent waiting for me fades the clip out at once, and it is false. It is
// false too when the clip had just begun its own fade.
std::optional<bool> Execution::animateSim(const bhav::Instruction& in, Frame& f) {
    SimObject& sim = me();
    const std::size_t frame = thread_.frames.size() - 1;
    const double now = world().clockMs();
    if (sim.animation && sim.animation->frame == frame && sim.animation->group == f.group && sim.animation->tree == f.instance &&
        sim.animation->pc == f.pc) {
        const bool interrupted = (in.operands[2] & 0x08) != 0 && urgentWaiting(world(), sim);
        if (!sim.animation->fadingOut(now)) {
            if (!interrupted) {
                return std::nullopt;
            }
            fadeOutNow(*sim.animation, now);
            sim.ending = std::move(sim.animation);
            sim.animation.reset();
            return false;
        }
        const double endMs = sim.animation->startMs + sim.animation->lengthMs;
        sim.lastClip = SimObject::LastClip{endMs - sim.animation->pace.fadesPast * sim.animation->fadeOutMs, endMs - sim.animation->fadeOutMs, {}};
        const auto clip = locoClip(sim.animation->name);
        sim.lastFoot = clip ? footOf(*clip, sim.animation->flipped) : 0.5f;
        if (sim.animation->blendsOut) {
            sim.ending = std::move(sim.animation);
        }
        sim.animation.reset();
        return !interrupted;
    }
    sim.handling = 0;
    const AnimateOperands a = animateOperands(in.operands);
    const std::int16_t entry = a.entryFromParam ? slotAt(f.params, a.entry, "param") : static_cast<std::int16_t>(a.entry);
    std::optional<std::string> name;
    std::uint8_t category = content::animation_category::kNoCategory;
    if (a.list == content::animation_list::kSocial) {
        name = socialAnimation(f, sim, static_cast<std::uint16_t>(entry));
    } else if (a.list == kSpecialAnimationList) {
        name = specialAnimationName(sim, static_cast<std::uint16_t>(entry), &category);
    } else {
        const auto [ageList, grownUpList] = animationLists(sim, a.list);
        name = animationEntry(f, ageList, static_cast<std::uint16_t>(entry), ageList == grownUpList, &category);
        if (!name && ageList != grownUpList) {
            name = animationEntry(f, grownUpList, static_cast<std::uint16_t>(entry), true, &category);
        }
    }
    if (!name) {
        throw Stop{Outcome::Error, "Animation name is empty string.", hex(a.list, 2) + " " + std::to_string(entry)};
    }
    // The clip the lot was saved playing carries on at its saved rate from where it got to. The temps
    // that gave its speed may have changed since it started.
    auto resumed = std::exchange(sim.resumedClip, std::nullopt);
    if (resumed && !std::ranges::equal(resumed->name, *name, [](char x, char y) {
            return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
        })) {
        resumed.reset();
    }
    const std::int16_t speed = a.speedFromTemp ? thread_.temps[2] : a.speed;
    if (speed == 0 && !resumed) {
        throw Stop{Outcome::Error, "Animation speed cannot be zero", ""};
    }
    // A name the game has no clip for plays nothing and the primitive is true at once. Hang Out
    // names "-" for a pose change that has no clip.
    if (const auto& lengths = world().animationLengths(); lengths && !lengths(*name)) {
        return true;
    }
    // Byte 8 flag 0x02 starts it where my last Animate Sim clip ends, 0x08 where that one began
    // fading out. Reading clips follow on this way, so the one before never leaves a gap.
    const double startMs = keptStart(sim, (in.operands[8] & 0x02) != 0, (in.operands[8] & 0x08) != 0, now, now);
    sim.lastClip.reset();
    sim.lastStarted = *name;
    PlayingAnimation play;
    play.name = *name;
    play.startMs = resumed ? now - resumed->playedMs : startMs;
    play.speed = resumed ? resumed->speed : static_cast<float>(speed) / 32.0f;
    play.pace.hurryRate = resumed ? resumed->hurryRate : (in.operands[8] & 0x20) ? 0.0f : 1.0f;
    play.turn = resumed ? resumed->turn : (in.operands[8] & 0x04) ? compassTurn(thread_.temps[4]) : 0.0f;
    play.weight = resumed ? resumed->weight : a.weight;
    play.flipped = a.flipFromTemp ? thread_.temps[3] != 0 : a.flipped;
    play.blendsOut = (in.operands[2] & 0x40) == 0;
    play.blendsIn = (in.operands[2] & 0x80) == 0;
    play.layer = 2 * a.priority;
    play.category = entryCategory(play.name, category);
    play.frame = frame;
    play.group = f.group;
    play.tree = f.instance;
    play.pc = f.pc;
    play.eventTree = a.eventTree;
    play.eventCodeOwner = f.codeOwner;
    play.eventStackObject = stackObject();
    // Its tree also hears the clip's end, as the game tells it: a pizza slice's "Event - Get" lays
    // the carry on at 9997, when the get clip starts fading out.
    play.tellsEnd = true;
    play.skipsBlendingOut = (in.operands[2] & 0x40) != 0;
    if (a.ikOwner != 0 || a.ikData != 0) {
        play.ikTarget = read(a.ikOwner, a.ikData, f);
    }
    if (resumed) {
        play.savedAnchor = resumed->anchor;
    }
    if (const auto& lengths = world().animationLengths()) {
        if (const auto ms = lengths(play.name)) {
            play.lengthMs = *ms / std::abs(play.speed);
            if (resumed && resumed->atMs) {
                play.pace.fromMs = now - msToReach(*resumed->atMs, *ms, play.speed);
            }
        }
    }
    if (!resumed && (in.operands[2] & kStartsAtEvent) != 0) {
        skipToEvent(play, startAtEvent(world(), play.name, play.speed, thread_.temps[0]));
    }
    // A clip saved hurried or started partway ends once the rest of it has played at its speed now. A
    // hurried one keeps the fades of the speed it started at.
    const bool paced = resumed && play.pace.fromMs;
    const AnimateFades fades = animateFades(paced && play.pace.hurryRate > 0 ? play.lengthMs * play.pace.hurryRate : play.lengthMs,
                                            play.blendsIn, play.blendsOut);
    play.fades = true;
    play.fadeInMs = fades.inMs;
    play.fadeOutMs = fades.outMs;
    if (paced) {
        play.pace.fadesPast = resumed->fadesPast;
        play.lengthMs = static_cast<float>(*play.pace.fromMs - play.startMs + play.lengthMs + play.pace.fadesPast * play.fadeOutMs);
    }
    // Its events before the save were told then.
    if (resumed) {
        play.eventsTold = eventsPassed(world(), play.name, play.speed, now - play.clipStartMs());
    }
    // The clip still fading out under it hears it was replaced, as the game tells it (-1).
    if (sim.ending && sim.ending->tellsEnd && sim.ending->endEventsTold < 2 && !sim.ending->finished(now) && !sim.ending->replacedAtMs) {
        sim.ending->replacedAtMs = now;
    }
    // A loaded cutscene starts with the first of its actors to animate.
    if (const auto& cutscene = world().cutscene(); cutscene && !cutscene->playing && cutscene->has(sim.id)) {
        startCutscene(now);
    }
    sim.handling = play.ikTarget;
    sim.animation = std::move(play);
    return std::nullopt;
}

// List 0x80: entry [entry] of my age's list of adult animations in the global group only, or of
// the grown-up one when my age's clip doesn't exist. A person is needed (error 0x4A).
// An entry without a kind is a carry pose when its clip has a target of type 2, otherwise a
// normal animation, as the game sorts it (AN-20).
std::uint8_t Execution::entryCategory(const std::string& name, std::uint8_t category) {
    namespace cat = content::animation_category;
    if (category != cat::kNoCategory || !world().animationCarries()) {
        return category;
    }
    return world().animationCarries()(name) ? cat::kCarry : cat::kNormal;
}

std::optional<std::string> Execution::specialAnimationName(const SimObject& sim, std::uint16_t entry, std::uint8_t* category) {
    if (!sim.isPerson()) {
        throw Stop{Outcome::Error, "not a person", "animation list 0x80"};
    }
    const auto [ageList, grownUpList] = animationLists(sim, content::animation_list::kAdult);
    auto named = [&](std::uint8_t list) -> std::optional<std::string> {
        const auto text = code_.dataName(kGlobalGroup, list, entry);
        if (!text || text->empty()) {
            return std::nullopt;
        }
        if (category != nullptr) {
            *category = content::animationCategory(*text);
        }
        return content::animationName(*text);
    };
    const auto& lengths = world().animationLengths();
    std::optional<std::string> name = named(ageList);
    if (ageList != grownUpList && (!name || (lengths && !lengths(*name)))) {
        if (auto adult = named(grownUpList); adult && (!lengths || lengths(*adult))) {
            return adult;
        }
    }
    return name;
}

// Animate Overlay (operands: see PlayingOverlay): lays the animation over the object the operands
// name and goes on at once. On a Sim the entry is looked up in the running tree's code: that Sim's
// age's list first, for the object list 0x86 the one Animate Object reads (see
// content::objectAnimationList), and the grown-up list when that entry names no animation. On any
// other object byte 9 is not read, except that list 0x80 is an error. The entry is that object's own,
// for the Sim in temp 5 with byte 15 flag 0x04 (see handOffClipText).
bool Execution::animateOverlay(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    SimObject& sim = me();
    const std::int16_t targetId = read(o[6], static_cast<std::uint16_t>(o[7] | o[8] << 8), f);
    SimObject* target = world().findIncludingRemoved(targetId);
    if (target == nullptr) {
        throw Stop{Outcome::Error, "could not find object reference", std::to_string(targetId)};
    }
    const auto entry = static_cast<std::uint16_t>(o[0] | o[1] << 8);
    const std::int16_t index = (o[2] & 0x04) ? slotAt(f.params, entry, "param") : static_cast<std::int16_t>(entry);
    const std::uint8_t list = o[9];
    std::optional<std::string> name;
    std::uint8_t category = content::animation_category::kNoCategory;
    constexpr std::uint8_t kForSimInTemp5 = 0x04, kRunningTreeCode = 0x40;
    const SimObject* listSim = (o[15] & kForSimInTemp5) ? &personInTemp5() : nullptr;
    if (list == kSpecialAnimationList) {
        name = specialAnimationName(target->isPerson() ? sim : *target, static_cast<std::uint16_t>(index), &category);
    } else if (!target->isPerson()) {
        const std::string text = handOffClipText((o[15] & kRunningTreeCode) ? f.codeOwner : target->group, listSim, static_cast<std::uint16_t>(index));
        category = content::animationCategory(text);
        name = content::animationName(text);
    } else if (list == content::animation_list::kSocial) {
        name = socialAnimation(f, *target, static_cast<std::uint16_t>(index));
    } else {
        std::uint16_t ageList = list, grownUpList = list;
        if (list == content::animation_list::kObject) {
            ageList = content::objectAnimationList(target->personData[kSpeciesPersonData], target->personData[kLifeStagePersonData]);
        } else {
            std::tie(ageList, grownUpList) = animationLists(*target, list);
        }
        name = animationEntry(f, ageList, static_cast<std::uint16_t>(index), ageList == grownUpList, &category);
        if (!name && ageList != grownUpList) {
            name = animationEntry(f, grownUpList, static_cast<std::uint16_t>(index), true, &category);
        }
    }
    if (!name || name->empty()) {
        throw Stop{Outcome::Error, "Animation name is empty string.", hex(list, 2) + " " + std::to_string(index)};
    }
    const std::int16_t speed = (o[2] & 0x02) ? thread_.temps[2] : static_cast<std::int8_t>(o[3]);
    if (speed == 0) {
        throw Stop{Outcome::Error, "Animation speed cannot be zero", ""};
    }
    PlayingOverlay overlay;
    overlay.plays = (o[2] & 0x20) ? thread_.temps[1] : 1;
    if (overlay.plays == 0 || overlay.plays < -1) {
        throw Stop{Outcome::Error, "Animate Overlay play count out of range", std::to_string(overlay.plays)};
    }
    const float weight = static_cast<float>(static_cast<std::int8_t>(o[10])) / 100.0f;
    overlay.weight = weight < 0 || weight > 1 ? 1.0f : weight;
    overlay.priority = std::min<std::uint8_t>(o[11], 4);
    overlay.blendsIn = (o[2] & 0x80) == 0;
    overlay.blendsOut = (o[2] & 0x40) == 0;
    overlay.name = *name;
    // Byte 15 bit 0x10 starts it where my last Animate Sim clip ends and bit 0x20 where that one began
    // fading out, as Animate Object's start bits do: a baby's powder clip on the changing table starts
    // with the changer's next one, so the baby never shows the pose under it in between.
    constexpr std::uint8_t kStartAtEnd = 0x10, kStartAtHandOver = 0x20;
    overlay.startMs = keptStart(sim, (o[15] & kStartAtEnd) != 0, (o[15] & kStartAtHandOver) != 0, world().clockMs(), world().eventClockMs());
    overlay.speed = static_cast<float>(speed) / 32.0f;
    overlay.pace.hurryRate = (o[12] & 0x01) ? 0.0f : 1.0f;
    overlay.flipped = (o[15] & 0x01) ? thread_.temps[3] != 0 : (o[2] & 0x01) != 0;
    overlay.category = entryCategory(overlay.name, category);
    overlay.eventTree = static_cast<std::uint16_t>(o[4] | o[5] << 8);
    overlay.codeOwner = f.codeOwner;
    overlay.stackObject = f.stackObjectId;
    if (o[15] & 0x08) {
        overlay.ikTarget = thread_.temps[6];
    }
    if (const auto& lengths = world().animationLengths()) {
        const auto ms = lengths(overlay.name);
        if (!ms) {
            // The game logs a missing animation and goes on, playing nothing.
            return true;
        }
        overlay.lengthMs = *ms / std::abs(overlay.speed) * std::max<std::int16_t>(overlay.plays, 1);
        if (o[2] & kStartsAtEvent) {
            skipToEvent(overlay, startAtEvent(world(), overlay.name, overlay.speed, thread_.temps[0]));
        }
        // It fades as an Animate Sim clip does, the fades shrunk to fit only when it plays a set number
        // of times.
        const AnimateFades fades = overlay.plays < 0 ? AnimateFades{overlay.blendsIn ? kAnimateFadeMs : 0.0f, overlay.blendsOut ? kAnimateFadeMs : 0.0f}
                                                     : animateFades(overlay.lengthMs, overlay.blendsIn, overlay.blendsOut);
        overlay.blendInMs = fades.inMs;
        overlay.blendOutMs = fades.outMs;
    }
    if (target->isPerson() && overlay.ikTarget != 0) {
        target->handling = overlay.ikTarget;
    }
    layOverlay(*target, std::move(overlay));
    return true;
}

void Execution::layOverlay(SimObject& sim, PlayingOverlay overlay) {
    constexpr std::size_t kMaxOverlays = 8;
    if (sim.overlays.size() >= kMaxOverlays) {
        diag::warnOnce("animation: more than 8 overlays at once drops the oldest");
        sim.overlays.erase(sim.overlays.begin());
    }
    overlay.serial = 0;
    sim.overlays.push_back(std::move(overlay));
}

// Animate Object's entry text from the code of `owner`, empty when there is none. With a Sim, the
// list for its age and species (see content::objectAnimationList) is tried in the object's own code
// and then its semi-global code, a non-human young or elder Sim's also as an adult's. Last comes the
// object list 0x86 of both.
std::string Execution::objectAnimationText(std::uint32_t owner, const SimObject* sim, std::uint16_t entry) {
    constexpr std::int16_t kAdultAge = 50, kOldestYoung = 18;
    const std::uint32_t semi = code_.semiGlobalGroup(owner);
    const std::int16_t species = sim ? sim->personData[kSpeciesPersonData] : std::int16_t{0};
    const std::int16_t age = sim ? sim->personData[kLifeStagePersonData] : kAdultAge;
    const bool asAdultToo = sim != nullptr && species != 0 && (age > kAdultAge || age <= kOldestYoung);
    std::vector<std::pair<std::uint32_t, std::uint16_t>> tries;
    for (const std::uint32_t group : {owner, semi}) {
        if (sim != nullptr) {
            tries.emplace_back(group, content::objectAnimationList(species, age));
            if (asAdultToo) {
                tries.emplace_back(group, content::objectAnimationList(species, kAdultAge));
            }
        }
    }
    tries.emplace_back(owner, content::animation_list::kObject);
    tries.emplace_back(semi, content::animation_list::kObject);
    for (const auto& [group, list] : tries) {
        if (group == 0) {
            continue;
        }
        if (auto text = code_.dataName(group, list, entry); text && !text->empty()) {
            return *text;
        }
    }
    return {};
}

const SimObject& Execution::personInTemp5() {
    const std::int16_t id = thread_.temps[5];
    const SimObject* sim = world().find(id);
    if (sim == nullptr) {
        throw Stop{Outcome::Error, "could not find object reference", std::to_string(id)};
    }
    if (!sim->isPerson()) {
        throw Stop{Outcome::Error, "Object referred to must be a person.", std::to_string(id)};
    }
    return *sim;
}

// The object's own code, then its semi-global. The list for the Sim's age comes before list 0x86.
std::string Execution::handOffClipText(std::uint32_t owner, const SimObject* sim, std::uint16_t entry) {
    for (const std::uint32_t group : {owner, code_.semiGlobalGroup(owner)}) {
        if (sim != nullptr) {
            const auto list = content::objectAnimationList(sim->personData[kSpeciesPersonData], sim->personData[kLifeStagePersonData]);
            if (auto text = code_.dataName(group, list, entry); text && !text->empty()) {
                return *text;
            }
        }
        if (auto text = code_.dataName(group, content::animation_list::kObject, entry); text && !text->empty()) {
            return *text;
        }
    }
    return {};
}

// Animate Object. Operands:
//   bytes 0-1  animation entry (byte 2 bit 0x04: the param it names)
//   byte 2     flags: 0x01 flipped, 0x02 speed from temp 2, 0x04 entry in a param, 0x10 start at the
//              clip's event numbered temp 0, 0x20 play count from temp 1, 0x40 no fade out, 0x80 no fade in
//   byte 3     speed, in 32nds (32 = as authored)
//   bytes 4-5  the tree told of the clip's events (0: none), from the running tree's code, run on
//              the object that plays it (see tellAnimateSimEvents)
//   byte 6, 7-8  the object that plays it (owner, data)
//   byte 10    more flags: 0x01 flipped if temp 3, 0x02 the entry is for the Sim in temp 5 (see
//              objectAnimationText), 0x04 start it where my last Animate Sim clip ends, 0x08 where
//              that one began fading out (each when within 140 ms of now), 0x20 the lists are the
//              running tree's code, not the object's, 0x80 not hurryable
// It plays once, or temp 1 times (-1: until Animate Stop, 0 or below -1 is an error), carries on at
// once and leaves the last pose. A missing clip plays nothing. Byte 10 flag 0x40 only
// refreshes the object's routing footprint as the clip ends. A Sim shows nothing yet (AN-23).
bool Execution::animateObject(const bhav::Instruction& in, Frame& f) {
    constexpr std::uint8_t kFlipFromTemp3 = 0x01, kForSimInTemp5 = 0x02, kRunningTreeCode = 0x20, kNotHurryable = 0x80,
                           kPlaysFromTemp1 = 0x20;
    const auto& o = in.operands;
    const std::int16_t targetId = read(o[6], static_cast<std::uint16_t>(o[7] | o[8] << 8), f);
    SimObject* target = world().findIncludingRemoved(targetId);
    if (target == nullptr) {
        throw Stop{Outcome::Error, "could not find object reference", std::to_string(targetId)};
    }
    if (target->isPerson()) {
        return true;
    }
    const auto entry = static_cast<std::uint16_t>(o[0] | o[1] << 8);
    const std::int16_t index = (o[2] & 0x04) ? slotAt(f.params, entry, "param") : static_cast<std::int16_t>(entry);
    const SimObject* sim = (o[10] & kForSimInTemp5) ? &personInTemp5() : nullptr;
    const std::string text = objectAnimationText((o[10] & kRunningTreeCode) ? f.codeOwner : target->group, sim,
                                                 static_cast<std::uint16_t>(index));
    if (content::animationCategory(text) == content::animation_category::kUnknownCategory) {
        throw Stop{Outcome::Error, "Invalid animation type specified in animation string", text};
    }
    const std::string name = content::animationName(text);
    if (name.empty()) {
        throw Stop{Outcome::Error, "Animation name is empty string.", std::to_string(index)};
    }
    const std::int16_t plays = (o[2] & kPlaysFromTemp1) ? thread_.temps[1] : std::int16_t{1};
    if (plays == 0 || plays < -1) {
        throw Stop{Outcome::Error, "Invalid number of loops", std::to_string(plays)};
    }
    const auto& lengths = world().animationLengths();
    if (lengths && !lengths(name)) {
        return true;
    }
    // Speed 0 holds the clip's first pose.
    const auto speed = (o[2] & 0x02) ? thread_.temps[2] : static_cast<std::int8_t>(o[3]);
    PlayingAnimation play;
    play.name = name;
    play.startMs = keptStart(me(), (o[10] & 0x04) != 0, (o[10] & 0x08) != 0, world().clockMs(), world().eventClockMs());
    play.speed = static_cast<float>(speed) / 32.0f;
    play.pace.hurryRate = (o[10] & kNotHurryable) ? 0.0f : 1.0f;
    play.flipped = (o[10] & kFlipFromTemp3) ? thread_.temps[3] != 0 : (o[2] & 0x01) != 0;
    play.loops = plays != 1;
    play.plays = plays;
    play.blendsIn = (o[2] & 0x80) == 0;
    play.blendsOut = (o[2] & 0x40) == 0;
    // Counted plays end after the last one. One played until Animate Stop ends when that gives it the
    // time it played.
    play.lengthMs = std::numeric_limits<float>::infinity();
    if (plays > 0 && speed != 0 && lengths) {
        if (const auto length = lengths(name)) {
            play.lengthMs = static_cast<float>(plays) * *length / std::abs(play.speed);
        }
    }
    if (o[2] & kStartsAtEvent) {
        skipToEvent(play, startAtEvent(world(), name, play.speed, thread_.temps[0]));
    }
    // It fades in and out as an Animate Sim clip does. One played until Animate Stop fades in once.
    const AnimateFades fades = plays < 0 ? AnimateFades{play.blendsIn ? kAnimateFadeMs : 0.0f, play.blendsOut ? kAnimateFadeMs : 0.0f}
                                         : animateFades(play.lengthMs, play.blendsIn, play.blendsOut);
    play.fades = true;
    play.fadeInMs = fades.inMs;
    play.fadeOutMs = fades.outMs;
    play.eventTree = static_cast<std::uint16_t>(o[4] | o[5] << 8);
    play.eventCodeOwner = f.codeOwner;
    play.eventStackObject = stackObject();
    // The kind its list entry gives it, an entry without one Normal (or Carry), as every Animate
    // Object clip of the game's saves has it.
    play.category = entryCategory(name, content::animationCategory(text));
    play.tellsEnd = true;
    play.skipsBlendingOut = !play.blendsOut;
    // The clip it replaces plays on under it until it ends or the new one crossfades it. The game
    // keeps each clip until it ends, so when the one replaced has already ended (a pose of no length),
    // an earlier clip still playing stays under the new one: a skill meter's level-up flip turns all
    // the way round under the fill poses that follow it.
    const bool keepEarlier = target->animation && target->animation->finished(play.startMs) && target->ending &&
                             std::isfinite(target->ending->lengthMs) && !target->ending->finished(play.startMs);
    if (target->animation && !keepEarlier) {
        target->loseClip(target->ending);
        target->ending = std::move(target->animation);
    } else {
        target->loseClip(target->animation);
    }
    target->animation = std::move(play);
    if (me().isPerson()) {
        me().handling = target->id;
    }
    return true;
}

// The layer a reach clip plays on, that of a Sim animation of medium priority.
constexpr int kReachLayer = 2;

// Animate Stop. Operands:
//   bytes 0-1  animation entry (byte 2 bit 0x04: the param it names), for stopping by name
//   byte 2     flags: 0x01 flipped, 0x02 blend out (233 ms), 0x20 short blend out (70 ms),
//              0x04 entry in a param, 0x08 flipped if temp 3, 0x10 on an object the list is for the
//              Sim in temp 5, 0x40 flipped or not
//   byte 3, 4-5  the object whose animations stop (owner, data)
//   byte 6     list, for stopping by name (0x80 named as Animate Overlay names it, an object's 0x86
//              its own, see handOffClipText)
//   byte 7     what stops: 0 by name, 1 overlays, 2 full-body animations, 3 all, 4-11 by category
//              (carry, idle, gesture, reaction, normal, facial, facial idle, receptivity, see
//              content::animationCategory and entryCategory)
//   byte 8     priority: 0 any, else layers 2p-2 and 2p-1
// Animations stop or start fading out at once, and the primitive carries on.
bool Execution::animateStop(const bhav::Instruction& in, Frame& f) {
    constexpr float kBlendMs = kAnimateFadeMs, kShortBlendMs = 70.0f;
    const auto& o = in.operands;
    const std::int16_t targetId = read(o[3], static_cast<std::uint16_t>(o[4] | o[5] << 8), f);
    SimObject* target = world().findIncludingRemoved(targetId);
    if (target == nullptr) {
        throw Stop{Outcome::Error, "could not find object reference", std::to_string(targetId)};
    }
    const bool flipped = (o[2] & 0x08) ? thread_.temps[3] != 0 : (o[2] & 0x01) != 0;
    const bool eitherFlip = (o[2] & 0x40) != 0;
    const float blendMs = (o[2] & 0x20) ? kShortBlendMs : (o[2] & 0x02) ? kBlendMs : 0.0f;
    const std::uint8_t kind = o[7];
    const std::uint8_t priority = o[8];
    std::optional<std::string> name;
    if (kind == 0) {
        const auto entry = static_cast<std::uint16_t>(o[0] | o[1] << 8);
        const std::int16_t index = (o[2] & 0x04) ? slotAt(f.params, entry, "param") : static_cast<std::int16_t>(entry);
        const std::uint8_t list = o[6];
        if (list == kSpecialAnimationList) {
            // Named as Animate Overlay names it, for me. Only a Sim's animations stop this way.
            if (!target->isPerson()) {
                throw Stop{Outcome::Error, "not a person", "animation list 0x80"};
            }
            name = specialAnimationName(me(), static_cast<std::uint16_t>(index), nullptr);
        } else if (list == content::animation_list::kSocial && target->isPerson()) {
            // Named as the start names it, for the Sim whose clips stop and its interaction's partner.
            name = socialAnimation(f, *target, static_cast<std::uint16_t>(index));
        } else if (list == content::animation_list::kObject && !target->isPerson()) {
            const SimObject* listSim = (o[2] & 0x10) ? &personInTemp5() : nullptr;
            if (const std::string text = handOffClipText(target->group, listSim, static_cast<std::uint16_t>(index)); !text.empty()) {
                name = content::animationName(text);
            }
        } else {
            const auto [ageList, grownUpList] = target->isPerson() ? animationLists(*target, list) : std::pair{list, list};
            // As for the start, an age's entry naming a clip the game doesn't have falls back to the
            // grown-up list, so a teen stops the adult clip it was given.
            name = animationEntry(f, ageList, static_cast<std::uint16_t>(index), ageList == grownUpList);
            if (!name && ageList != grownUpList) {
                name = animationEntry(f, grownUpList, static_cast<std::uint16_t>(index), true);
            }
        }
        if (!name) {
            return true;
        }
    }
    namespace cat = content::animation_category;
    constexpr std::uint8_t kCategories[] = {cat::kCarry, cat::kIdle, cat::kGesture, cat::kReaction, cat::kNormal,
                                            cat::kFacial, cat::kFacialIdle, cat::kReceptivity};
    constexpr std::uint8_t kFirstCategoryKind = 4;
    if (kind >= kFirstCategoryKind + std::size(kCategories)) {
        return true;
    }
    const std::uint8_t wanted = kind >= kFirstCategoryKind ? kCategories[kind - kFirstCategoryKind] : 0;
    const auto matches = [&](const std::string& animation, bool animationFlipped, int layer, std::uint8_t category) {
        if (kind >= kFirstCategoryKind && category != wanted) {
            return false;
        }
        if (priority != 0 && (layer & ~1) != 2 * priority - 2) {
            return false;
        }
        if (!eitherFlip && animationFlipped != flipped) {
            return false;
        }
        return kind != 0 || std::ranges::equal(animation, *name, [](char x, char y) {
                   return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
               });
    };
    const double now = world().eventClockMs();
    std::vector<PlayingOverlay> killed;
    if (kind == 0 || kind == 1 || kind == 3 || kind >= kFirstCategoryKind) {
        constexpr int kOverlayLayers[] = {1, 3, 5, 7, 0};
        for (auto it = target->overlays.begin(); it != target->overlays.end();) {
            if (it->stopped || !matches(it->name, it->flipped, kOverlayLayers[std::min<std::uint8_t>(it->priority, 4)], it->category)) {
                ++it;
                continue;
            }
            if (blendMs <= 0) {
                if (it->eventTree != 0) {
                    killed.push_back(std::move(*it));
                }
                it = target->overlays.erase(it);
                continue;
            }
            stopOverlay(*it, now, blendMs);
            ++it;
        }
    }
    if ((kind == 0 || kind == 2 || kind == 3 || kind >= kFirstCategoryKind) && target->animation &&
        matches(target->animation->name, target->animation->flipped, target->animation->layer, target->animation->category)) {
        target->animation->lengthMs = stoppedLength(*target->animation, now);
        target->animation->endEventsTold = 2;
    }
    if ((kind == 0 || kind == 2 || kind == 3 || kind >= kFirstCategoryKind) && blendMs <= 0 && target->ending &&
        matches(target->ending->name, target->ending->flipped, target->ending->layer, target->ending->category)) {
        target->ending.reset();
    }
    if (kind == 0 || kind == 2 || kind == 3 || kind >= kFirstCategoryKind) {
        // A reach whose clip has stopped before its event 0 moves nothing, and one past it tells nothing more.
        std::erase_if(target->leftReaches, [&](const Reaching& reach) {
            return (reach.transferred || reach.transferMs > now + blendMs) && matches(reach.clip, reach.flipped, kReachLayer, PlayingAnimation{}.category);
        });
    }
    for (const PlayingOverlay& overlay : killed) {
        tellKilled(targetId, overlay, now);
    }
    return true;
}

// After a tree run at once on `object`'s stack. One that waits or fails has the object reset, and one that
// doesn't exist is only false. `what` names the tree in the error when the engine can't run it.
void Execution::endRunAtOnce(SimObject& object, const RunResult& r, const std::string& what) const {
    if (r.outcome == Outcome::MissingCode && r.group == 0) {
        return;
    }
    switch (r.outcome) {
    case Outcome::True:
    case Outcome::False:
        return;
    case Outcome::Unsupported:
    case Outcome::MissingCode:
        throw Stop{r.outcome, what + ": " + r.reason, r.detail};
    default:
        object.failedRun = FailedRun{r.outcome == Outcome::Sleeping ? kCheckTreeBlocked : r.detail.empty() ? r.reason : r.reason + " " + r.detail, false,
                                     r.group, r.instance, r.pc};
    }
}

// An overlay ended at once tells its event tree -1, so the standing idle's tree knows to start it again.
void Execution::tellKilled(std::int16_t objectId, const PlayingOverlay& overlay, double now) {
    SimObject* object = world().find(objectId);
    if (object == nullptr) {
        return;
    }
    const double played = overlay.lengthMs > 0 ? 100.0 * (now - overlay.startMs) / overlay.lengthMs : 100.0;
    const std::array<std::int16_t, 5> args{kKilledEvent, overlay.stackObject, static_cast<std::int16_t>(std::clamp(played, 0.0, 100.0)),
                                           playsLeft(world(), overlay, now), 1};
    auto& temps = object == me_ ? thread_.temps : object->thread.temps;
    const auto before = temps;
    const RunResult r = object == me_ ? runOnMe(overlay.codeOwner, overlay.eventTree, overlay.stackObject, args)
                                      : runOnObject(*object, overlay.codeOwner, overlay.eventTree, overlay.stackObject, args);
    if (world().find(objectId) == object) {
        temps = before;
        if (r.outcome != Outcome::MissingCode) {
            endRunAtOnce(*object, r, "overlay event tree");
        }
    }
}

std::optional<World::SlotBonePlace> Execution::slotBoneNow(const SimObject* container, std::int16_t slot) {
    const ObjectType* type = container != nullptr && world().slotBones() ? code_.objectType(container->definition.guid()) : nullptr;
    if (type == nullptr || slot < 0 || static_cast<std::size_t>(slot) >= type->containerSlotEntries.size() ||
        !isBoneSlot(type->containerSlotEntries[static_cast<std::size_t>(slot)])) {
        return std::nullopt;
    }
    return world().slotBones()(*container, slot);
}

// Reach/Put (Sims only). Operands:
//   byte 3, 4-5  the object (owner, data): what to grab, or a put's target
//   byte 6       a put's target slot, or with flag bit 0 my temp 0
//   byte 9       flags: bit 0 see above, bit 1 the hand from temp 3 (non-zero: hand 1), bit 0x04
//                the object's clip is the one for my age (see handOffClipText), bit 0x08 the
//                reach clip's entry from byte 15, bit 0x10 the object's clip is
//                "o-generic-resetToZero-pose" instead of bytes 13-14
//   byte 10      0 grab into my hand, 1 put what I hold into the target's slot, 2 put it on the floor
//   bytes 13-14  the entry of the moved object's animation list (0x86) it plays as it changes hands
//   byte 15      with byte 9 bit 0x08, the reach clip's entry (a chess move's corner of the board)
// Grabbing what that hand holds is true at once, putting with an empty hand false. Otherwise I play
// STR# 0x92's clip for the height (floor, coffee table, table, counter), reach (over 0.8 tiles) and
// grab or put, the object changes hands at event 0 (see handOver), and it is true when the
// clip ends. It is false as soon as an object the reach needs is deleted. Bytes 11-12 name the grasp and carry poses laid over it (see playReachStages).
// Not yet: a floor put's placement test (PR-29).
Execution::ReachStep Execution::reachPut(const bhav::Instruction& in, Frame& f) {
    constexpr std::size_t kContainerField = 2, kSlotField = 3;
    constexpr std::uint8_t kReachList = 0x92;
    constexpr float kFarReach = 0.8f;
    SimObject& sim = me();
    if (!sim.isPerson()) {
        throw Stop{Outcome::Error, "Reach/Put on an object that is not a person", ""};
    }
    const std::size_t frame = thread_.frames.size() - 1;
    const double now = world().clockMs();
    if (sim.reaching && !(sim.reaching->frame == frame && sim.reaching->group == f.group && sim.reaching->tree == f.instance &&
                          sim.reaching->pc == f.pc)) {
        sim.reaching.reset();
    }
    if (sim.reaching) {
        if (sim.reaching->lost) {
            sim.reaching.reset();
            return ReachStep{ReachStep::Kind::Done, false};
        }
        while (const auto event = nextReachEvent(*sim.reaching)) {
            const Reaching told = *sim.reaching;
            if (!tellReachEvent(sim, told, *event)) {
                sim.reaching.reset();
                return ReachStep{ReachStep::Kind::Done, false};
            }
            if (!sim.reaching) {
                return ReachStep{ReachStep::Kind::Done, true};
            }
        }
        if (now < sim.reaching->endMs) {
            return ReachStep{ReachStep::Kind::Wait};
        }
        sim.reaching.reset();
        return ReachStep{ReachStep::Kind::Done, true};
    }
    const auto& o = in.operands;
    const std::uint8_t flags = o[9];
    const auto mode = static_cast<Reaching::Mode>(o[10] <= 2 ? o[10] : 0);
    const std::int16_t hand = (flags & 0x02) ? (thread_.temps[3] != 0 ? 1 : 0) : 0;
    const std::int16_t id = read(o[3], static_cast<std::uint16_t>(o[4] | o[5] << 8), f);
    SimObject* target = world().findIncludingRemoved(id);
    if (mode != Reaching::Mode::PutOnFloor && target == nullptr) {
        throw Stop{Outcome::Error, "could not find object reference", std::to_string(id)};
    }
    if (static_cast<std::size_t>(hand) >= sim.slots.size()) {
        throw Stop{Outcome::Error, "the Sim has no such hand slot", std::to_string(hand)};
    }
    Reaching reach{frame, f.group, f.instance, f.pc, mode};
    reach.stackObject = f.stackObjectId;
    // The reach is measured from me to where the object is, or to the slot it goes in: a glass on a
    // tray on a bar is as high as the bar's slot holds the tray. A slot at a bone is measured to where
    // the bone is drawn now, a Sim's hand among them. A floor put is measured to the spot it goes on.
    const HeldPlace mine = heldPlace(world(), code_, sim);
    HeldPlace there = mine;
    std::optional<World::SlotBonePlace> bone;
    if (mode == Reaching::Mode::Grab) {
        if (target->data[kContainerField] == sim.id && target->data[kSlotField] == hand) {
            return ReachStep{ReachStep::Kind::Done, true};
        }
        reach.object = target->id;
        reach.slot = hand;
        reach.source = std::max<std::int16_t>(target->data[kContainerField], 0);
        there = heldPlace(world(), code_, *target);
        bone = slotBoneNow(world().find(reach.source), target->data[kSlotField]);
    } else {
        reach.object = sim.slots[static_cast<std::size_t>(hand)];
        if (reach.object == 0 || world().find(reach.object) == nullptr) {
            return ReachStep{ReachStep::Kind::Done, false};
        }
        if (mode == Reaching::Mode::Put) {
            reach.container = target->id;
            reach.slot = (flags & 0x01) ? thread_.temps[0] : static_cast<std::int16_t>(o[6]);
            if (reach.slot < 0 || static_cast<std::size_t>(reach.slot) >= target->slots.size()) {
                throw Stop{Outcome::Error, "bad slot number", std::to_string(reach.slot)};
            }
            there = slotPlace(world(), code_, *target, reach.slot);
            bone = slotBoneNow(target, reach.slot);
        } else {
            const FloorSpot spot = floorSpot(sim, *world().find(reach.object));
            there = {fixedTiles(spot.x), fixedTiles(spot.y), 0};
        }
    }
    if (bone) {
        there = {fixedTiles(bone->x), fixedTiles(bone->y), bone->height};
    }
    // A bone's height already has the stage its object stands on in it.
    const auto floorAt = [&](const HeldPlace& at, std::int32_t level, bool withStage) {
        const float x = static_cast<float>(at.x) / 65536.0f, y = static_cast<float>(at.y) / 65536.0f;
        return world().floorHeightAt(x, y, level) + (withStage ? world().standingLift(level - 1, y, x) : 0.0f);
    };
    const std::int32_t thereLevel = mode == Reaching::Mode::PutOnFloor ? sim.level : target->level;
    const float height = there.height + floorAt(there, thereLevel, !bone) - mine.height - floorAt(mine, sim.level, true);
    const float distance = std::hypot(static_cast<float>(there.x - mine.x) / 65536.0f, static_cast<float>(there.y - mine.y) / 65536.0f);
    const int band = height < 0.4f ? 0 : height < 0.7f ? 1 : height < 0.9f ? 2 : 3;
    constexpr std::uint8_t kEntryFlag = 0x08;
    const auto entry = (flags & kEntryFlag) ? static_cast<std::uint16_t>(o[15])
                                            : static_cast<std::uint16_t>(band + (distance > kFarReach ? 4 : 0) + (mode != Reaching::Mode::Grab ? 8 : 0));
    // The reach clip comes from the container's code, its semi-global code, then the global list: a
    // chessboard holds the moves of its pieces. A floor put has no container. The moved object's own
    // list (a book's a2o-table-book-get, which has no event 0) is never used.
    const SimObject* container = mode == Reaching::Mode::Put ? target
                                 : mode == Reaching::Mode::Grab && target->data[kContainerField] > 0 ? world().find(target->data[kContainerField])
                                                                                                    : nullptr;
    const std::uint32_t containerGroup = container != nullptr ? container->group : 0;
    std::optional<std::string> clip;
    for (const auto group : {containerGroup, containerGroup != 0 ? code_.semiGlobalGroup(containerGroup) : 0u, kGlobalGroup}) {
        if (group == 0) {
            continue;
        }
        if (const auto text = code_.dataName(group, kReachList, entry); text && !text->empty()) {
            clip = content::animationName(*text);
            break;
        }
    }
    const auto& lengths = world().animationLengths();
    const auto& events = world().animationEventTime();
    if (clip) {
        clip = clipForAge(sim, *clip);
    }
    const auto length = clip && lengths ? lengths(*clip) : std::nullopt;
    if (!length) {
        throw Stop{Outcome::Error, "Missing reach animation", clip.value_or(std::to_string(entry))};
    }
    const auto event = events ? events(*clip, 0) : std::nullopt;
    if (!event) {
        throw Stop{Outcome::Error, "Reach animation does not contain event 0", *clip};
    }
    reach.startMs = now;
    reach.transferMs = now + *event;
    reach.endMs = now + *length;
    reach.clip = *clip;
    reach.flipped = hand != 0;
    // The object's clip is named now and played at the hand-off: a tray set down drops its carry pose.
    constexpr std::uint8_t kForMyAgeFlag = 0x04, kResetClipFlag = 0x10;
    if (const SimObject* moved = world().find(reach.object); moved != nullptr) {
        const std::string text = (flags & kResetClipFlag) ? std::string("o-generic-resettozero-pose")
                                                          : handOffClipText(moved->group, (flags & kForMyAgeFlag) ? &sim : nullptr,
                                                                            static_cast<std::uint16_t>(o[13] | o[14] << 8));
        reach.objectClip = content::animationName(text);
    }
    // It plays as a Sim animation of medium priority, fading in and out over the blend time each, or
    // over half its length each when it is shorter than both.
    constexpr float kReachFadeMs = kAnimateFadeMs;
    PlayingAnimation play;
    play.name = *clip;
    play.startMs = now;
    play.lengthMs = *length;
    // A reach with the left hand plays its clip mirrored, as its grasp and carry stages are.
    play.flipped = hand != 0;
    play.layer = kReachLayer;
    play.fades = true;
    play.fadeInMs = play.fadeOutMs = std::min(kReachFadeMs, *length / 2);
    play.frame = frame;
    play.group = f.group;
    play.tree = f.instance;
    play.pc = f.pc;
    // The hand reaches for the object grabbed, or for where the held one goes: the target's slot,
    // or the floor spot reachTransfer puts it on. The hand's target doesn't turn with that spot. It
    // faces the way I face now, turned by the reach clip's root turn (see PlayingAnimation::IkObject).
    PlayingAnimation::IkObject ik;
    ik.heading = sim.heading ? *sim.heading : compassHeading(sim.data[kDirectionField]);
    ik.height = there.height;
    ik.x = static_cast<float>(there.x) / 65536.0f;
    ik.y = static_cast<float>(there.y) / 65536.0f;
    ik.level = static_cast<std::int16_t>(thereLevel);
    if (bone) {
        ik.tilt = bone->tilt;
    }
    play.ikObject = ik;
    sim.animation = std::move(play);
    sim.lastClip.reset();
    sim.lastStarted = *clip;
    sim.reaching = reach;
    const SimObject* named = mode == Reaching::Mode::Grab ? target : world().find(reach.object);
    if (named != nullptr) {
        playReachStages(sim, *named, mode == Reaching::Mode::Grab, hand != 0, static_cast<std::uint16_t>(o[11] | o[12] << 8), *length, *event,
                        (flags & 0x08) != 0, now);
    }
    return ReachStep{ReachStep::Kind::Wait};
}

// The next event of the reach clip that has come, which then counts as passed. Event 0 is the hand-off,
// which comes once, even when the world knows no events of the clip.
std::optional<Execution::ReachEvent> Execution::nextReachEvent(Reaching& reach) {
    static const std::vector<AnimationEvent> kNone;
    const auto& list = world().animationEvents();
    const std::vector<AnimationEvent>& events = list && !reach.clip.empty() ? list(reach.clip) : kNone;
    constexpr std::size_t kMostEvents = 64;  // more in one clip is a broken file
    const std::size_t count = std::min(events.size(), kMostEvents);
    const double now = world().clockMs();
    while (true) {
        const AnimationEvent* event = reach.eventsPassed < count ? &events[reach.eventsPassed] : nullptr;
        const double at = event != nullptr ? reach.startMs + event->timeMs : 0;
        const bool handOff = event == nullptr || at > reach.transferMs || (event->sound.empty() && event->id == 0);
        if (!reach.transferred && handOff && now >= reach.transferMs) {
            reach.transferred = true;
            return ReachEvent{0, reach.transferMs};
        }
        if (event == nullptr || now < at) {
            return std::nullopt;
        }
        ++reach.eventsPassed;
        if (event->sound.empty() && event->id != 0) {
            return ReachEvent{static_cast<std::int16_t>(event->id), at};
        }
    }
}

// Every numbered event of the reach clip goes to the container's "CT - Reach - Events", with the
// container (the one grabbed from or put into, none on the floor) as stack object. That is how a child
// steps up on a stool at a counter. False when the object could not change hands at event 0.
bool Execution::tellReachEvent(SimObject& sim, const Reaching& reach, const ReachEvent& event) {
    if (event.number == 0) {
        return handOver(sim, reach, event);
    }
    struct EventClock {
        World& world;
        ~EventClock() { world.setEventClock(std::nullopt); }
    } const clock{world()};
    world().setEventClock(std::min(event.atMs, world().clockMs()));
    runReachTree(reach.mode == Reaching::Mode::Grab ? reach.source : reach.container, "CT - Reach - Events", reach, event);
    return true;
}

// What happens at the reach clip's event 0. False when the object could not change hands. Worked or not,
// "CT - Reach - Events" runs first, then the moved object's "CT - Grab" after a grab that worked, else
// its "CT - Put". This is how a serving bowl's hidden portion shows as a Sim takes it.
bool Execution::handOver(SimObject& sim, const Reaching& reach, const ReachEvent& event) {
    const bool moved = reachTransfer(sim, reach);
    runReachTree(reach.mode == Reaching::Mode::Grab ? reach.source : reach.container, "CT - Reach - Events", reach, event);
    runReachTree(reach.object, moved && reach.mode == Reaching::Mode::Grab ? "CT - Grab" : "CT - Put", reach, event);
    if (moved) {
        playHandOffClip(reach);
    }
    return moved;
}

// Runs a tree by name at once on my stack, in the code of object `id` with it as stack object. The tree
// gets the event, the stack object of the tree that ran Reach/Put, how much of the reach clip has played
// in percent, its plays left (always 1) and whether it was stopped. A name the code doesn't have runs
// nothing.
void Execution::runReachTree(std::int16_t id, const char* name, const Reaching& reach, const ReachEvent& event) {
    constexpr std::size_t kSavedTemps = 8;
    const SimObject* owner = id > 0 ? world().find(id) : nullptr;
    if (owner == nullptr || owner->removed) {
        return;
    }
    const double length = reach.endMs - reach.startMs;
    const double percent = length > 0 ? std::clamp(100.0 * (event.atMs - reach.startMs) / length, 0.0, 100.0) : 100.0;
    const std::array<std::int16_t, 5> args{event.number, reach.stackObject, static_cast<std::int16_t>(percent), 1, 0};
    const std::uint32_t group = owner->group;
    for (const std::uint32_t inGroup : {group, code_.semiGlobalGroup(group), kGlobalGroup}) {
        const auto tree = inGroup != 0 ? code_.behaviorByName(inGroup, name) : std::nullopt;
        if (!tree) {
            continue;
        }
        // The game keeps my first eight temps across the run.
        std::array<std::int16_t, kSavedTemps> temps{};
        std::copy_n(thread_.temps.begin(), kSavedTemps, temps.begin());
        const RunResult r = runOnMe(group, *tree, id, args);
        std::copy_n(temps.begin(), kSavedTemps, thread_.temps.begin());
        endRunAtOnce(me(), r, name);
        return;
    }
}

// The clip a reach names for the object it moves starts on that object as it changes hands and
// replaces the object's own clip. It plays once with Animate Object's usual fades. A pose of no
// length is taken at once, while the game fades it in. A clip the game doesn't have plays nothing.
void Execution::playHandOffClip(const Reaching& reach) {
    SimObject* object = world().find(reach.object);
    const auto& lengths = world().animationLengths();
    const auto length = lengths && !reach.objectClip.empty() ? lengths(reach.objectClip) : std::nullopt;
    if (object == nullptr || !length) {
        return;
    }
    PlayingAnimation play;
    play.name = reach.objectClip;
    play.startMs = world().eventClockMs();
    play.speed = 1;
    play.lengthMs = *length;
    const AnimateFades fades = animateFades(play.lengthMs, play.blendsIn, play.blendsOut);
    play.fades = true;
    play.fadeInMs = fades.inMs;
    play.fadeOutMs = fades.outMs;
    if (object->animation) {
        object->loseClip(object->ending);
        object->ending = std::move(object->animation);
    }
    object->animation = std::move(play);
}

// The object takes "o-generic-resetToZero-pose" at once in place of its own clip, its joints back at
// rest with no fade: Snap Into's reset flag lays a served bowl flat as it goes from the hand to the
// table. The game adds the reset pose beside the object's clips and stops none, so a clip played until
// stopped plays on: the plumbob turns on as it snaps into the selected Sim's head. The engine holds one
// clip per object, so such a clip keeps it. The game does the same to a Sim, while here
// a Sim keeps its clips.
void Execution::resetObjectPose(SimObject& object) {
    static const std::string kResetPose = "o-generic-resettozero-pose";
    const auto& lengths = world().animationLengths();
    const auto length = lengths ? lengths(kResetPose) : std::nullopt;
    if (object.isPerson() || !length || (object.animation && !std::isfinite(object.animation->lengthMs))) {
        return;
    }
    PlayingAnimation play;
    play.name = kResetPose;
    play.startMs = world().eventClockMs();
    play.speed = 1;
    play.lengthMs = *length;
    play.fades = false;
    object.loseClip(object.ending);
    object.loseClip(object.animation);
    object.animation = std::move(play);
}

// When the game has none of the names, the first comes back, and it has no length.
std::string Execution::clipForAge(const SimObject& sim, std::string_view clip) const {
    const auto names = content::objectClipNames(clip, {sim.personData[kSpeciesPersonData], sim.personData[kLifeStagePersonData]});
    const auto& lengths = world_->animationLengths();
    const auto found = std::ranges::find_if(names, [&](const std::string& name) { return lengths && lengths(name); });
    return found != names.end() ? *found : names.front();
}

// The overlays Reach/Put lays over its reach clip (`length` ms, event at `event` ms), from the
// object's STR# 0x81 entry bytes 11-12 pick: "grasp,carry". A grab fades the grasp in towards the
// event, then crossfades it into the carry pose, which stays until Animate Stop or a put. A put plays
// the grasp around the event and fades out that hand's carry poses, and the grasp's hand target holds
// the object level until the grasp fades. The second hand is mirrored.
//
// The grasp's "-iktransjig" clip leads the hand from the reach clip's general spot over the object to
// where the hand grips it, and back out after the event. The higher the grip, the sooner it starts,
// unless the script names the reach clip itself (`namedClip`), which starts as late as for a low one.
void Execution::playReachStages(SimObject& sim, const SimObject& object, bool grab, bool flipped, std::uint16_t entry, float length,
                     float event, bool namedClip, double now) {
    constexpr std::uint8_t kStageList = 0x81;
    constexpr float kBlendMs = kAnimateFadeMs;
    namespace cat = content::animation_category;
    if (!grab) {
        for (auto& overlay : sim.overlays) {
            if (!overlay.stopped && overlay.category == cat::kCarry && overlay.flipped == flipped) {
                stopOverlay(overlay, now, kBlendMs);
            }
        }
    }
    std::optional<std::string> text;
    const std::uint8_t ageList = animationLists(sim, kStageList).first;
    for (const auto list : {ageList, kStageList}) {
        for (const auto group : {object.group, code_.semiGlobalGroup(object.group)}) {
            if (!text || text->empty()) {
                text = code_.dataName(group, list, entry);
            }
        }
    }
    if (!text || text->empty()) {
        return;
    }
    const auto comma = text->find(',');
    const std::string first = text->substr(0, comma);
    const std::string second = comma == std::string::npos ? std::string() : text->substr(comma + 1);
    const auto& lengths = world().animationLengths();
    // The game hands every stage the reach's target. Here the grasps take it, so the hand holds to
    // the object grabbed or to where the held one goes (a plate stays level as it is set down). A
    // carry pose has no target.
    const auto reachObject = sim.animation ? sim.animation->ikObject : std::nullopt;
    const auto lay = [&](const std::string& entryText, std::uint8_t category, std::uint8_t priority, float startMs, float inMs,
                         float outMs, std::optional<float> envelopeMs, bool onTarget) {
        const std::string entryClip = content::animationName(entryText);
        const std::string name = clipForAge(sim, entryClip);
        if (entryClip.empty() || (lengths && !lengths(name))) {
            return;  // the game skips a stage whose clip is missing
        }
        PlayingOverlay overlay;
        overlay.name = name;
        overlay.startMs = now + startMs;
        overlay.plays = envelopeMs ? 1 : -1;
        overlay.lengthMs = envelopeMs.value_or(0.0f);
        overlay.priority = priority;
        overlay.flipped = flipped;
        overlay.category = entryCategory(name, category);
        overlay.blendInMs = std::max(0.0f, inMs);
        overlay.blendOutMs = std::max(0.0f, outMs);
        overlay.blendsOut = envelopeMs.has_value();
        if (onTarget) {
            overlay.ikObject = reachObject;
        }
        layOverlay(sim, std::move(overlay));
    };
    const std::string grip = std::string(content::animationName(first)) + "-iktransjig";
    // Without an object to reach for, the hand would go to the Sim's own feet.
    if (reachObject && world().gripHeight()) {
        constexpr float kUsualHeight = 0.125f, kMostExtra = 0.2f;    // tiles
        constexpr float kLeastShare = 0.17f, kSharePerTile = 1.65f;  // of the time to and from the event
        constexpr float kHoldMs = 25.0f;                             // held in full this long before and after the event
        const float over = world().gripHeight()(clipForAge(sim, grip)).value_or(0.0f) - kUsualHeight;
        const float share = kLeastShare + kSharePerTile * (namedClip ? 0.0f : std::clamp(over, 0.0f, kMostExtra));
        // Only a mod's clip is short enough for these to be under 0.
        const float in = std::max(0.0f, share * event - kHoldMs), out = std::max(0.0f, share * (length - event) - kHoldMs);
        lay(grip, cat::kNormal, 1, (1.0f - share) * event, in, out, in + out + 2 * kHoldMs, true);
    }
    const std::uint8_t graspCategory = content::animationCategory(first);
    if (grab) {
        // The grasp from 0.6 of the way to the event until the carry has taken over.
        const bool carries = !second.empty();
        const float start = 0.6f * event, in = 0.4f * event - 50.0f;
        const float envelope = length - start - (carries ? kBlendMs : 0.0f);
        const float out = in + kBlendMs + 50.0f > envelope ? envelope - in - 25.0f : kBlendMs;
        if (envelope > 0) {
            lay(first, graspCategory, 1, start, in, out, envelope, true);
        }
        if (carries) {
            const std::uint8_t tagged = content::animationCategory(second);
            lay(second, tagged == cat::kNoCategory ? cat::kCarry : tagged, 2, length - 2 * kBlendMs, kBlendMs, 0, std::nullopt, false);
        }
    } else {
        // The grasp from the start until a while after the event.
        float out = 0.23f * (length - event), in = kBlendMs;
        const float envelope = event + out;
        if (out + kBlendMs > envelope) {
            in = out = envelope / 2;
        }
        if (envelope > 0) {
            lay(first, graspCategory, 1, 0, in, out, envelope, true);
        }
    }
}

// Where Reach/Put puts a held object on the floor: the middle of the tile 0.7 tiles in front of
// the Sim, facing back at it. Facing rule 0x17 n above 0 turns it one step on when the direction
// isn't a multiple of n.
Execution::FloorSpot Execution::floorSpot(const SimObject& sim, const SimObject& object) {
    const float heading = sim.heading ? *sim.heading : compassHeading(sim.data[kDirectionField]);
    FloorSpot spot;
    spot.x = std::floor(static_cast<float>(sim.x) / 65536.0f + 0.7f * std::cos(heading)) + 0.5f;
    spot.y = std::floor(static_cast<float>(sim.y) / 65536.0f - 0.7f * std::sin(heading)) + 0.5f;
    int facing = compassDirection(heading) - 4;
    const std::int16_t rule = object.data[kFacingRuleField];
    if (rule != 0 && facing % rule != 0) {
        ++facing;
    }
    spot.facing = static_cast<std::int16_t>(facing & 7);
    return spot;
}

// The object changes hands at the reach clip's event 0. False when it can't (it is gone, or
// the slot it should go into is taken).
bool Execution::reachTransfer(SimObject& sim, const Reaching& reach) {
    SimObject* object = world().find(reach.object);
    if (object == nullptr || object->removed) {
        return false;
    }
    if (reach.mode == Reaching::Mode::PutOnFloor) {
        // Only that one spot is tried. When the placement test fails, the object stays in hand.
        const FloorSpot spot = floorSpot(sim, *object);
        const float x = spot.x, y = spot.y;
        if (!(x >= 0 && y >= 0 && x < 256 && y < 256)) {
            return false;
        }
        if (const auto& fits = world().objectFits(); fits && !fits(*object, x, y, sim.level, spot.facing)) {
            return false;
        }
        // The game turns the object while it is still in hand, running its Placement, then puts it
        // at the spot (see putAtSpot).
        object->data[kDirectionField] = spot.facing;
        object->heading.reset();
        if (object->definition.field(objd::field::kMultiTileMasterId) == 0) {
            runPlacement(*object);
        }
        putAtSpot(*object, SnapTarget{static_cast<std::int32_t>(std::lround(x * 65536.0f)), static_cast<std::int32_t>(std::lround(y * 65536.0f)),
                                      sim.level, std::nullopt});
        return true;
    }
    SimObject* container = reach.mode == Reaching::Mode::Grab ? &sim : world().find(reach.container);
    if (container == nullptr || container->removed || static_cast<std::size_t>(reach.slot) >= container->slots.size()) {
        return false;
    }
    const std::int16_t held = container->slots[static_cast<std::size_t>(reach.slot)];
    if (held != 0 && held != object->id) {
        return false;
    }
    putIntoSlot(*object, *container, reach.slot);
    return true;
}

namespace {

// A save names a look's code by this type, as the object may be gone by then.
std::uint32_t codeTypeAtHand(const World& world, const SimObject& sim, const Frame& f) {
    for (const std::int16_t id : {f.stackObjectId, sim.running ? sim.running->object : std::int16_t{0}, sim.id}) {
        const SimObject* object = world.find(id);
        if (object != nullptr && object->group == f.codeOwner) {
            return object->definition.guid();
        }
    }
    return 0;
}

} // namespace

// Look At (0x6E) turns the Sim's head toward an object, a slot of it or the camera, or with STOP
// turns it back. It carries on at once (see LookController). It is false and starts nothing when the
// object is in another room, unless byte 0 flag 0x20 ignores rooms, and when the head can't turn all
// the way to it, unless flag 0x40 ignores that. A 26th call at one moment is an error. STOP never reads
// its target, so a STOP may name a variable that doesn't exist, as the chessboard's Practice/Join does
// with local 3 in a tree of 2 locals.
bool Execution::lookAt(const bhav::Instruction& in, Frame& f) {
    constexpr float kRadiansPerDegree = 3.14159265358979f / 180;
    // What the latest looks look at, enough for the ones the controller may still tell of.
    constexpr std::size_t kKeptLooks = 8;
    constexpr int kMostCallsAtOnce = 25;
    const LookAtOperands o = lookAtOperands(in.operands);
    SimObject& sim = me();
    const double now = world().clockMs();
    sim.lookCalls = std::exchange(sim.lookCallsAtMs, now) == now ? sim.lookCalls + 1 : 1;
    if (sim.lookCalls > kMostCallsAtOnce) {
        throw Stop{Outcome::Error, "too many Look At calls at once", std::to_string(sim.lookCalls)};
    }
    const bool camera = (o.flags & 0x80) != 0;
    std::int16_t target = -1;
    if (!camera && !(o.flags & 0x01)) {
        target = read(o.owner, o.data, f);
        if (world().findIncludingRemoved(target) == nullptr) {
            throw Stop{Outcome::Error, "could not find object reference", std::to_string(target)};
        }
    }
    const float towards = (o.flags & 0x08) ? static_cast<float>(thread_.temps[1]) : static_cast<float>(o.towards) * 2;
    if (!(towards > 0)) {
        throw Stop{Outcome::Error, "Look At turn speed must be above 0", std::to_string(towards)};
    }
    const float away = (o.flags2 & 0x02)   ? static_cast<float>(thread_.temps[1])
                       : (o.flags2 & 0x01) ? static_cast<float>(thread_.temps[2])
                                           : static_cast<float>(o.away) * 2;
    if (!(away > 0)) {
        throw Stop{Outcome::Error, "Look At turn speed must be above 0", std::to_string(away)};
    }
    if (!sim.isPerson()) {
        throw Stop{Outcome::Error, "not a person", "Look At"};
    }
    if (o.flags & 0x01) {
        sim.look.stop(now, away * kRadiansPerDegree);
        return true;
    }
    const bool checksRoom = (o.flags & 0x20) == 0;
    const SimObject* seen = checksRoom && !camera ? world().findIncludingRemoved(target) : nullptr;
    if (seen != nullptr && seen->data[kRoomDataField] != sim.data[kRoomDataField]) {
        return false;
    }
    LookTarget aim{0, target, o.pointKind, o.slot, checksRoom, o.eventTree, f.codeOwner, f.stackObjectId, codeTypeAtHand(world(), sim, f)};
    constexpr std::uint8_t kIgnoresCone = 0x40;
    if (const auto& reach = world().lookReach(); reach && !(o.flags & kIgnoresCone) && !reach(sim, aim).value_or(true)) {
        return false;
    }
    LookRequest r;
    r.id = ++sim.looksStarted;
    r.startMs = now;
    r.towards = towards * kRadiansPerDegree;
    r.away = away * kRadiansPerDegree;
    const std::int16_t duration = (o.flags & 0x10) ? thread_.temps[0] : o.duration;
    r.forever = duration == -1;
    r.remainingMs = r.forever ? 0.0f : static_cast<float>(duration);
    r.holdMs = r.remainingMs;
    r.noEarlyExit = (o.flags & 0x02) != 0;
    r.spine = (o.flags & 0x04) != 0;
    r.hurryRate = (o.flags2 & 0x04) ? 0.0f : 1.0f;
    sim.look.begin(r);
    aim.request = r.id;
    sim.lookTargets.push_back(aim);
    if (sim.lookTargets.size() > kKeptLooks) {
        sim.lookTargets.erase(sim.lookTargets.begin());
    }
    sim.personData[kLookTargetPersonData] = target;
    sim.personData[kLookPointPersonData] = static_cast<std::int16_t>(o.slot | o.pointKind << 12);
    sim.personData[kLookStatePersonData] = static_cast<std::int16_t>(kLookTurningTo);
    sim.personData[kLookHoldPersonData] = duration;
    return true;
}

} // namespace ts2::sim::vm_detail
