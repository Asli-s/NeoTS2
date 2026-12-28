#include "formats/saved_camera.hpp"

#include "formats/binary_reader.hpp"
#include "formats/hash.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cctype>
#include <exception>
#include <numbers>
#include <string>
#include <utility>

namespace ts2::savedcamera {

namespace {

constexpr std::size_t kNameSize = 64;

void putU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

void putI32(std::vector<std::uint8_t>& out, std::int32_t value) {
    putU32(out, static_cast<std::uint32_t>(value));
}

template <std::size_t N>
void readAll(BinaryReader& r, std::array<std::uint32_t, N>& values) {
    for (std::uint32_t& v : values) {
        v = r.u32();
    }
}

template <std::size_t N>
void putAll(std::vector<std::uint8_t>& out, const std::array<std::uint32_t, N>& values) {
    for (const std::uint32_t v : values) {
        putU32(out, v);
    }
}

void fillView(OrbitView& view, const camera::Config& rig, const ViewState& state) {
    view.target = {std::bit_cast<std::uint32_t>(state.target[0]), std::bit_cast<std::uint32_t>(state.target[1]),
                   std::bit_cast<std::uint32_t>(state.target[2])};
    view.distance = std::bit_cast<std::uint32_t>(state.distance);
    view.yaw = std::bit_cast<std::uint32_t>(state.yaw);
    view.pitchBlend = std::bit_cast<std::uint32_t>(state.pitchBlend);
    const int step = camera::zoomLevelAt(rig, state.zoomingTo);
    if (step >= 0) {
        view.zoomStep = step;
    }
    if (!rig.orientations.empty()) {
        constexpr float kTurn = 360;
        float degrees = std::fmod(state.yaw * 180 / std::numbers::pi_v<float>, kTurn);
        if (degrees < 0) {
            degrees += kTurn;
        }
        // The camera turns to the first orientation at or past where it points, and past the last
        // one it turns to the first. A thousandth of a degree counts as the same angle, so a yaw
        // that came from an orientation finds it again.
        constexpr float kSame = 0.001f;
        std::size_t at = 0;
        while (at + 1 < rig.orientations.size() && rig.orientations[at] < degrees - kSame) {
            ++at;
        }
        view.orientation = static_cast<std::int32_t>(rig.orientations[at] < degrees - kSame ? 0 : at);
    }
    view.value1 = state.storey;
    view.value2 = state.wallMode;
}

} // namespace

std::uint32_t instanceOf(std::string_view cameraName) {
    std::string lower(cameraName);
    for (char& c : lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return hash::crc24(lower) & 0xFFFF;
}

std::optional<Record> readRecord(std::span<const std::uint8_t> data) {
    try {
        BinaryReader r(data);
        const auto name = r.bytes(kNameSize);
        if (std::any_of(name.begin(), name.end(), [](std::uint8_t b) { return b != 0; })) {
            return std::nullopt;
        }
        Record record;
        record.kind = r.u8();
        if ((record.kind != kOrbitKind && record.kind != kFreeKind) || r.u8() != kSlots) {
            return std::nullopt;
        }
        for (std::size_t slot = 0; slot < kSlots; ++slot) {
            const std::uint8_t used = r.u8();
            if (used > 1) {
                return std::nullopt;
            }
            if (used == 0) {
                continue;
            }
            if (record.kind == kOrbitKind) {
                OrbitView v;
                v.zoomStep = r.i32();
                v.byte1 = r.u8();
                v.distance = r.u32();
                v.orientation = r.i32();
                v.byte2 = r.u8();
                v.yaw = r.u32();
                v.pitchBlend = r.u32();
                readAll(r, v.target);
                v.value1 = r.i32();
                v.value2 = r.i32();
                record.orbit[slot] = v;
            } else {
                FreeView v;
                readAll(r, v.position);
                readAll(r, v.rotation);
                v.fovStep = r.u32();
                v.storey = r.i32();
                v.wallMode = r.i32();
                record.free[slot] = v;
            }
        }
        if (r.remaining() != 0) {
            return std::nullopt;
        }
        return record;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::vector<std::uint8_t> writeRecord(const Record& record) {
    std::vector<std::uint8_t> out(kNameSize, 0);
    out.push_back(record.kind);
    out.push_back(static_cast<std::uint8_t>(kSlots));
    for (std::size_t slot = 0; slot < kSlots; ++slot) {
        if (record.kind == kOrbitKind) {
            const auto& view = record.orbit[slot];
            out.push_back(view ? 1 : 0);
            if (!view) {
                continue;
            }
            putI32(out, view->zoomStep);
            out.push_back(view->byte1);
            putU32(out, view->distance);
            putI32(out, view->orientation);
            out.push_back(view->byte2);
            putU32(out, view->yaw);
            putU32(out, view->pitchBlend);
            putAll(out, view->target);
            putI32(out, view->value1);
            putI32(out, view->value2);
        } else {
            const auto& view = record.free[slot];
            out.push_back(view ? 1 : 0);
            if (!view) {
                continue;
            }
            putAll(out, view->position);
            putAll(out, view->rotation);
            putU32(out, view->fovStep);
            putI32(out, view->storey);
            putI32(out, view->wallMode);
        }
    }
    return out;
}

Record viewRecord(const Record& loaded, const camera::Config& rig, const ViewState& state) {
    if (loaded.kind != kOrbitKind || !loaded.orbit[0]) {
        return loaded;
    }
    Record record = loaded;
    fillView(*record.orbit[0], rig, state);
    return record;
}

Record withAngles(const Record& record, const camera::Config& rig, const Angles& angles) {
    if (record.kind != kOrbitKind || !record.orbit[0]) {
        return record;
    }
    Record filled = record;
    for (std::size_t slot = 1; slot < kSlots; ++slot) {
        if (angles[slot]) {
            // Byte2 is the camera's own, which slot 0 holds too.
            OrbitView view = *record.orbit[0];
            fillView(view, rig, *angles[slot]);
            view.byte1 = angles[slot]->freeZoom ? 1 : 0;
            filled.orbit[slot] = view;
        }
    }
    return filled;
}

std::optional<ViewState> savedView(const Record& record, const camera::Config& rig, std::size_t slot) {
    if (record.kind != kOrbitKind || slot >= kSlots || !record.orbit[slot]) {
        return std::nullopt;
    }
    const OrbitView& view = *record.orbit[slot];
    ViewState state;
    state.target = {std::bit_cast<float>(view.target[0]), std::bit_cast<float>(view.target[1]), std::bit_cast<float>(view.target[2])};
    state.distance = std::bit_cast<float>(view.distance);
    state.yaw = std::bit_cast<float>(view.yaw);
    state.pitchBlend = std::bit_cast<float>(view.pitchBlend);
    for (const float value : {state.target[0], state.target[1], state.target[2], state.distance, state.yaw, state.pitchBlend}) {
        if (!std::isfinite(value)) {
            return std::nullopt;
        }
    }
    // The camera file lists its zoom levels from the farthest to the nearest.
    if (!rig.levels.empty()) {
        state.distance = std::min(std::max(state.distance, rig.levels.back().distance), rig.levels.front().distance);
    }
    state.zoomingTo = state.distance;
    state.storey = view.value1;
    state.wallMode = view.value2;
    state.freeZoom = view.byte1 != 0;
    return state;
}

ViewState swappedAxes(ViewState state) {
    std::swap(state.target[0], state.target[1]);
    constexpr float kTurn = 2 * std::numbers::pi_v<float>;
    float yaw = std::fmod(kTurn / 4 - state.yaw, kTurn);
    if (yaw < 0) {
        yaw += kTurn;
    }
    state.yaw = yaw;
    return state;
}

FreeView freeView(const FreeState& state) {
    FreeView view;
    for (std::size_t k = 0; k < view.position.size(); ++k) {
        view.position[k] = std::bit_cast<std::uint32_t>(state.position[k]);
    }
    for (std::size_t k = 0; k < view.rotation.size(); ++k) {
        view.rotation[k] = std::bit_cast<std::uint32_t>(state.turn[k]);
    }
    view.fovStep = std::bit_cast<std::uint32_t>(static_cast<float>(state.fovStep));
    view.storey = state.storey;
    view.wallMode = state.wallMode;
    return view;
}

std::optional<FreeState> freeState(const FreeView& view) {
    constexpr float kFarthest = 10000, kMostSteps = 1000;
    FreeState state;
    for (std::size_t k = 0; k < state.position.size(); ++k) {
        state.position[k] = std::bit_cast<float>(view.position[k]);
        if (!(std::abs(state.position[k]) <= kFarthest)) {
            return std::nullopt;
        }
    }
    float length = 0;
    for (std::size_t k = 0; k < state.turn.size(); ++k) {
        state.turn[k] = std::bit_cast<float>(view.rotation[k]);
        length += state.turn[k] * state.turn[k];
    }
    length = std::sqrt(length);
    if (!std::isfinite(length) || length < 0.001f) {
        return std::nullopt;
    }
    for (float& part : state.turn) {
        part /= length;
    }
    const float step = std::bit_cast<float>(view.fovStep);
    if (!(step >= 0 && step < kMostSteps)) {
        return std::nullopt;
    }
    state.fovStep = static_cast<int>(step);
    state.storey = view.storey;
    state.wallMode = view.wallMode;
    return state;
}

FreeState swappedAxes(const FreeState& state) {
    FreeState swapped = state;
    std::swap(swapped.position[0], swapped.position[1]);
    // The turn mirrored left to right, then a quarter turn clockwise about the up axis.
    constexpr float kHalf = std::numbers::sqrt2_v<float> / 2;
    const auto [x, y, z, w] = state.turn;
    swapped.turn = {kHalf * (x - y), -kHalf * (x + y), -kHalf * (z + w), kHalf * (w - z)};
    return swapped;
}

Record withFreeViews(const Record& record, const FreeViews& views) {
    if (record.kind != kFreeKind) {
        return record;
    }
    Record filled = record;
    for (std::size_t slot = 0; slot < kSlots; ++slot) {
        if (views[slot]) {
            filled.free[slot] = views[slot];
        }
    }
    return filled;
}

} // namespace ts2::savedcamera
