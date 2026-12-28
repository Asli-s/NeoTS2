#include "sim/sound_words.hpp"

#include "sim/code_source.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>

namespace ts2::sim {

namespace {

constexpr std::uint16_t kSoundInfo = 0x94;
constexpr std::size_t kDest = 0, kSource = 1, kQuality = 2, kMusicFilter = 3;

// An object that gives a word, by the group its strings are in.
using Giver = std::optional<std::uint32_t>;

Giver giver(const World& world, std::int16_t id) {
    const SimObject* object = id > 0 ? world.find(id) : nullptr;
    return object != nullptr ? Giver(object->group) : std::nullopt;
}

std::optional<std::string> word(CodeSource& code, Giver from, std::size_t entry) {
    auto text = from ? code.dataName(*from, kSoundInfo, entry) : std::nullopt;
    return text && !text->empty() ? text : std::nullopt;
}

} // namespace

bool soundMuted(const SimObject& object, std::string_view sound) {
    constexpr std::size_t kHiddenFlags = 0x22;
    constexpr int kNoSounds = 0x02, kNoVoice = 0x10;
    const int flags = object.data[kHiddenFlags];
    return (object.isPerson() && object.x == kOffLot) || (flags & kNoSounds) != 0 || ((flags & kNoVoice) != 0 && sound.starts_with("vox"));
}

SoundWords soundWords(const World& world, CodeSource& code, const SimObject& object) {
    constexpr std::size_t kContainer = 2;
    SoundWords words;
    if (!object.isPerson()) {
        words.destSurface = word(code, object.group, kDest);
        words.sourceSurface = word(code, object.group, kSource);
        words.quality = word(code, object.group, kQuality);
        return words;
    }
    const auto& frames = object.thread.frames;
    const bool reaching = object.reaching.has_value();
    std::int16_t moved = 0, onto = 0;
    if (reaching) {
        moved = object.reaching->object;
        onto = object.reaching->mode == Reaching::Mode::Put    ? object.reaching->container
               : object.reaching->mode == Reaching::Mode::Grab ? object.reaching->source
                                                               : std::int16_t{0};
    }
    // While a tree runs on top of the reach, or without one, the object whose code runs gives the words.
    const Giver running = frames.empty() ? std::nullopt : Giver(frames.back().codeOwner);
    const bool reachRuns = reaching && object.reaching->frame + 1 == frames.size();
    const Giver movedGiver = reachRuns ? giver(world, moved) : running;
    const Giver ontoGiver = reachRuns ? giver(world, onto) : running;
    const Giver container = giver(world, object.data[kContainer]);
    const Giver near = container ? container : giver(world, object.handling);

    words.sourceSurface = word(code, moved > 0 ? movedGiver : near, kSource);
    words.onGround = onto <= 0;
    if (onto > 0) {
        words.destSurface = word(code, ontoGiver, kDest);
    } else if (!reaching) {
        words.destSurface = word(code, near, kDest);
    }
    words.voice = word(code, object.group, kQuality);
    words.quality = words.voice;
    for (const Giver& from : {movedGiver, ontoGiver}) {
        if (!words.quality) {
            words.quality = word(code, from, kQuality);
        }
    }
    return words;
}

float musicHighPass(CodeSource& code, const SimObject& object) {
    const auto text = word(code, object.group, kMusicFilter);
    if (!text || !text->starts_with("hipass")) {
        return 0;
    }
    const std::size_t equals = text->find('=');
    int hertz = 0;
    if (equals != std::string::npos) {
        std::from_chars(text->data() + equals + 1, text->data() + text->size(), hertz);
    }
    // Above half the mixer's rate there is nothing left to hear.
    constexpr int kMostHertz = 20000;
    return static_cast<float>(std::clamp(hertz, 0, kMostHertz));
}

} // namespace ts2::sim
