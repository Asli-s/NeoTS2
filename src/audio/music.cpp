#include "audio/music.hpp"

#include <algorithm>
#include <limits>
#include <numeric>
#include <utility>

namespace ts2::audio {

Playlist::Playlist(std::vector<SampleKey> songs, std::uint32_t seed, Order order) : songs_(std::move(songs)), kind_(order), random_(seed) {
    order_.resize(songs_.size());
    at_ = order_.size();
}

void Playlist::restart() {
    std::iota(order_.begin(), order_.end(), std::size_t{0});
    at_ = 0;
    if (kind_ == Order::AsListed) {
        return;
    }
    // Fisher-Yates by hand: std::shuffle's result differs between standard libraries.
    for (std::size_t i = order_.size(); i > 1; --i) {
        std::swap(order_[i - 1], order_[random_() % i]);
    }
    if (started_ && order_.size() > 1 && order_.front() == last_) {
        std::rotate(order_.begin(), order_.begin() + 1, order_.end());
    }
}

SampleKey Playlist::upcoming() {
    if (at_ >= order_.size()) {
        restart();
    }
    return songs_[order_[at_]];
}

SampleKey Playlist::take() {
    const SampleKey song = upcoming();
    last_ = order_[at_++];
    started_ = true;
    return song;
}

namespace {

// The nearest playing stereo whose place `wanted` accepts.
template <typename Wanted>
std::optional<std::size_t> nearestOf(const WallPlace& speaker, const std::vector<WallSource>& stereos, Wanted wanted) {
    std::optional<std::size_t> best;
    float bestDistance = 0;
    for (std::size_t i = 0; i < stereos.size(); ++i) {
        if (!stereos[i].playing || !wanted(stereos[i].place)) {
            continue;
        }
        float distance = std::numeric_limits<float>::max();
        if (speaker.position && stereos[i].place.position) {
            const Vec3& a = *speaker.position;
            const Vec3& b = *stereos[i].place.position;
            distance = (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
        }
        if (!best || distance < bestDistance) {
            best = i;
            bestDistance = distance;
        }
    }
    return best;
}

} // namespace

std::optional<std::size_t> nearestSource(const WallPlace& speaker, const std::vector<WallSource>& stereos) {
    if (const auto sameRoom = nearestOf(speaker, stereos, [&](const WallPlace& at) { return speaker.room && at.room == speaker.room; })) {
        return sameRoom;
    }
    if (const auto sameLevel = nearestOf(speaker, stereos, [&](const WallPlace& at) { return speaker.level && at.level == speaker.level; })) {
        return sameLevel;
    }
    return nearestOf(speaker, stereos, [](const WallPlace&) { return true; });
}

} // namespace ts2::audio
