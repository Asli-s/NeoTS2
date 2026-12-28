#include "content/material_shine.hpp"

#include "formats/rcol.hpp"
#include "parse_float.hpp"

#include <algorithm>
#include <cmath>
#include <exception>
#include <format>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>

namespace ts2::content {

namespace {

constexpr const char *kHighlight = "stdMatSpecCoef", *kPower = "stdMatSpecPower";
constexpr const char *kMode = "stdMatEnvCubeMode", *kRoom = "stdMatEnvCubeTextureName", *kMirror = "stdMatEnvCubeCoef";
constexpr const char *kBlur = "stdMatEnvCubeBlurFactor", *kLocked = "stdMatEnvCubeLockedToCamera";
constexpr const char* kKitchen = "reflectionkitchenhighcontrast-envcube";
constexpr float kMostHighlight = 0.8f, kMostMirror = 0.65f, kSoft = 8, kSharp = 60;
// The game draws nothing below these.
constexpr float kLeastHighlight = 0.1f, kLeastMirror = 0.001f;

rcol::Resource read(std::span<const std::uint8_t> txmt) {
    rcol::Resource resource = rcol::read(txmt);
    const auto* material = resource.blocks.size() == 1 ? std::get_if<rcol::Material>(&resource.blocks[0]) : nullptr;
    if (material == nullptr || material->type != "StandardMaterial") {
        throw std::runtime_error("the material's shine can't be changed");
    }
    return resource;
}

using Properties = std::vector<std::pair<std::string, std::string>>;

std::string valueOf(const Properties& properties, std::string_view name) {
    // The last one counts when a broken file has a name twice (see scenegraph::parseMaterial).
    const auto found = std::find_if(properties.rbegin(), properties.rend(), [&](const auto& p) { return p.first == name; });
    return found != properties.rend() ? found->second : std::string();
}

// The game's own materials have their properties in the order of the alphabet.
void put(Properties& properties, std::string_view name, std::string value) {
    bool had = false;
    for (auto& [key, text] : properties) {
        if (key == name) {
            text = value;
            had = true;
        }
    }
    if (had) {
        return;
    }
    const auto after = std::ranges::find_if(properties, [&](const auto& p) { return p.first > name; });
    properties.emplace(after, std::string(name), std::move(value));
}

float number(std::string_view text) {
    text.remove_prefix(std::min(text.find_first_not_of(" \t"), text.size()));
    const auto value = parseLeadingFloat(text);
    return value && std::isfinite(*value) ? *value : 0;
}

float average(std::string_view text) {
    float sum = 0;
    for (int i = 0; i < 3; ++i) {
        const std::size_t end = std::min(text.find(','), text.size());
        sum += number(text.substr(0, end));
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return sum / 3;
}

std::string grey(float value) {
    return std::format("{0:.3f},{0:.3f},{0:.3f}", value);
}

float place(float value) {
    return std::isfinite(value) ? std::clamp(value, 0.0f, 1.0f) : 0;
}

void setGloss(Properties& own, float gloss) {
    put(own, kHighlight, gloss > 0 ? grey(kLeastHighlight + (kMostHighlight - kLeastHighlight) * gloss) : "0,0,0");
    put(own, kPower, std::format("{:.1f}", kSoft * std::pow(kSharp / kSoft, gloss)));
}

void setMirror(rcol::Material& material, float strength) {
    Properties& own = material.properties;
    const float mirror = kMostMirror * strength * strength;
    const std::string had = valueOf(own, kRoom);
    if (mirror < kLeastMirror) {
        put(own, kMode, "none");
        put(own, kMirror, "0,0,0");
        std::erase_if(own, [](const auto& p) { return p.first == kRoom; });
        if (!had.empty() && valueOf(own, "stdMatBaseTextureName") != had) {
            std::erase(material.textures, had);
        }
        return;
    }
    put(own, kMode, "reflection");
    put(own, kMirror, grey(mirror));
    if (had.empty()) {
        put(own, kRoom, kKitchen);
        material.textures.insert(std::ranges::upper_bound(material.textures, kKitchen), kKitchen);
    }
    for (const auto& [name, usual] : {std::pair{kBlur, "0.000000"}, std::pair{kLocked, "0"}}) {
        if (valueOf(own, name).empty()) {
            put(own, name, usual);
        }
    }
}

} // namespace

std::optional<Shine> shineOf(std::span<const std::uint8_t> txmt) {
    try {
        const auto resource = read(txmt);
        const Properties& own = std::get<rcol::Material>(resource.blocks[0]).properties;
        const std::string mode = valueOf(own, kMode);
        const float mirror = average(valueOf(own, kMirror)), highlight = average(valueOf(own, kHighlight));
        const bool mirrors = !mode.empty() && mode != "none" && !valueOf(own, kRoom).empty() && mirror >= kLeastMirror;
        const bool shines = number(valueOf(own, kPower)) > 1 && highlight > kLeastHighlight;
        return Shine{shines ? std::min((highlight - kLeastHighlight) / (kMostHighlight - kLeastHighlight), 1.0f) : 0,
                     mirrors ? std::sqrt(std::min(mirror / kMostMirror, 1.0f)) : 0};
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::vector<std::uint8_t> withShine(std::span<const std::uint8_t> txmt, const ShineChange& change) {
    rcol::Resource resource = read(txmt);
    auto& material = std::get<rcol::Material>(resource.blocks[0]);
    if (change.gloss) {
        setGloss(material.properties, place(*change.gloss));
    }
    if (change.mirror) {
        setMirror(material, place(*change.mirror));
    }
    return rcol::write(resource);
}

std::string_view shineName(const Shine& shine) {
    constexpr float kSeen = 0.1f, kMetal = 0.5f;
    return shine.mirror >= kMetal ? "Metallic" : shine.gloss >= kSeen || shine.mirror >= kSeen ? "Glossy" : "Matte";
}

} // namespace ts2::content
