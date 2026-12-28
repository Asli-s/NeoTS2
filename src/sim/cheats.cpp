#include "sim/cheats.hpp"

#include "sim/build_cheats.hpp"
#include "sim/cheat_words.hpp"
#include "sim/clock.hpp"
#include "sim/sim_cheats.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <iterator>
#include <optional>
#include <utility>

namespace ts2::sim {

namespace {

// A typed line is far shorter than this. Longer lines are not run, so a pasted file can't fill memory.
constexpr std::size_t kMaxLine = 4096;

// The line's words, split at spaces and tabs. A word in double quotes may hold spaces.
std::vector<std::string_view> words(std::string_view line) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
            ++i;
        }
        if (i == line.size()) {
            break;
        }
        if (line[i] == '"') {
            const std::size_t end = line.find('"', i + 1);
            const std::size_t stop = end == std::string_view::npos ? line.size() : end;
            out.push_back(line.substr(i + 1, stop - i - 1));
            i = end == std::string_view::npos ? line.size() : end + 1;
            continue;
        }
        const std::size_t start = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t') {
            ++i;
        }
        out.push_back(line.substr(start, i - start));
    }
    return out;
}

struct Command {
    std::string_view name;
    // The game's help text. One starting with '*' is hidden from help.
    std::string_view help;
};

// The game's own help texts, sorted by name as help lists them.
constexpr Command kCommands[] = {
    {"addNeighborToFamilyCheat", "Usage:  addNeighborToFamilyCheat <on|off>"},
    {"AgeSimsCheat", "Usage:  AgeSimsCheat <on|off>"},
    {"aging", "[on|off] - Turns aging on or off"},
    {"aspirationLevel", "Sets the aspiration level of the selected sim [0-5]."},
    {"aspirationPoints", "[num] give the selected sim some extra aspiration reward points."},
    {"bloom", "[R G B X] Changes color of screen visual. RGB is color [0,1], and X is the bloom amount [0,1]. Must use 'boolProp enablePostProcessing true' first."},
    {"boolProp", "*<name:string> <value:bool>"},
    {"bugJarTimeDecay", "[on|off] - toggle if bugs in jar can live forever or not"},
    {"changeLotClassification", "[low | middle | high ]"},
    {"changeLotZoning", "[residential | community | greek | dorm | secretsociety | secretvacationlot | hotel | secrethobbylot | apartmentbase | apartmentsublot | secretwitchlot ] changes the zoning type of the lot."},
    {"clear", "*Clears the text in the cheat window."},
    {"clearLotClassValue", "[clears lotclass value and override flag ]"},
    {"deleteAllAwnings", "Remove all awnings"},
    {"deleteAllFences", "Remove all fences"},
    {"deleteAllHalfwalls", "Remove all half walls that can be deleted"},
    {"deleteAllObjects", "[arg] doors/windows/stairs"},
    {"deleteAllWalls", "Remove all walls that can be deleted"},
    {"disablePuppyKittenAging", "[on|off] - turns the disabling of puppy/kitten aging on or off"},
    {"expand", "Expands or contracts the output portion of the cheat console."},
    {"faceBlendLimits", "[-on|-off] turns on / off facial blending limits"},
    {"familyFunds", "Use 'familyFunds [familyName][value]' to set the amount of funds.  Use 'familyFunds [familyName] [+/-][value]' to add/subtract from current funds."},
    {"filmGrain", "[X] X is the film grain value [0,1]. Must use 'boolProp enablePostProcessing true' first."},
    {"forcetwins", "Force the selected pregnant sim to have twins."},
    {"help", "[wildcard] [-all]  Logs this help output."},
    {"hide", "*Hides the cheat window."},
    {"individualRoofSlopeAngle", "Slope Angle in Degrees [15 - 75] (45 is default)"},
    {"kaChing", "*Increases the amount of funds."},
    {"letterBox", "[X] letterbox the screen (add black borders on top and bottom). X is the letterbox value [0,0.4]. Must use 'boolProp enablePostProcessing true' first."},
    {"lockAspiration", "lockAspiration [on/off]: Locks/Unlocks the aspiration score of sims on the lot."},
    {"maxMotives", "Sets all the motives to maximum for all sims on the lot"},
    {"motherLode", "*Increases the amount of funds."},
    {"motiveDecay", "motiveDecay [on/off]: Turns motive decay on/off for all sims on the lot "},
    {"moveObjects", "[on|off] Allows user to move objects that are normally unmoveable."},
    {"PlumbBobToggle", "Toggle the showing of plumbBob"},
    {"roofSlopeAngle", "Slope Angle in Degrees [15 - 75] (45 is default)"},
    {"setHour", "[0-23] sets the hour of the day"},
    {"setQuarterTilePlacement", "args: [on | off] Turns quarter tile placement on/off."},
    {"showHeadlines", "[on|off] - Shows/Hides all thought bubbles, speech ballons etc"},
    {"slowMotion", "[0-8] slows the animation timer (0=normal speed)"},
    {"stretchSkeleton", "[factor] stretches skeleton of the selected Sim - factor=1.0 indicates no stretch (factor<1.0 makes shorter, factor>1.0 makes taller."},
    {"unlockCareerRewards", "Unlocks all career reward objects for the selected sim."},
    {"vignette", "[centerX centerY X] Blur rendering from specified center (upper left is 0,0, lower right is 1,1).  X is the amoung of blurring [0,1]. Must use 'boolProp enablePostProcessing true' first."},
};

constexpr std::string_view kQuarterTiles = "quarterTilePlacementEnabled";
constexpr std::string_view kOnByDefault[] = {"snapObjectsToGrid", "ShowHeadlines"};

// Person data 0x1D: 2 stops a Sim's motives from decaying and from moving by their motive changes.
constexpr std::size_t kMotivesPaused = 0x1D;
// Person data 0xC1: 1 keeps the Sim's aspiration score where it is.
constexpr std::size_t kAspirationLocked = 0xC1;
// maxMotives leaves these motives alone and sets every other of the 16 to 100.
constexpr std::size_t kMotivesKept[] = {2, 10, 11, 12, 13};
// Setting the time also gives months their 30 days.
constexpr std::int16_t kMonthDays = 30;

// Each command whose help text isn't hidden, as "name: text" with the name padded to 20. The game
// logs them in its cheat system's group, so each line shows after "TSCheatSystem: ".
std::vector<std::string> helpLines() {
    std::vector<std::string> out;
    for (const auto& command : kCommands) {
        if (!command.help.starts_with('*')) {
            out.push_back(std::format("TSCheatSystem: {:<20}: {}", command.name, command.help));
        }
    }
    return out;
}

// A plain decimal number. What the game makes of other words is not known yet.
std::optional<float> numberValue(std::string_view word) {
    const std::string text(word);
    char* end = nullptr;
    const float value = std::strtof(text.c_str(), &end);
    if (text.empty() || end != text.c_str() + text.size() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

// bloom, vignette, letterBox and filmGrain: a number for each of `values` after the name, each brought into 0 to
// `most`. With another count of words the game does nothing, and the line still counts as done.
bool setFilm(const CheatProperties& properties, const std::vector<std::string_view>& args, std::span<float> values, float most) {
    if (args.size() != values.size() + 1) {
        return true;
    }
    std::array<float, 4> read{};
    for (std::size_t i = 0; i < values.size() && i < read.size(); ++i) {
        const auto value = numberValue(args[i + 1]);
        if (!value) {
            return false;
        }
        read[i] = std::clamp(*value, 0.0f, most);
    }
    if (properties.postProcessing()) {
        std::copy_n(read.begin(), std::min(values.size(), read.size()), values.begin());
    }
    return true;
}

// Each person on the lot, as the lot's cheats go over them.
template <class F>
void forEachPerson(World& lot, F visit) {
    for (SimObject* sim = lot.nextAfter(INT16_MIN, [](const SimObject& o) { return o.isPerson(); }); sim != nullptr;
         sim = lot.nextAfter(sim->id, [](const SimObject& o) { return o.isPerson(); })) {
        visit(*sim);
    }
}

// motiveDecay and lockAspiration: an on/off word after the name sets a person data field on every
// person on the lot. Without one the game does nothing, and the line still counts as done.
bool setOnLot(CheatLot* lot, const std::vector<std::string_view>& args, std::size_t field, std::int16_t whenOn, std::int16_t whenOff) {
    if (args.size() < 2) {
        return true;
    }
    const auto on = boolValue(args[1]);
    if (!on) {
        return false;
    }
    if (lot != nullptr) {
        forEachPerson(lot->world, [&](SimObject& sim) { sim.personData[field] = *on ? whenOn : whenOff; });
    }
    return true;
}

} // namespace

bool CheatProperties::NoCase::operator()(std::string_view a, std::string_view b) const {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) { return lowerCase(x) < lowerCase(y); });
}

bool CheatProperties::get(std::string_view name) const {
    const auto found = values_.find(name);
    if (found != values_.end()) {
        return found->second;
    }
    return std::ranges::any_of(kOnByDefault, [&](std::string_view on) { return sameNoCase(on, name); });
}

void CheatProperties::set(std::string_view name, bool value) {
    values_.insert_or_assign(std::string(name), value);
}

CheatResult runCheat(CheatProperties& properties, CheatLot* lot, std::string_view line) {
    CheatResult result;
    if (line.size() > kMaxLine) {
        return result;
    }
    const auto args = words(line);
    if (args.empty()) {
        result.ok = true;
        return result;
    }
    const std::string_view name = args[0];
    if (sameNoCase(name, "boolProp")) {
        // Only the form that sets a property is kept. The one that reads it isn't known yet.
        if (args.size() == 3) {
            if (const auto value = boolValue(args[2])) {
                properties.set(args[1], *value);
                if (!properties.postProcessing()) {
                    properties.film = {};
                }
                result.ok = true;
            }
        }
        return result;
    }
    if (sameNoCase(name, "help")) {
        result.ok = true;
        result.output = helpLines();
        return result;
    }
    if (sameNoCase(name, "expand") || sameNoCase(name, "clear") || sameNoCase(name, "hide")) {
        result.ok = true;
        result.window = sameNoCase(name, "expand")  ? CheatResult::Window::Expand
                        : sameNoCase(name, "clear") ? CheatResult::Window::Clear
                                                    : CheatResult::Window::Hide;
        return result;
    }
    if (sameNoCase(name, "maxMotives")) {
        result.ok = true;
        if (lot != nullptr) {
            forEachPerson(lot->world, [](SimObject& sim) {
                for (std::size_t motive = 0; motive < kMotiveCount; ++motive) {
                    if (std::ranges::find(kMotivesKept, motive) == std::end(kMotivesKept)) {
                        sim.motives[motive] = 100.0f;
                    }
                }
            });
        }
        return result;
    }
    if (sameNoCase(name, "kaChing") || sameNoCase(name, "motherLode")) {
        constexpr std::int64_t kMostFunds = 9'999'999;
        result.ok = true;
        if (lot != nullptr) {
            const std::int64_t given = sameNoCase(name, "kaChing") ? 1'000 : 50'000;
            setFunds(lot->globals, static_cast<std::int32_t>(std::min(funds(lot->globals) + given, kMostFunds)));
        }
        return result;
    }
    if (sameNoCase(name, "familyFunds")) {
        result.ok = true;
        const auto change = args.size() >= 3 ? readFundsChange(args[1], args[2]) : std::nullopt;
        if (change && lot != nullptr) {
            changeFamilyFunds(lot->world, lot->globals, *change);
        } else {
            result.familyFunds = change;
        }
        return result;
    }
    if (sameNoCase(name, "motiveDecay")) {
        result.ok = setOnLot(lot, args, kMotivesPaused, 0, 2);
        return result;
    }
    if (sameNoCase(name, "setHour")) {
        // The hour must be digits alone. What the game makes of other words is not known yet.
        if (args.size() < 2) {
            result.ok = true;
            return result;
        }
        const std::string_view word = args[1];
        if (word.empty() || word.size() > 9 || !std::ranges::all_of(word, [](char c) { return c >= '0' && c <= '9'; })) {
            return result;
        }
        result.ok = true;
        const int hour = std::stoi(std::string(word));
        // The hour and minute 0 are set, the rest of the date is left as it is.
        if (hour < 24 && lot != nullptr && lot->globals.size() > global::kDaysPerMonth) {
            lot->globals[global::kHour] = static_cast<std::int16_t>(hour);
            lot->globals[global::kMinute] = 0;
            lot->globals[global::kDaysPerMonth] = kMonthDays;
            updateTimeOfDay(lot->globals);
        }
        return result;
    }
    if (sameNoCase(name, "bloom")) {
        result.ok = setFilm(properties, args, properties.film.bloom, 1);
        return result;
    }
    if (sameNoCase(name, "vignette")) {
        result.ok = setFilm(properties, args, properties.film.vignette, 1);
        return result;
    }
    if (sameNoCase(name, "letterBox")) {
        result.ok = setFilm(properties, args, {&properties.film.letterBox, 1}, 0.4f);
        return result;
    }
    if (sameNoCase(name, "filmGrain")) {
        result.ok = setFilm(properties, args, {&properties.film.grain, 1}, 1);
        return result;
    }
    if (sameNoCase(name, "slowMotion")) {
        // The step for each slowness, 0 to 8. Anything past 8 is taken as 8.
        constexpr int kSteps[] = {200, 84, 42, 25, 12, 6, 3, 2, 1};
        result.ok = true;
        if (args.size() >= 2) {
            const auto value = numberValue(args[1]);
            result.ok = value && *value >= 0;
            if (result.ok) {
                properties.slowMotionStepMs = kSteps[static_cast<std::size_t>(std::min(*value, 8.0f))];
            }
        }
        return result;
    }
    if (sameNoCase(name, "PlumbBobToggle")) {
        // The plumbob's own tree shows or hides it. The game doesn't read the words after the name.
        constexpr std::uint32_t kPlumbBob = 0xF37E5AE0;
        result.ok = true;
        if (lot != nullptr && lot->runTree) {
            lot->runTree(kPlumbBob, "PlumbBobToggle - Cheat");
        }
        return result;
    }
    if (sameNoCase(name, "lockAspiration")) {
        result.ok = setOnLot(lot, args, kAspirationLocked, 1, 0);
        return result;
    }
    if (sameNoCase(name, "moveObjects")) {
        // Without a lot the game doesn't look at the word.
        const auto on = lot != nullptr && words.arguments == 1 ? cheatSwitch(args[1], names) : std::nullopt;
        result.ok = lot == nullptr || on;
        properties.moveObjects = on.value_or(properties.moveObjects);
        return result;
    }
    if (sameNoCase(name, "faceBlendLimits")) {
        // With both, on wins.
        const auto typed = [&](std::string_view option) {
            return std::any_of(args.begin() + 1, args.end(), [&](std::string_view word) { return sameNoCase(word, option); });
        };
        result.ok = true;
        if (typed("-on") || typed("-off")) {
            properties.faceBlendLimits = typed("-on");
        }
        return result;
    }
    if (sameNoCase(name, "setQuarterTilePlacement")) {
        // Only a single "on" or "off" changes it, not true or false. What the game writes in its window
        // for other words is not known yet.
        result.ok = true;
        if (args.size() == 2 && (sameNoCase(args[1], "on") || sameNoCase(args[1], "off"))) {
            properties.set(kQuarterTiles, sameNoCase(args[1], "on"));
        }
        return result;
    }
    constexpr std::pair<std::string_view, const char*> kSwitches[] = {
        {"showHeadlines", "ShowHeadlines"}, {"AgeSimsCheat", "bAgeSimsCheat"}, {"addNeighborToFamilyCheat", "bAddNeighborToFamilyCheat"}};
    for (const auto& [command, property] : kSwitches) {
        if (sameNoCase(name, command)) {
            const auto on = args.size() >= 2 ? boolValue(args[1]) : std::nullopt;
            result.ok = on || args.size() < 2;
            if (on) {
                properties.set(property, *on);
            }
            return result;
        }
    }
    if (auto done = runSimCheat(args, lot)) {
        return std::move(*done);
    }
    if (auto done = runBuildCheat(args, lot)) {
        return std::move(*done);
    }
    result.output.emplace_back("Unknown command");
    return result;
}

} // namespace ts2::sim
