#include "audio/manager.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ts2::audio {

namespace {

bool isAny(Group group, std::initializer_list<Group> groups) {
    return std::find(groups.begin(), groups.end(), group) != groups.end();
}

// Groups the pause leaves playing.
bool pausesWithGame(Group group) {
    return !isAny(group, {Group::Music, Group::Ui, Group::Cinematic});
}

// Sounds dropped, not started paused, while their group is paused: one-shots of most groups.
bool droppedWhilePaused(Group group, const TrackSettings& settings) {
    return !settings.looping && !isAny(group, {Group::Stereo, Group::Music, Group::Television, Group::Stitcher});
}

// Sounds the voice limit may stop for a new one.
bool stealable(Group group, const TrackSettings& settings) {
    return !settings.looping && !settings.keepPlaying &&
           !isAny(group, {Group::Stereo, Group::Music, Group::Cinematic, Group::Television, Group::Stitcher});
}

// Sounds that are only silent past their range. Others stop there, or wait when they loop.
bool playsAtAnyRange(Group group) {
    return isAny(group, {Group::Cinematic, Group::Television});
}

// Speed changes the pitch and volume of these groups only. In the original TVs stay as they are, because
// their movies run in real time at every speed. Here movies run faster and their sound goes with them.
bool followsSpeed(Group group) {
    return isAny(group, {Group::Sfx, Group::Voice, Group::Television});
}

float length(const Vec3& v) {
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

} // namespace

bool animationSoundPlays(std::string_view name, int performanceLevel) {
    constexpr std::string_view kFoot = "foot";
    const auto same = [](char a, char b) { return (a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a) == b; };
    return performanceLevel != 0 || name.size() < kFoot.size() || !std::ranges::equal(name.substr(0, kFoot.size()), kFoot, same);
}

void MuffleEase::step(double elapsedMs) {
    constexpr float kPerMs = 0.02f / 10;
    constexpr float kSmallSquare = 0.0001f, kLeastStep = 0.01f;
    const float left = target_ - value_;
    const float step = left * static_cast<float>(elapsedMs) * kPerMs;
    if (step * step < kSmallSquare) {
        value_ = left * left <= kSmallSquare ? target_ : value_ + std::copysign(kLeastStep, left);
    } else {
        value_ = step * step > left * left ? target_ : value_ + step;
    }
}

void MuffleEase::aim(float target) {
    target_ = target;
    if (!aimed_) {
        aimed_ = true;
        value_ = target;
    }
}

void Manager::setPerformanceLevel(int level) {
    level_ = std::clamp(level, 0, 2);
}

void Manager::setGroupVolume(Group group, float volume) {
    groupVolume_[static_cast<std::size_t>(group)] = std::clamp(volume, 0.0f, 1.0f);
}

void Manager::setGroupMuted(Group group, bool muted) {
    groupMuted_[static_cast<std::size_t>(group)] = muted;
}

void Manager::setMuted(bool muted) {
    muted_ = muted;
}

void Manager::setDipping(bool on) {
    for (const auto& [group, level] :
         {std::pair{Group::Sfx, tuning_.sfxDippingVolume}, std::pair{Group::Voice, tuning_.voxDippingVolume},
          std::pair{Group::Music, tuning_.musicDippingVolume}, std::pair{Group::Stereo, tuning_.musicDippingVolume}}) {
        const auto at = static_cast<std::size_t>(group);
        duckFrom_[at] = duck_[at];
        duckTarget_[at] = on ? level : 1.0f;
    }
}

void Manager::setGamePaused(bool paused) {
    gamePaused_ = paused;
    for (Instance& instance : instances_) {
        if (pausesWithGame(instance.request.group) && !instance.loose) {
            instance.gamePaused = paused;
        }
    }
}

bool Manager::groupPaused(Group group) const {
    return gamePaused_ && pausesWithGame(group);
}

bool Manager::playsFor(const Instance& instance, std::int16_t object) const {
    return !instance.stopped && !instance.loose && !instance.endWhenSilent && instance.request.object == object;
}

float Manager::distanceTo(const Instance& instance, const Vec3& listener) {
    const Vec3& at = *instance.request.position;
    return length({at[0] - listener[0], at[1] - listener[1], at[2] - listener[2]});
}

float Manager::gainAt(const Request& request, const TrackSettings& settings) const {
    if (!settings.positional || !request.position) {
        return 1;
    }
    const Vec3& at = *request.position;
    const float d = length({at[0] - listener_.position[0], at[1] - listener_.position[1], at[2] - listener_.position[2]});
    return distanceGain(d, settings.minDistance, settings.maxDistance, tuning_.rolloff);
}

bool Manager::makeRoom(Group group, float priority) {
    const auto groupIndex = static_cast<std::size_t>(group);
    int inGroup = 0, total = 0;
    for (const Instance& instance : instances_) {
        if (playsFor(instance, instance.request.object)) {
            ++total;
            inGroup += instance.request.group == group ? 1 : 0;
        }
    }
    // The counts are taken before the new sound, so one more than the limit can play. A limit of 0
    // or -1 is no limit: the base game's own data sets Sfx to 0, and several Ambience sounds play at once.
    const int groupMax = tuning_.maxSoundsByGroup[groupIndex][static_cast<std::size_t>(level_)];
    const int totalMax = tuning_.maxSounds[static_cast<std::size_t>(level_)];
    const bool groupFull = groupMax > 0 && inGroup > groupMax;
    const bool allFull = !groupFull && group != Group::Stitcher && totalMax > 0 && total > totalMax;
    if (!groupFull && !allFull) {
        return true;
    }
    if (away_) {
        return false;
    }
    Instance* victim = nullptr;
    float lowest = std::numeric_limits<float>::infinity();
    for (Instance& instance : instances_) {
        if (!playsFor(instance, instance.request.object) || instance.gamePaused || instance.held || instance.outOfRange || !stealable(instance.request.group, instance.settings) ||
            (groupFull && instance.request.group != group)) {
            continue;
        }
        const double left = instance.lengthMs > 0 ? instance.lengthMs - instance.playedMs : std::numeric_limits<double>::infinity();
        const float effective = effectivePriority(instance.settings.priority, instance.primaryGain, left);
        if (effective < lowest) {
            lowest = effective;
            victim = &instance;
        }
    }
    if (victim == nullptr || !(lowest < priority)) {
        return false;
    }
    victim->stopped = true;
    return true;
}

void Manager::setSpeedIndex(int index) {
    if (index == speedIndex_) {
        return;
    }
    const auto pitchAt = [&](int speed) { return tuning_.speedPitch[static_cast<std::size_t>(speed >= 2 && speed <= 4 ? speed : 2)]; };
    const bool pitched = pitchAt(index) != pitchAt(speedIndex_);
    speedIndex_ = index;
    if (!pitched || index <= 2) {
        return;
    }
    constexpr double kCutFadeMs = 500;
    const double share = 1.0 / kAnimationSpeeds[static_cast<std::size_t>(std::min(index, 4))];
    for (Instance& instance : instances_) {
        if (isAny(instance.request.group, {Group::Sfx, Group::Voice}) && !instance.settings.looping && !instance.settings.keepPlaying &&
            playsFor(instance, instance.request.object) && instance.lengthMs > 0 && instance.playedMs > instance.lengthMs * share) {
            fadeOut(instance.id, kCutFadeMs);
        }
    }
}

std::optional<std::uint32_t> Manager::start(const Request& request, const TrackSettings& settings, std::span<const SampleKey> samples,
                                            double nowMs, Dropped* why) {
    const auto drop = [&](Dropped reason) -> std::optional<std::uint32_t> {
        if (why != nullptr) {
            *why = reason;
        }
        return std::nullopt;
    };
    // The event's last sound on this object goes first, even when the rules below then drop the new one.
    if (request.named) {
        for (Instance& old : instances_) {
            if (!playsFor(old, request.object) || !old.request.named || old.request.event != request.event) {
                continue;
            }
            if (old.settings.instanceMode == 2) {
                return drop(Dropped::AlreadyPlaying);
            }
            if (old.settings.instanceMode == 1) {
                old.stopped = true;
            } else if (old.settings.looping || old.gamePaused || away_ || old.outOfRange) {
                end(old);
            } else {
                old.loose = true;
            }
        }
    }
    // At fast speeds a Sim's new voice line waits for none: it is dropped while anything else of
    // the same object plays.
    if (speedIndex_ > 2 && request.group == Group::Voice &&
        std::any_of(instances_.begin(), instances_.end(), [&](const Instance& i) { return playsFor(i, request.object); })) {
        return drop(Dropped::VoiceAtSpeed);
    }
    if (settings.instanceMode == 2 && std::any_of(instances_.begin(), instances_.end(), [&](const Instance& i) {
            return playsFor(i, request.object) && i.request.track == request.track;
        })) {
        return drop(Dropped::AlreadyPlaying);
    }
    if (settings.playChance != 0 && !chancePlays(settings.playChance, chanceRoll(random_.next()))) {
        return drop(Dropped::Chance);
    }
    const bool paused = groupPaused(request.group);
    if ((paused || away_) && droppedWhilePaused(request.group, settings)) {
        return drop(Dropped::GroupPaused);
    }
    const float primaryGain = gainAt(request, settings);
    if (!makeRoom(request.group, effectivePriority(settings.priority, primaryGain, std::numeric_limits<double>::infinity()))) {
        return drop(Dropped::NoVoice);
    }
    if (samples.empty()) {
        return drop(Dropped::NoSample);
    }
    Instance instance;
    instance.id = nextId_++;
    if (nextId_ == 0) {
        nextId_ = 1;
    }
    instance.request = request;
    instance.settings = settings;
    instance.sample = nextSample(request.track, samples);
    instance.startMs = nowMs;
    instance.gamePaused = paused;
    instance.fade = paused ? 0.0f : 1.0f;
    instance.risen = settings.fadeInMs > 0 ? 0.0f : 1.0f;
    instance.primaryGain = primaryGain;
    instance.covered = request.object != 0 && std::any_of(instances_.begin(), instances_.end(), [&](const Instance& other) {
        return other.request.object == request.object && other.covered;
    });
    instances_.push_back(instance);
    if (why != nullptr) {
        *why = Dropped::None;
    }
    return instance.id;
}

SampleKey Manager::nextSample(SoundKey track, std::span<const SampleKey> samples) {
    HitList& list = hitLists_[track];
    auto& order = list.order;
    if (!std::equal(samples.begin(), samples.end(), list.samples.begin(), list.samples.end())) {
        list.samples.assign(samples.begin(), samples.end());
        order = list.samples;
        list.next = order.size();
    }
    if (list.next == order.size()) {
        const auto toBack = [&](std::size_t at) {
            const auto from = order.begin() + static_cast<std::ptrdiff_t>(at);
            std::rotate(from, from + 1, order.end());
        };
        // The draw leaves out the last sample, so the one the list ends with ends every round.
        for (std::size_t among = order.size(); among-- > 0;) {
            toBack(among == 0 ? 0 : static_cast<std::size_t>(random_.next()) % among);
        }
        for (std::size_t tries = order.size(); tries > 0 && list.last && order.front() == *list.last; --tries) {
            toBack(0);
        }
        list.next = 0;
    }
    list.last = order[list.next++];
    return *list.last;
}

void Manager::stopEvent(SoundKey event, std::int16_t object) {
    for (Instance& instance : instances_) {
        if (instance.request.event == event && instance.request.object == object) {
            end(instance);
        }
    }
}

void Manager::stopObject(std::int16_t object) {
    for (Instance& instance : instances_) {
        if (instance.request.object == object && !instance.unheard) {
            end(instance);
        }
    }
}

void Manager::end(Instance& instance) {
    if (instance.loose || instance.endWhenSilent) {
        return;
    }
    if (instance.settings.fadeOutMs == 0) {
        instance.stopped = true;
        return;
    }
    instance.held = true;
    instance.endWhenSilent = true;
}

void Manager::end(std::uint32_t id) {
    for (Instance& instance : instances_) {
        if (instance.id == id) {
            end(instance);
        }
    }
}

void Manager::stop(std::uint32_t id) {
    for (Instance& instance : instances_) {
        if (instance.id == id) {
            instance.stopped = true;
        }
    }
}

bool Manager::playing(std::uint32_t id) const {
    const Instance* instance = find(id);
    return instance != nullptr && !instance->stopped;
}

void Manager::pause(std::uint32_t id, bool paused, double fadeMs) {
    for (Instance& instance : instances_) {
        if (instance.id == id && !instance.endWhenSilent) {
            instance.held = paused;
            instance.settings.fadeOutMs = static_cast<std::uint32_t>(fadeMs);
        }
    }
}

void Manager::fadeOut(std::uint32_t id, double fadeMs) {
    pause(id, true, fadeMs);
    for (Instance& instance : instances_) {
        if (instance.id == id) {
            instance.endWhenSilent = true;
        }
    }
}

void Manager::silence(std::uint32_t id) {
    for (Instance& instance : instances_) {
        if (instance.id == id) {
            instance.unheard = true;
        }
    }
}

void Manager::endAll() {
    for (Instance& instance : instances_) {
        end(instance);
    }
}

void Manager::stopAllButMusic() {
    std::erase_if(instances_, [](const Instance& i) { return i.request.group != Group::Music; });
}

void Manager::setLength(std::uint32_t id, double lengthMs) {
    for (Instance& instance : instances_) {
        if (instance.id == id) {
            instance.lengthMs = lengthMs;
        }
    }
}

void Manager::setPlayed(std::uint32_t id, double playedMs) {
    for (Instance& instance : instances_) {
        if (instance.id == id) {
            instance.playedMs = playedMs;
        }
    }
}

void Manager::moveObject(std::int16_t object, const Vec3& position) {
    for (Instance& instance : instances_) {
        if (object != 0 && instance.request.object == object && instance.request.position) {
            instance.request.position = position;
        }
    }
}

void Manager::updateRooms(const std::function<std::optional<RoomAndLevel>(std::int16_t)>& roomOf) {
    for (Instance& instance : instances_) {
        if (instance.request.object != 0 && instance.request.position) {
            if (const auto place = roomOf(instance.request.object)) {
                instance.request.place = place;
            }
        }
    }
}

void Manager::change(std::uint32_t id, const std::optional<Vec3>& position, float volume, float lopass) {
    for (Instance& instance : instances_) {
        if (instance.id == id) {
            instance.request.position = position;
            instance.request.volume = volume;
            instance.request.lopass = lopass;
        }
    }
}

const Manager::Instance* Manager::find(std::uint32_t id) const {
    const auto it = std::find_if(instances_.begin(), instances_.end(), [id](const Instance& i) { return i.id == id; });
    return it == instances_.end() ? nullptr : &*it;
}

// Room 0 is outdoors.
bool Manager::belowView(const Instance& instance) const {
    const auto& place = instance.request.place;
    return viewedLevel_ && place && place->first != 0 && place->second < *viewedLevel_;
}

bool Manager::obstructed(const Instance& instance) const {
    const auto& place = instance.request.place;
    if (!viewedLevel_ || !place || instance.request.group == Group::Cinematic || place->first == 0) {
        return false;
    }
    return place->second > *viewedLevel_ || (instance.covered && belowView(instance));
}

std::optional<std::int16_t> Manager::nextBelowView() {
    std::optional<std::int16_t> first, next;
    for (const Instance& instance : instances_) {
        const std::int16_t object = instance.request.object;
        if (object == 0 || !instance.request.position || !belowView(instance)) {
            continue;
        }
        first = std::min(first.value_or(object), object);
        if (object > lastBelow_) {
            next = std::min(next.value_or(object), object);
        }
    }
    const auto found = next ? next : first;
    lastBelow_ = found.value_or(std::int16_t{0});
    return found;
}

void Manager::setCovered(std::int16_t object, bool covered) {
    for (Instance& instance : instances_) {
        if (instance.request.object == object) {
            instance.covered = covered;
        }
    }
}

float Manager::distantLowpass(const Instance& instance, float distance, float secondDistance) const {
    float cutoff = instance.storeyLowpass.value() * Tuning::kNoLowpass;
    if (!tuning_.distanceLowpass.points.empty()) {
        cutoff = std::min(cutoff, tuning_.distanceLowpass.at(std::max(0.0f, distance - instance.settings.minDistance)));
    }
    if (!tuning_.secondDistanceLowpass.points.empty()) {
        cutoff = std::min(cutoff, tuning_.secondDistanceLowpass.at(std::max(0.0f, secondDistance - instance.settings.minDistance)));
    }
    if (instance.request.lopass > 0) {
        cutoff = std::min(cutoff, instance.request.lopass);
    }
    return cutoff >= Tuning::kNoLowpass ? 0.0f : std::max(cutoff, 1.0f);
}

Manager::Output Manager::output(Instance& instance, double elapsedMs) {
    const TrackSettings& s = instance.settings;
    const bool positional = s.positional && instance.request.position;
    float volume = s.volume * instance.request.volume;
    float azimuthRadians = 0;
    float lopass = instance.request.lopass;
    instance.primaryGain = 1;
    if (positional) {
        const Vec3& at = *instance.request.position;
        const float d = distanceTo(instance, listener_.position), secondDistance = distanceTo(instance, secondListener_);
        instance.primaryGain = distanceGain(d, s.minDistance, s.maxDistance, tuning_.rolloff);
        // Out of range a one-shot ends, a loop waits until its object is near again.
        const bool exempt = s.keepPlaying || isAny(instance.request.group, {Group::Stereo, Group::Stitcher});
        const bool past = d >= s.maxDistance && !playsAtAnyRange(instance.request.group);
        instance.outOfRange = s.looping && past;
        if (!s.looping && !exempt && past) {
            instance.stopped = true;
        }
        const float secondGain = distanceGain(secondDistance, s.minDistance, s.maxDistance, tuning_.rolloff);
        const float secondary = 1 - (1 - secondGain) * tuning_.secondaryListenerInfluence;
        volume *= secondary * axisGain(listener_, at, s.minDistance, s.maxDistance, tuning_.rolloff, s.rolloffScale, tuning_.rolloffAspectRatio);
        azimuthRadians = azimuth(listener_, at);
        const bool muffled = obstructed(instance);
        instance.storeyVolume.step(elapsedMs);
        instance.storeyLowpass.step(elapsedMs);
        instance.storeyVolume.aim(muffled ? tuning_.obstructedVolume : 1.0f);
        instance.storeyLowpass.aim(muffled ? tuning_.obstructedLowpass / Tuning::kNoLowpass : 1.0f);
        volume *= instance.storeyVolume.value();
        if (viewedLevel_ && level_ > 0) {
            lopass = distantLowpass(instance, d, secondDistance);
        }
    } else {
        instance.outOfRange = false;
    }
    // The pause fades over the track's fade-out time, and comes back over the same time.
    const float target = instance.gamePaused || instance.held || instance.outOfRange ? 0.0f : 1.0f;
    const double fadeMs = instance.outOfRange ? 0 : s.fadeOutMs;
    if (fadeMs <= 0) {
        instance.fade = target;
    } else {
        const float step = static_cast<float>(elapsedMs / fadeMs);
        instance.fade = target < instance.fade ? std::max(target, instance.fade - step) : std::min(target, instance.fade + step);
    }
    // The fade-in waits for the first of the sample to play.
    if (instance.risen < 1 && instance.playedMs > 0 && target > 0 && !away_) {
        instance.risen = std::min(1.0f, instance.risen + static_cast<float>(elapsedMs / s.fadeInMs));
    }
    volume *= instance.fade * instance.risen;
    if (instance.endWhenSilent && instance.fade <= 0) {
        instance.stopped = true;
    }
    // Group level and mute, then the cinematic dip (ramped in update()).
    const auto group = static_cast<std::size_t>(instance.request.group);
    volume *= muted_ || groupMuted_[group] || instance.unheard ? 0.0f : groupVolume_[group] * duck_[group];
    const auto speed = static_cast<std::size_t>(speedIndex_ >= 2 && speedIndex_ <= 4 ? speedIndex_ : 2);
    Output out;
    out.id = instance.id;
    out.pitch = instance.request.pitch;
    out.lopass = lopass;
    if (followsSpeed(instance.request.group)) {
        volume *= tuning_.speedVolume[speed];
        out.pitch *= tuning_.speedPitch[speed];
    }
    if (instance.request.group == Group::Television && speed > 2) {
        out.tempo = static_cast<float>(kAnimationSpeeds[speed]);
    }
    out.advancing = !away_ && (instance.fade > 0 || target > 0);
    out.mono = channelGains(azimuthRadians, 1)[0];
    out.stereo = channelGains(azimuthRadians, 2);
    for (EarGains* gains : {&out.mono, &out.stereo[0], &out.stereo[1]}) {
        gains->left *= volume;
        gains->right *= volume;
    }
    return out;
}

std::vector<Manager::Output> Manager::update(double elapsedMs) {
    for (std::size_t g = 0; g < kGroupCount; ++g) {
        const float target = duckTarget_[g];
        if (duck_[g] == target) {
            continue;
        }
        const double ms = target < duck_[g] ? tuning_.dippingStartMs : tuning_.dippingStopMs;
        const float range = std::fabs(duckFrom_[g] - target);
        const float step = ms <= 0 ? range : range * static_cast<float>(elapsedMs / ms);
        duck_[g] = target < duck_[g] ? std::max(target, duck_[g] - step) : std::min(target, duck_[g] + step);
    }
    std::erase_if(instances_, [](const Instance& i) { return i.stopped; });
    std::vector<Output> out;
    out.reserve(instances_.size());
    for (Instance& instance : instances_) {
        out.push_back(output(instance, elapsedMs));
    }
    std::erase_if(instances_, [](const Instance& i) { return i.stopped; });
    std::erase_if(out, [this](const Output& o) { return find(o.id) == nullptr; });
    return out;
}

} // namespace ts2::audio
