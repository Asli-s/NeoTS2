#include "formats/camera_config.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <utility>

namespace ts2::camera {

namespace {

// A line's words, with each parenthesised list as one item.
struct Item {
    std::string word;
    std::vector<float> list;
    bool isList = false;
};

std::vector<Item> items(const std::string& line) {
    std::vector<Item> out;
    std::size_t i = 0;
    while (i < line.size()) {
        if (std::isspace(static_cast<unsigned char>(line[i]))) {
            ++i;
        } else if (line[i] == '(') {
            const std::size_t end = line.find(')', i);
            std::istringstream in(line.substr(i + 1, end == std::string::npos ? std::string::npos : end - i - 1));
            Item item;
            item.isList = true;
            for (float v; in >> v;) {
                item.list.push_back(v);
            }
            out.push_back(std::move(item));
            i = end == std::string::npos ? line.size() : end + 1;
        } else {
            std::size_t end = i;
            while (end < line.size() && !std::isspace(static_cast<unsigned char>(line[end])) && line[end] != '(') {
                ++end;
            }
            Item item;
            item.word = line.substr(i, end - i);
            if (item.word.size() >= 2 && item.word.front() == '"' && item.word.back() == '"') {
                item.word = item.word.substr(1, item.word.size() - 2);
            }
            out.push_back(std::move(item));
            i = end;
        }
    }
    return out;
}

constexpr std::size_t kMostParams = 256;

// Sets one field of every zoom level from a list, adding levels as needed.
template <class F>
void setLevels(Config& c, const std::vector<float>& values, F field) {
    if (c.levels.size() < values.size()) {
        c.levels.resize(values.size());
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
        field(c.levels[i]) = values[i];
    }
}

} // namespace

std::vector<Config> parse(std::string_view text) {
    std::vector<Config> configs;
    std::istringstream in{std::string(text)};
    for (std::string line; std::getline(in, line);) {
        if (const auto hash = line.find('#'); hash != std::string::npos) {
            line.resize(hash);
        }
        const auto it = items(line);
        if (it.empty() || it[0].isList) {
            continue;
        }
        const std::string& key = it[0].word;
        // The type follows the name, or comes on a line of its own.
        if (key == "camera" && it.size() >= 2) {
            Config& c = configs.emplace_back();
            c.name = it[1].word;
            if (it.size() >= 3) {
                c.controller = it[2].word;
            }
            continue;
        }
        if (configs.empty()) {
            continue;
        }
        Config& c = configs.back();
        if (key == "type" && it.size() >= 2) {
            c.controller = it[1].word;
            continue;
        }
        // The lists after the key, in order.
        std::vector<const std::vector<float>*> lists;
        for (const auto& item : it) {
            if (item.isList) {
                lists.push_back(&item.list);
            }
        }
        if (key == "zoom" && it.size() >= 2 && !lists.empty()) {
            c.defaultZoom = std::atoi(it[1].word.c_str());
            setLevels(c, *lists[0], [](ZoomLevel& l) -> float& { return l.distance; });
            if (lists.size() > 1) setLevels(c, *lists[1], [](ZoomLevel& l) -> float& { return l.fov; });
            if (lists.size() > 2) setLevels(c, *lists[2], [](ZoomLevel& l) -> float& { return l.nearClip; });
            if (lists.size() > 3) setLevels(c, *lists[3], [](ZoomLevel& l) -> float& { return l.farClip; });
            if (lists.size() > 4) setLevels(c, *lists[4], [](ZoomLevel& l) -> float& { return l.pitchMin; });
            c.pitchStated = c.pitchStated || lists.size() > 4;
            if (lists.size() > 5) setLevels(c, *lists[5], [](ZoomLevel& l) -> float& { return l.pitchMax; });
        } else if (key == "fov" && !lists.empty()) {
            setLevels(c, *lists[0], [](ZoomLevel& l) -> float& { return l.fov; });
        } else if (key == "fov" && it.size() >= 2 && !it[1].isList) {
            if (const float fov = std::strtof(it[1].word.c_str(), nullptr); std::isfinite(fov)) {
                c.fov = fov;
            }
        } else if (key == "clip" && lists.size() >= 2) {
            setLevels(c, *lists[0], [](ZoomLevel& l) -> float& { return l.nearClip; });
            setLevels(c, *lists[1], [](ZoomLevel& l) -> float& { return l.farClip; });
        } else if (key == "pitch" && lists.size() >= 2) {
            c.pitchStated = true;
            setLevels(c, *lists[0], [](ZoomLevel& l) -> float& { return l.pitchMin; });
            setLevels(c, *lists[1], [](ZoomLevel& l) -> float& { return l.pitchMax; });
        } else if (key == "setparam" && it.size() >= 3 && !it[1].isList && !it[2].isList) {
            std::string name = it[1].word;
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            const float value = std::strtof(it[2].word.c_str(), nullptr);
            // The files' values are small numbers. A wilder one, or more names than any camera has, is left out.
            if (std::isfinite(value) && std::abs(value) <= 1e6f && (c.params.size() < kMostParams || c.params.contains(name))) {
                c.params[name] = value;
            }
        } else if (key == "smoothing" && it.size() >= 3 && !it[1].isList && !it[2].isList) {
            // The files' numbers are under 10. A broken file's is kept small, as scrolling is multiplied by it.
            const auto number = [&](std::size_t k) { return static_cast<int>(std::clamp(std::strtol(it[k].word.c_str(), nullptr, 10), 0L, 100L)); };
            c.smoothing = {number(1), number(2)};
        } else if (key == "wheel" && it.size() >= 2 && !it[1].isList) {
            if (const float wheel = std::strtof(it[1].word.c_str(), nullptr); std::isfinite(wheel) && std::abs(wheel) <= 1e6f) {
                c.wheel = wheel;
            }
        } else if (key == "clip" && it.size() >= 3 && !it[1].isList && !it[2].isList) {
            // One near and far clip for every zoom level.
            const float nearClip = std::strtof(it[1].word.c_str(), nullptr), farClip = std::strtof(it[2].word.c_str(), nullptr);
            if (std::isfinite(nearClip) && std::isfinite(farClip)) {
                c.clip = {nearClip, farClip};
            }
        } else if (key == "constrain" && it.size() >= 5) {
            // A fraction of the neighborhood from each edge. Values outside 0 to 0.5 would leave no room.
            std::array<float, 4> margins{};
            bool fits = true;
            for (std::size_t k = 0; k < 4; ++k) {
                margins[k] = it[k + 1].isList ? -1 : std::strtof(it[k + 1].word.c_str(), nullptr);
                fits = fits && margins[k] >= 0 && margins[k] <= 0.5f;
            }
            if (fits) {
                c.constrain = margins;
            }
        } else if (key == "orientation" && it.size() >= 2 && !lists.empty()) {
            c.defaultOrientation = std::atoi(it[1].word.c_str());
            c.orientations = *lists[0];
        }
    }
    return configs;
}

namespace {

constexpr float kFarthest = 1e6f;

bool usableFov(float fov) {
    return fov > 0 && fov < 180;
}

bool usableClip(float nearClip, float farClip) {
    return nearClip > 0 && farClip > nearClip && farClip <= kFarthest;
}

// 0 when the distances don't go from far to near.
std::size_t zoomCount(const Config& c) {
    constexpr std::size_t kMostLevels = 64;
    std::size_t count = 0;
    while (count < c.levels.size() && c.levels[count].distance > 0 && c.levels[count].distance <= kFarthest &&
           (count == 0 || c.levels[count].distance <= c.levels[count - 1].distance)) {
        ++count;
    }
    const bool broken = std::any_of(c.levels.begin() + static_cast<std::ptrdiff_t>(count), c.levels.end(), [](const ZoomLevel& l) { return l.distance != 0; });
    return broken || count > kMostLevels ? 0 : count;
}

void mergeLevels(Config& camera, const Config& later) {
    const auto all = [](const std::vector<ZoomLevel>& levels, auto usable) { return !levels.empty() && std::all_of(levels.begin(), levels.end(), usable); };
    const auto fov = [](const ZoomLevel& l) { return usableFov(l.fov); };
    const auto clip = [](const ZoomLevel& l) { return usableClip(l.nearClip, l.farClip); };
    // Straight up or down, the view would have no way up.
    const auto pitch = [](const ZoomLevel& l) { return std::abs(l.pitchMin) < 90 && std::abs(l.pitchMax) < 90; };
    const std::size_t count = zoomCount(later);
    if (count == 0) {
        // The free camera lists fields of view without distances.
        const auto noDistance = [](const ZoomLevel& l) { return l.distance == 0; };
        if (all(camera.levels, noDistance) == !camera.levels.empty() && all(later.levels, noDistance) && all(later.levels, fov)) {
            camera.levels = later.levels;
        }
        return;
    }
    std::vector<ZoomLevel> levels(later.levels.begin(), later.levels.begin() + static_cast<std::ptrdiff_t>(count));
    const bool ownFov = all(levels, fov), ownClip = all(levels, clip), ownPitch = later.pitchStated && all(levels, pitch);
    if (camera.levels.empty() && (!ownFov || !ownClip)) {
        return;
    }
    for (std::size_t i = 0; i < count; ++i) {
        const ZoomLevel before = camera.levels.empty() ? ZoomLevel{} : camera.levels[std::min(i, camera.levels.size() - 1)];
        ZoomLevel& level = levels[i];
        if (!ownFov) {
            level.fov = before.fov;
        }
        if (!ownClip) {
            level.nearClip = before.nearClip;
            level.farClip = before.farClip;
        }
        if (!ownPitch) {
            level.pitchMin = before.pitchMin;
            level.pitchMax = before.pitchMax;
        }
    }
    camera.levels = std::move(levels);
    camera.defaultZoom = later.defaultZoom;
}

} // namespace

bool isNamed(const Config& config, std::string_view name) {
    return std::equal(config.name.begin(), config.name.end(), name.begin(), name.end(),
                      [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
}

void merge(Config& camera, const Config& later) {
    mergeLevels(camera, later);
    constexpr std::size_t kMostOrientations = 64;
    if (!later.orientations.empty() && later.orientations.size() <= kMostOrientations &&
        std::all_of(later.orientations.begin(), later.orientations.end(), [](float yaw) { return std::isfinite(yaw); })) {
        camera.orientations = later.orientations;
        camera.defaultOrientation = later.defaultOrientation;
    }
    if (later.clip && usableClip((*later.clip)[0], (*later.clip)[1])) {
        camera.clip = later.clip;
    }
    if (later.fov && usableFov(*later.fov)) {
        camera.fov = later.fov;
    }
    if (later.constrain) {
        camera.constrain = later.constrain;
    }
    if (later.smoothing) {
        std::array<int, 2> smoothing = camera.smoothing.value_or(std::array<int, 2>{});
        for (std::size_t k = 0; k < 2; ++k) {
            smoothing[k] = (*later.smoothing)[k] > 0 ? (*later.smoothing)[k] : smoothing[k];
        }
        camera.smoothing = smoothing;
    }
    if (later.wheel && *later.wheel > 0) {
        camera.wheel = later.wheel;
    }
    for (const auto& [name, value] : later.params) {
        if (camera.params.size() < kMostParams || camera.params.contains(name)) {
            camera.params[name] = value;
        }
    }
}

namespace {

// The value `field` gives at a distance, blended between the two zoom levels around it by
// distance and held beyond the first and last.
template <typename Field>
float atDistance(const Config& config, float distance, Field field) {
    const auto& l = config.levels;
    if (l.empty()) {
        return 0;
    }
    std::size_t a = 0;
    while (a < l.size() && l[a].distance > distance) {
        ++a;
    }
    a = a > 0 ? a - 1 : 0;
    const std::size_t b = std::min(a + 1, l.size() - 1);
    float t = l[a].distance == l[b].distance ? 0 : (l[a].distance - distance) / (l[a].distance - l[b].distance);
    t = std::clamp(t, 0.0f, 1.0f);
    return field(l[a]) + (field(l[b]) - field(l[a])) * t;
}

} // namespace

float pitchAt(const Config& config, float distance, float blend) {
    const float least = atDistance(config, distance, [](const ZoomLevel& l) { return l.pitchMin; });
    const float most = atDistance(config, distance, [](const ZoomLevel& l) { return l.pitchMax; });
    return least + (most - least) * blend;
}

float effectDetailAt(const Config& config, float distance) {
    const auto& l = config.levels;
    if (l.size() < 2) {
        return 1;
    }
    std::size_t a = 0;
    while (a < l.size() && l[a].distance > distance) {
        ++a;
    }
    a = a > 0 ? a - 1 : 0;
    const std::size_t b = std::min(a + 1, l.size() - 1);
    const float t = l[a].distance == l[b].distance ? 0 : std::clamp((l[a].distance - distance) / (l[a].distance - l[b].distance), 0.0f, 1.0f);
    return static_cast<float>(a) + t + 1;
}

float nearClipAt(const Config& config, float distance) {
    return atDistance(config, distance, [](const ZoomLevel& l) { return l.nearClip; });
}

float fovAt(const Config& config, float distance) {
    return atDistance(config, distance, [](const ZoomLevel& l) { return l.fov; });
}

int zoomLevelAt(const Config& config, float distance) {
    const auto& l = config.levels;
    for (std::size_t i = 0; i < l.size(); ++i) {
        if (l[i].distance <= distance) {
            return static_cast<int>(i);
        }
    }
    return static_cast<int>(l.size()) - 1;
}

} // namespace ts2::camera
