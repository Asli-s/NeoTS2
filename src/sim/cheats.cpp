#include "sim/cheats.hpp"

#include "sim/build_cheats.hpp"
#include "sim/cheat_value.hpp"
#include "sim/cheat_words.hpp"
#include "sim/clock.hpp"
#include "sim/sim_cheats.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <utility>

namespace ts2::sim {

namespace {

// A typed line is far shorter than this. Longer lines are not run, so a pasted file can't fill memory.
constexpr std::size_t kMaxLine = 4096;

// An alias may call itself.
constexpr int kMaxNesting = 16;
constexpr std::size_t kMaxProperties = 2048;

struct Command {
    std::string_view name;
    // The game's help text. One starting with '*' is hidden from help.
    std::string_view help;
    // For -all and for a single match, where it isn't the same.
    std::string_view full = {};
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
    {"gameVersion", "*Outputs the version of the Game."},
    {"help", "[wildcard] [-all]  Logs this help output.",
     "help [<nameOrPattern:string>]\n   Return help for all cheats, or all cheats matching the given pattern, or the\n   cheat with the given name. Options:\n   -all\n      Include the base parser commands as well as cheats."},
    {"hide", "*Hides the cheat window."},
    {"history", "*Lists history, -file:<filename> loads/saves command history, or -max:<int> sets max history, or -unix|-dos sets history style, or "},
    {"individualRoofSlopeAngle", "Slope Angle in Degrees [15 - 75] (45 is default)"},
    {"kaChing", "*Increases the amount of funds."},
    {"letterBox", "[X] letterbox the screen (add black borders on top and bottom). X is the letterbox value [0,0.4]. Must use 'boolProp enablePostProcessing true' first."},
    {"lockAspiration", "lockAspiration [on/off]: Locks/Unlocks the aspiration score of sims on the lot."},
    {"maxMotives", "Sets all the motives to maximum for all sims on the lot"},
    {"motherLode", "*Increases the amount of funds."},
    {"modifyNeighborhoodTerrain", "[on/off] toggle neighborhood terrain modification. Use cursor to select terrain, 'p'/'['/']'/'\\' to smooth, raise, lower, and level terrain respectively."},
    {"motiveDecay", "motiveDecay [on/off]: Turns motive decay on/off for all sims on the lot "},
    {"moveObjects", "[on|off] Allows user to move objects that are normally unmoveable."},
    {"PlumbBobToggle", "Toggle the showing of plumbBob"},
    {"roofSlopeAngle", "Slope Angle in Degrees [15 - 75] (45 is default)"},
    {"run", "*[absolutePath] Execute all cheats, line by line, in the specified file."},
    {"setHighestAllowedLevel", "[level] Sets the highest allowed level"},
    {"setHour", "[0-23] sets the hour of the day"},
    {"setLotLightingFile", "[filename.txt] or [clear] override some of the parameters present in the lighting.txt file with filename.txt file present in lights folder, clear clears if any file is present"},
    {"setQuarterTilePlacement", "args: [on | off] Turns quarter tile placement on/off."},
    {"showHeadlines", "[on|off] - Shows/Hides all thought bubbles, speech ballons etc"},
    {"slowMotion", "[0-8] slows the animation timer (0=normal speed)"},
    {"stretchSkeleton", "[factor] stretches skeleton of the selected Sim - factor=1.0 indicates no stretch (factor<1.0 makes shorter, factor>1.0 makes taller."},
    {"terrainType", "Changes terrain type (Temperate/Desert/Dirt/Concrete)"},
    {"unlockCareerRewards", "Unlocks all career reward objects for the selected sim."},
    {"vignette", "[centerX centerY X] Blur rendering from specified center (upper left is 0,0, lower right is 1,1).  X is the amoung of blurring [0,1]. Must use 'boolProp enablePostProcessing true' first."},
    {"vsync", "[on|off] Enables/disables vertical sync - can improve performance, but will sometimes cause visual artifacts if off"},
};

// Commands of the game's makers that do nothing.
constexpr std::string_view kSilent[] = {"metricsReset", "metricsReport", "metricsReportHtml", "perfWin", "perfLog", "perfLogPeaks",
                                        "perfLogStats", "perfCollect", "perfReset", "perfScopeAutoDisable", "perfLogLongFrames",
                                        "perfScopeDisable", "perfScopeEnable", "perfScopeVTuneDisable", "perfScopeVTuneEnable",
                                        "assertResponse", "argSpecTest", "PITextCvt"};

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

std::vector<Command> shownCommands(const CheatScript& script) {
    std::vector<Command> out;
    for (const auto& command : kCommands) {
        if (!command.help.starts_with('*') && !script.aliases.contains(command.name)) {
            out.push_back(command);
        }
    }
    for (const auto& [name, alias] : script.aliases) {
        if (!alias.help.starts_with('*')) {
            out.push_back({name, alias.help});
        }
    }
    std::ranges::stable_sort(out, NoCaseLess{}, &Command::name);
    return out;
}

// '*' stands for any characters and '?' for one.
bool matches(std::string_view name, std::string_view pattern) {
    std::size_t n = 0, p = 0;
    std::size_t star = std::string_view::npos, starName = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            starName = n;
        } else if (p < pattern.size() && (pattern[p] == '?' || lowerCase(pattern[p]) == lowerCase(name[n]))) {
            ++n;
            ++p;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            n = ++starName;
        } else {
            return false;
        }
    }
    return pattern.find_first_not_of('*', p) == std::string_view::npos;
}

// The game logs these lines in its cheat system's group, so each shows after "TSCheatSystem: ".
CheatResult help(const CheatScript& script, const CheatWords& words) {
    if (words.arguments > 1) {
        return {};
    }
    auto commands = shownCommands(script);
    if (words.arguments == 1) {
        std::erase_if(commands, [&](const Command& command) { return !matches(command.name, words.all[1]); });
    }
    CheatResult result;
    const auto all = switchWords(words, "-all"), html = switchWords(words, "-html");
    if (!commands.empty() && ((all && !all->empty()) || (html && !html->empty()))) {
        return result;
    }
    result.ok = true;
    const bool full = all || commands.size() == 1;
    for (const auto& command : commands) {
        // The game's text for help -html is missing.
        const bool own = !command.full.empty();
        const std::string_view text = own && html ? "no description" : own && full ? command.full : command.help;
        std::string line = std::format("TSCheatSystem: {:<20}: ", command.name);
        for (const char c : text) {
            if (c == '\n') {
                result.output.push_back(std::exchange(line, {}));
            } else {
                line += c;
            }
        }
        result.output.push_back(std::move(line));
    }
    return result;
}

char lowerLetter(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool startsWithAnyCase(std::string_view text, std::string_view start) {
    return text.size() >= start.size() &&
           std::equal(start.begin(), start.end(), text.begin(), [](char a, char b) { return lowerLetter(a) == lowerLetter(b); });
}

// bloom, vignette, letterBox and filmGrain: a number for each of `values` after the name, each brought into 0 to
// `most`. With another count of words the game does nothing, and the line still counts as done.
bool setFilm(const CheatProperties& properties, const std::vector<std::string_view>& args, const CheatNames& names, std::span<float> values, float most) {
    if (args.size() != values.size() + 1) {
        return true;
    }
    std::array<float, 4> read{};
    for (std::size_t i = 0; i < values.size() && i < read.size(); ++i) {
        const auto value = cheatNumber(args[i + 1], names);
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
bool setOnLot(CheatLot* lot, const std::vector<std::string_view>& args, const CheatNames& names, std::size_t field, std::int16_t whenOn, std::int16_t whenOff) {
    if (args.size() < 2) {
        return true;
    }
    const auto on = cheatSwitch(args[1], names);
    if (!on) {
        return false;
    }
    if (lot != nullptr) {
        forEachPerson(lot->world, [&](SimObject& sim) { sim.personData[field] = *on ? whenOn : whenOff; });
    }
    return true;
}

bool isOnByDefault(std::string_view name) {
    return std::ranges::any_of(kOnByDefault, [&](std::string_view on) { return sameNoCase(on, name); });
}

CheatResult runCommand(CheatProperties& properties, CheatLot* lot, const CheatWords& words);

CheatResult runAlias(CheatProperties& properties, CheatLot* lot, std::string line, const CheatWords& words) {
    for (std::size_t i = 1; i < words.all.size(); ++i) {
        line += ' ';
        line += words.all[i];
    }
    if (properties.script.nesting >= kMaxNesting) {
        return {};
    }
    ++properties.script.nesting;
    CheatResult result = runCheat(properties, lot, line);
    --properties.script.nesting;
    return result;
}

CheatResult runLine(CheatProperties& properties, CheatLot* lot, std::string_view line) {
    CheatResult nothing;
    nothing.ok = true;
    if (line.size() > kMaxLine) {
        return {};
    }
    const auto plain = withoutComments(properties.script, line);
    if (!plain) {
        return {};
    }
    if (isSkipped(properties.script, *plain)) {
        return nothing;
    }
    const auto full = withVariables(properties.script, *plain);
    const auto words = full ? cheatWords(*full) : std::nullopt;
    if (!words) {
        return {};
    }
    if (words->all.empty()) {
        return nothing;
    }
    const auto alias = properties.script.aliases.find(words->all[0]);
    return alias != properties.script.aliases.end() ? runAlias(properties, lot, alias->second.text, *words) : runCommand(properties, lot, *words);
}

} // namespace

bool CheatProperties::get(std::string_view name) const {
    const auto found = values_.find(name);
    if (found != values_.end()) {
        if (const bool* on = std::get_if<bool>(&found->second)) {
            return *on;
        }
    }
    return isOnByDefault(name);
}

bool CheatProperties::tileLocks() const {
    const auto found = values_.find("lockTiles");
    const bool* on = found != values_.end() ? std::get_if<bool>(&found->second) : nullptr;
    return on == nullptr || *on;
}

bool CheatProperties::isSet(std::string_view name) const {
    return values_.contains(name);
}

void CheatProperties::set(std::string_view name, bool value) {
    values_.insert_or_assign(std::string(name), value);
}

bool CheatProperties::setValue(std::string_view name, Value value) {
    if (values_.size() >= kMaxProperties && !values_.contains(name)) {
        return false;
    }
    values_.insert_or_assign(std::string(name), value);
    return true;
}

std::optional<CheatProperties::Value> CheatProperties::value(std::string_view name) const {
    const auto found = values_.find(name);
    if (found != values_.end()) {
        return found->second;
    }
    return isOnByDefault(name) ? std::optional<Value>(true) : std::nullopt;
}

CheatResult runCheat(CheatProperties& properties, CheatLot* lot, std::string_view line) {
    CheatResult result = runLine(properties, lot, line);
    const bool typed = properties.script.folder.empty();
    if (!result.ok && (result.output.empty() || result.reported || (typed && !result.unknown.empty()))) {
        properties.script.dropUnfinished();
    }
    return result;
}

namespace {

CheatResult runCommand(CheatProperties& properties, CheatLot* lot, const CheatWords& words) {
    CheatResult result;
    const auto& args = words.all;
    const std::string_view name = args[0];
    const CheatNames names = cheatNames(properties);
    if (auto done = runScriptCommand(properties, lot, words, names)) {
        return std::move(*done);
    }
    if (sameNoCase(name, "help")) {
        return help(properties.script, words);
    }
    if (sameNoCase(name, "history")) {
        return runHistory(properties.script, words, names);
    }
    if (sameNoCase(name, "gameVersion")) {
        result.ok = true;
        result.output.push_back("GameVersion: " + properties.gameVersion);
        return result;
    }
    if (sameNoCase(name, "setHighestAllowedLevel")) {
        const auto level = words.arguments == 1 ? cheatWholeNumber(args[1], names) : std::nullopt;
        result.ok = level.has_value();
        if (level) {
            properties.highestLevel = std::clamp<std::int32_t>(*level, content::kHighestOpenedLevel, content::kHighestAllowedLevel);
        }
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
        result.ok = setOnLot(lot, args, names, kMotivesPaused, 0, 2);
        return result;
    }
    if (sameNoCase(name, "setHour")) {
        if (args.size() < 2) {
            result.ok = true;
            return result;
        }
        const auto typed = cheatWholeNumber(args[1], names);
        if (!typed) {
            return result;
        }
        result.ok = true;
        const int hour = *typed;
        // The hour and minute 0 are set, the rest of the date is left as it is.
        if (hour >= 0 && hour < 24 && lot != nullptr && lot->globals.size() > global::kDaysPerMonth) {
            lot->globals[global::kHour] = static_cast<std::int16_t>(hour);
            lot->globals[global::kMinute] = 0;
            lot->globals[global::kDaysPerMonth] = kMonthDays;
            updateTimeOfDay(lot->globals);
        }
        return result;
    }
    if (sameNoCase(name, "bloom")) {
        result.ok = setFilm(properties, args, names, properties.film.bloom, 1);
        return result;
    }
    if (sameNoCase(name, "vignette")) {
        result.ok = setFilm(properties, args, names, properties.film.vignette, 1);
        return result;
    }
    if (sameNoCase(name, "letterBox")) {
        result.ok = setFilm(properties, args, names, {&properties.film.letterBox, 1}, 0.4f);
        return result;
    }
    if (sameNoCase(name, "filmGrain")) {
        result.ok = setFilm(properties, args, names, {&properties.film.grain, 1}, 1);
        return result;
    }
    if (sameNoCase(name, "slowMotion")) {
        // By slowness, 0 to 8. Any other number counts as 8.
        constexpr int kSteps[] = {200, 84, 42, 25, 12, 6, 3, 2, 1};
        result.ok = true;
        if (args.size() >= 2) {
            const auto value = cheatWholeNumber(args[1], names);
            result.ok = value.has_value();
            if (value) {
                properties.slowMotionStepMs = kSteps[std::min(static_cast<unsigned>(*value), 8u)];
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
        result.ok = setOnLot(lot, args, names, kAspirationLocked, 1, 0);
        return result;
    }
    if (sameNoCase(name, "modifyNeighborhoodTerrain")) {
        const auto on = args.size() > 1 ? cheatSwitch(args[1], names) : std::nullopt;
        result.ok = on || args.size() < 2;
        properties.modifyNeighborhoodTerrain = on.value_or(properties.modifyNeighborhoodTerrain);
        return result;
    }
    if (sameNoCase(name, "terrainType")) {
        result.ok = true;
        if (args.size() > 1 && lot == nullptr) {
            result.terrainType = std::string(args[1]);
        }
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
    if (sameNoCase(name, "setLotLightingFile")) {
        result.ok = true;
        if (lot != nullptr && args.size() == 2 && !args[1].empty()) {
            LotRequest request{LotRequest::What::LightingFile};
            request.file = sameNoCase(args[1], "clear") ? std::string() : std::string(args[1]);
            result.request = std::move(request);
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
        {"showHeadlines", "ShowHeadlines"}, {"AgeSimsCheat", "bAgeSimsCheat"}, {"addNeighborToFamilyCheat", "bAddNeighborToFamilyCheat"},
        {"vsync", "deviceVsynch"}};
    for (const auto& [command, property] : kSwitches) {
        if (sameNoCase(name, command)) {
            const auto on = args.size() >= 2 ? cheatSwitch(args[1], names) : std::nullopt;
            result.ok = on || args.size() < 2;
            if (on) {
                properties.set(property, *on);
            }
            return result;
        }
    }
    if (auto done = runSimCheat(args, lot, names)) {
        return std::move(*done);
    }
    if (auto done = runBuildCheat(args, lot, names)) {
        return std::move(*done);
    }
    if (std::ranges::any_of(kSilent, [&](std::string_view silent) { return sameNoCase(silent, name); })) {
        result.ok = true;
        return result;
    }
    result.output.emplace_back("Unknown command");
    result.unknown = name;
    return result;
}

} // namespace

std::optional<std::string_view> CheatCompletion::next(std::string_view typed, bool back, const CheatScript& script) {
    if (matches_.empty()) {
        for (const auto& command : shownCommands(script)) {
            if (startsWithAnyCase(command.name, typed)) {
                matches_.emplace_back(command.name);
            }
        }
        if (matches_.empty()) {
            return std::nullopt;
        }
        at_ = back ? matches_.size() - 1 : 0;
    }
    const std::string_view match = matches_[at_];
    at_ = back ? (at_ + matches_.size() - 1) % matches_.size() : (at_ + 1) % matches_.size();
    return match;
}

} // namespace ts2::sim
