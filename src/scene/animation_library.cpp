#include "scene/animation_library.hpp"

#include "scene/clock_hands.hpp"
#include "scene/platform_turn.hpp"
#include "scene/sims.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::scene {

std::shared_ptr<const anim::Animation> AnimationLibrary::find(const std::string& name) {
    const auto it = animations_.find(name);
    if (it != animations_.end()) {
        return it->second;
    }
    std::shared_ptr<const anim::Animation> found;
    if (platformTurnSpeed(name) != 0) {
        // It moves no joint itself.
        auto turning = std::make_shared<anim::Animation>();
        turning->name = name;
        turning->duration = kPlatformTurnLength;
        found = std::move(turning);
    } else if (isClockClip(name)) {
        found = makeClockClip(name);
    } else if (auto loaded = loadAnimation(assets_, name)) {
        found = std::make_shared<const anim::Animation>(std::move(*loaded));
    }
    return animations_[name] = found;
}

// Clips fit only the rig they were bound to. A Sim with hair or clothes of its own joints has its own
// rig, and once that Sim is gone another rig can take the same address.
AnimationLibrary::RigClips& AnimationLibrary::clipsOf(const std::shared_ptr<const Rig>& rig) {
    const auto known = bound_.find(rig.get());
    if (known != bound_.end() && !known->second.rig.expired()) {
        return known->second;
    }
    std::erase_if(bound_, [](const auto& entry) { return entry.second.rig.expired(); });
    auto& fresh = bound_[rig.get()];
    fresh.rig = rig;
    return fresh;
}

std::shared_ptr<const RigAnimation> AnimationLibrary::bound(const std::shared_ptr<const Rig>& rig, const std::string& name, bool mirrored) {
    if (!rig) {
        return nullptr;
    }
    auto& clips = clipsOf(rig).clips;
    if (const auto it = clips.find(std::tuple<const std::string&, bool>(name, mirrored)); it != clips.end()) {
        return it->second;
    }
    const auto animation = find(name);
    auto bound = animation ? std::make_shared<const RigAnimation>(bindAnimation(*rig, animation, mirrored)) : nullptr;
    return clips[{name, mirrored}] = std::move(bound);
}

std::optional<float> AnimationLibrary::rootTurn(const std::string& name, float ms) {
    constexpr float kRadiansPerDegree = 3.14159265358979f / 180.0f;
    const auto animation = find(name);
    if (!animation) {
        return std::nullopt;
    }
    for (const auto& channel : animation->channels) {
        if (channel.kind() == anim::ChannelKind::Rotation && channel.name == "root_rot" && channel.components.size() >= 2) {
            return channel.components[1].sample(ms) * kRadiansPerDegree;
        }
    }
    return 0.0f;
}

std::optional<float> AnimationLibrary::length(const std::string& name) {
    const auto animation = find(name);
    return animation ? std::optional<float>(animation->duration) : std::nullopt;
}

bool AnimationLibrary::hasTargetType(const std::string& name, std::uint16_t type) {
    const auto animation = find(name);
    return animation && std::find(animation->targetTypes.begin(), animation->targetTypes.end(), type) != animation->targetTypes.end();
}

std::optional<float> AnimationLibrary::eventTime(const std::string& name, int id) {
    if (const auto animation = find(name)) {
        for (const auto& event : animation->events) {
            if (anim::simAnticsEventId(event) == id) {
                return static_cast<float>(event.timeMs);
            }
        }
    }
    return std::nullopt;
}

std::optional<float> AnimationLibrary::gripHeight(const std::string& name) {
    const auto animation = find(name);
    if (!animation) {
        return std::nullopt;
    }
    for (const auto& channel : animation->channels) {
        if (channel.kind() == anim::ChannelKind::Translation && channel.components.size() == 3 && lower(channel.name) == "r_handcontrol1") {
            const auto& heights = channel.components[2].keys;
            return !heights.empty() && std::isfinite(heights.front().value) ? std::optional(heights.front().value) : std::nullopt;
        }
    }
    return std::nullopt;
}

std::vector<std::pair<float, int>> AnimationLibrary::simAnticsEvents(const std::string& name) {
    std::vector<std::pair<float, int>> out;
    if (const auto animation = find(name)) {
        for (const auto& event : animation->events) {
            if (const auto id = anim::simAnticsEventId(event)) {
                out.emplace_back(static_cast<float>(event.timeMs), *id);
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

std::vector<std::pair<float, std::string>> AnimationLibrary::soundEvents(const std::string& name) {
    std::vector<std::pair<float, std::string>> out;
    if (const auto animation = find(name)) {
        for (const auto& event : animation->events) {
            if (const auto sound = anim::soundEventName(event)) {
                out.emplace_back(static_cast<float>(event.timeMs), *sound);
            }
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

} // namespace ts2::scene
