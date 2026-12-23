#include "scene/season_look.hpp"

#include "scene/builder.hpp"

#include <array>
#include <string_view>
#include <vector>

namespace ts2::scene {

namespace {

constexpr std::string_view kTag = "swx", kFar = "lod90";
constexpr std::size_t kTagLength = 5;
constexpr int kWinter = 3;

std::string tagged(const std::string& name, char digit) {
    std::string out = name;
    const auto far = lower(name).find(kFar);
    return out.insert(far == std::string::npos ? name.size() : far, std::string("SWX0") + digit);
}

// The digits to try for a look, the best first.
std::string digitsOf(const SeasonLook& look) {
    std::string digits;
    if (look.season == kWinter && look.snow && look.accumulation != 0) {
        digits = look.accumulation == 2 ? "65" : "5";
    }
    if (look.season >= 0 && look.season <= kWinter) {
        digits += static_cast<char>('1' + look.season);
    }
    return digits;
}

// A material name's parts as the game reads them: the model, the mesh group and up to two more. A name of
// two parts has no group.
std::vector<std::string> materialParts(const std::string& name) {
    std::vector<std::string> parts{""};
    for (const char c : name) {
        if (c == '_') {
            parts.emplace_back();
        } else {
            parts.back() += c;
        }
    }
    if (parts.size() == 2) {
        parts.insert(parts.begin() + 1, std::string{});
    }
    return parts;
}

std::string joined(const std::vector<std::string>& parts) {
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i == 1 && parts[i].empty()) {
            continue;
        }
        out += (i > 0 ? "_" : "") + parts[i];
    }
    return out;
}

} // namespace

SeasonLook seasonLook(const weather::Weather& weather) {
    using weather::Weather;
    constexpr int kSnow = 1;
    return {weather.values[Weather::kSeason], weather.values[Weather::kAccumulationType] == kSnow, weather.values[Weather::kAccumulationLevel]};
}

std::uint32_t weatherEffectState(const weather::Weather& weather, bool seasons) {
    using Weather = weather::Weather;
    if (!seasons) {
        return 1u << 13;
    }
    // The bit each value from `first` on sets, one after another.
    const auto bits = [&](Weather::Value value, std::int32_t first, int bit, int count) {
        const std::int64_t step = std::int64_t{weather.values[value]} - first;
        return step >= 0 && step < count ? 1u << (bit + step) : 0u;
    };
    return bits(Weather::kPrecipitationType, 1, 4, 3) | bits(Weather::kPrecipitationIntensity, 1, 7, 3) | bits(Weather::kSkyClarity, 1, 10, 1) |
           bits(Weather::kSeason, 0, 12, 4) | bits(Weather::kAccumulationLevel, 1, 16, 2) | bits(Weather::kAccumulationType, 1, 18, 1);
}

std::string withoutSeason(std::string name) {
    const auto at = lower(name).find(kTag);
    return at == std::string::npos ? name : name.erase(at, kTagLength);
}

std::string seasonModelName(const std::string& name, const SeasonLook& look, const std::function<bool(const std::string&)>& exists) {
    const std::string plain = withoutSeason(name);
    if (plain.empty()) {
        return plain;
    }
    for (const char digit : digitsOf(look)) {
        if (std::string dressed = tagged(plain, digit); exists(dressed)) {
            return dressed;
        }
    }
    return plain;
}

std::string seasonMaterialName(const std::string& name, const SeasonLook& look, const std::function<bool(const std::string&)>& exists) {
    auto plain = materialParts(name);
    // The game gives a season only to names of three or four parts, or of two, which have no group.
    if (plain.size() < 3 || plain.size() > 4 || plain[0].empty()) {
        return name;
    }
    plain[0] = withoutSeason(plain[0]);
    plain[1] = withoutSeason(plain[1]);
    for (const char digit : digitsOf(look)) {
        auto parts = plain;
        parts[0] = tagged(parts[0], digit);
        if (!parts[1].empty()) {
            parts[1] = tagged(parts[1], digit);
        }
        if (std::string dressed = joined(parts); exists(dressed)) {
            return dressed;
        }
    }
    return lower(name).find(kTag) == std::string::npos ? name : joined(plain);
}

std::string seasonExtraName(const std::string& name, const SeasonLook& look, const std::function<bool(const std::string&)>& exists) {
    if (look.season != kWinter || !look.snow || look.accumulation != 2 || name.empty()) {
        return {};
    }
    std::string extra = tagged(withoutSeason(name), '0');
    return lower(extra) != lower(name) && exists(extra) ? extra : std::string{};
}

std::string seasonPaintName(const std::string& name, const SeasonLook& look, const std::function<bool(const std::string&)>& exists) {
    if (!look.snow || look.accumulation < 1) {
        return name;
    }
    std::string snowy = name + (look.accumulation > 1 ? "-hsnow" : "-lsnow");
    return exists(snowy) ? snowy : name;
}

} // namespace ts2::scene
