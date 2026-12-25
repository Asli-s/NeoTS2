#include "sim/build_cheats.hpp"

#include "sim/cheat_words.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace ts2::sim {

namespace {

using What = LotRequest::What;

// A word that is no number counts as 0.
float number(std::string_view word, float least, float most) {
    const float value = std::strtof(std::string(word).c_str(), nullptr);
    return std::isfinite(value) ? std::clamp(value, least, most) : least;
}

CheatResult ask(const CheatLot* lot, LotRequest request) {
    CheatResult result;
    result.ok = true;
    if (lot != nullptr) {
        result.request = request;
    }
    return result;
}

} // namespace

std::optional<CheatResult> runBuildCheat(std::span<const std::string_view> args, const CheatLot* lot) {
    constexpr float kFlattest = 15, kSteepest = 75;  // degrees
    constexpr float kShortest = 0.02f, kTallest = 50;
    struct Number {
        std::string_view command;
        What what;
        float least, most;
    };
    constexpr Number kNumbers[] = {{"roofSlopeAngle", What::AllRoofSlopes, kFlattest, kSteepest},
                                   {"individualRoofSlopeAngle", What::PickedRoofSlope, kFlattest, kSteepest},
                                   {"stretchSkeleton", What::StretchSkeleton, kShortest, kTallest}};
    for (const auto& n : kNumbers) {
        if (sameNoCase(args[0], n.command)) {
            return args.size() < 2 ? ask(nullptr, {}) : ask(lot, {n.what, number(args[1], n.least, n.most)});
        }
    }
    struct Delete {
        std::string_view command;
        What what;
    };
    static constexpr Delete kDeletes[] = {{"deleteAllWalls", What::DeleteWalls},
                                          {"deleteAllFences", What::DeleteFences},
                                          {"deleteAllHalfwalls", What::DeleteHalfWalls},
                                          {"deleteAllAwnings", What::DeleteAwnings},
                                          {"deleteAllObjects", What::DeleteObjects}};
    const auto found = std::ranges::find_if(kDeletes, [&](const Delete& d) { return sameNoCase(d.command, args[0]); });
    if (found == std::end(kDeletes)) {
        return std::nullopt;
    }
    const bool objects = found->what == What::DeleteObjects;
    const auto mode = lot != nullptr ? lot->mode : CheatLot::Mode::Other;
    if (mode != CheatLot::Mode::Build && !(objects && mode == CheatLot::Mode::Buy)) {
        CheatResult refused;
        refused.output.emplace_back("Must be in Build Mode to use a Build Mode Tool cheat.");
        return refused;
    }
    if (!objects) {
        return ask(lot, {found->what});
    }
    constexpr std::uint32_t kDoor = 8, kWindow = 9, kStairs = 10;
    const std::string_view word = args.size() >= 2 ? args[1] : std::string_view{};
    const std::uint32_t type = word == "doors" ? kDoor : word == "windows" ? kWindow : word == "stairs" ? kStairs : 0;
    return type != 0 ? ask(lot, {found->what, 0, type}) : ask(nullptr, {});
}

} // namespace ts2::sim
