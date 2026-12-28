#include "scene/clock_hands.hpp"

#include "scene/platform_turn.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <utility>

namespace ts2::scene {

namespace {

constexpr int kHours = 24, kMinutes = 60;
// Sampling half-way into a minute keeps the frames around it within the minute too.
constexpr float kMinuteMs = 1000, kHalfMinuteMs = 500;

anim::Channel handChannel(const char* joint) {
    constexpr std::uint32_t kAveraged = 0x8000, kNoChain = 15u << 25;
    anim::Channel channel;
    channel.name = joint;
    channel.flags = static_cast<std::uint32_t>(anim::ChannelKind::Rotation) << 22 | kNoChain | kAveraged;
    channel.components.resize(3);
    for (auto& curve : channel.components) {
        curve.keys.push_back({0, 0});
    }
    channel.components[1].keys.clear();
    return channel;
}

} // namespace

bool isClockClip(std::string_view clip) {
    constexpr std::string_view kName = "o-proceduralclockkeeptime";
    return std::ranges::equal(clip, kName, [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; });
}

std::shared_ptr<const anim::Animation> makeClockClip(const std::string& name) {
    // The hands turn the negative way about y, and the hour hand is modelled at nine o'clock.
    constexpr float kHourDegrees = -30, kMinuteDegrees = -6, kModelledHour = 9;
    constexpr std::uint16_t kSkeletonTarget = 1;
    auto clip = std::make_shared<anim::Animation>();
    clip->name = name;
    clip->skeleton = "clock";
    clip->duration = kPlatformTurnLength;
    clip->targetTypes = {kSkeletonTarget};
    auto hourHand = handChannel("hourhand_rot"), minuteHand = handChannel("minute_rot");
    const auto hold = [](anim::Channel& hand, float fromMs, float toMs, float degrees) {
        hand.components[1].keys.push_back({fromMs, degrees});
        hand.components[1].keys.push_back({toMs - 1, degrees});
    };
    for (int hour = 0; hour < kHours; ++hour) {
        const float hourMs = static_cast<float>(hour * kMinutes) * kMinuteMs;
        hold(hourHand, hourMs, hourMs + kMinutes * kMinuteMs, (static_cast<float>(hour) - kModelledHour) * kHourDegrees);
        for (int minute = 0; minute < kMinutes; ++minute) {
            const float minuteMs = hourMs + static_cast<float>(minute) * kMinuteMs;
            hold(minuteHand, minuteMs, minuteMs + kMinuteMs, static_cast<float>(minute) * kMinuteDegrees);
        }
    }
    clip->channels.push_back(std::move(hourHand));
    clip->channels.push_back(std::move(minuteHand));
    return clip;
}

float clockClipMs(int hour, int minute) {
    const int day = std::clamp(hour, 0, kHours - 1) * kMinutes + std::clamp(minute, 0, kMinutes - 1);
    return static_cast<float>(day) * kMinuteMs + kHalfMinuteMs;
}

} // namespace ts2::scene
