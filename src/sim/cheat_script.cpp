#include "sim/cheat_script.hpp"

#include "diag/log.hpp"
#include "sim/cheats.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <system_error>
#include <utility>

namespace ts2::sim {

namespace {

namespace fs = std::filesystem;

// Limits against broken files.
constexpr std::size_t kMaxFileBytes = 256 * 1024;
constexpr int kMaxFileLines = 20'000;  // with all it includes
constexpr int kMaxLogLines = 20;
constexpr std::size_t kMaxOutput = 5000;
constexpr std::size_t kMaxAsked = 1000;
constexpr int kMaxNesting = 16;
constexpr std::size_t kMaxNames = 2048;
constexpr std::size_t kMaxVariableLine = 2047;  // the game's own
constexpr std::size_t kMaxBlocks = 256;

CheatResult done() {
    CheatResult result;
    result.ok = true;
    return result;
}

CheatResult doneIf(bool ok) {
    CheatResult result;
    result.ok = ok;
    return result;
}

std::string_view firstWord(std::string_view line) {
    const auto start = std::ranges::find_if_not(line, isBlank);
    return {start, std::find_if(start, line.end(), isBlank)};
}

// The closing quote or bracket, or the first character after a plain word.
std::optional<std::size_t> wordEnd(std::string_view line, std::size_t start) {
    int brackets = 0;
    std::size_t i = start;
    for (; i < line.size(); ++i) {
        const char c = line[i];
        if (brackets == 0 && i != start && (c == '"' || c == '(')) {
            return i;
        }
        if (c == '"') {
            i = line.find('"', i + 1);
            if (i == std::string_view::npos) {
                return std::nullopt;
            }
            if (brackets == 0) {
                return i;
            }
        } else if (c == '(') {
            ++brackets;
        } else if (c == ')') {
            if (brackets == 0) {
                return std::nullopt;
            }
            if (--brackets == 0) {
                return i;
            }
        } else if (brackets == 0 && isBlank(c)) {
            return i;
        }
    }
    return brackets == 0 ? std::optional(i) : std::nullopt;
}

std::int64_t cutOff(float value) {
    return static_cast<std::int64_t>(std::clamp(value, -9.0e18f, 9.0e18f));
}

std::optional<CheatProperties::Value> propertyValue(std::string_view command, std::string_view word, const CheatNames& names) {
    const auto number = cheatNumber(word, names);
    if (!number) {
        return std::nullopt;
    }
    if (sameNoCase(command, "boolProp")) {
        return *number != 0;
    }
    if (sameNoCase(command, "floatProp")) {
        return *number;
    }
    if (sameNoCase(command, "sintProp")) {
        return static_cast<std::int32_t>(cutOff(*number));
    }
    return static_cast<std::uint32_t>(cutOff(*number));
}

CheatResult setProperty(CheatProperties& properties, const CheatWords& words, const CheatNames& names) {
    if (words.arguments != 2) {
        return {};
    }
    const auto value = propertyValue(words.all[0], words.all[2], names);
    if (!value || !properties.setValue(words.all[1], *value)) {
        return {};
    }
    if (!properties.postProcessing()) {
        properties.film = {};
    }
    return done();
}

CheatResult setAlias(CheatScript& script, const CheatWords& words) {
    if (words.arguments < 2 || words.arguments > 4 || (script.aliases.size() >= kMaxNames && !script.aliases.contains(words.all[1]))) {
        return {};
    }
    CheatScript::Alias alias;
    alias.text = words.all[2];
    alias.help = words.arguments > 2 ? std::string(words.all[3]) : "aliased to " + alias.text;
    script.aliases.insert_or_assign(std::string(words.all[1]), std::move(alias));
    return done();
}

CheatResult setVariable(CheatScript& script, const CheatWords& words, const CheatNames& names) {
    if (words.arguments != 2 || (script.variables.size() >= kMaxNames && !script.variables.contains(words.all[1]))) {
        return {};
    }
    std::string value(words.all[2]);
    if (sameNoCase(words.all[0], "setb")) {
        const auto on = cheatSwitch(value, names);
        if (!on) {
            return {};
        }
        value = *on ? "1" : "0";
    } else if (sameNoCase(words.all[0], "seti")) {
        const auto number = cheatWholeNumber(value, names);
        if (!number) {
            return {};
        }
        value = std::to_string(*number);
    }
    script.variables.insert_or_assign(std::string(words.all[1]), std::move(value));
    return done();
}

CheatResult startIf(CheatScript& script, const CheatWords& words, const CheatNames& names) {
    if (script.blocks.size() >= kMaxBlocks) {
        return {};
    }
    CheatScript::Block block;
    block.outerRuns = script.blocks.empty() || script.blocks.back().runs;
    if (block.outerRuns) {
        const auto on = words.arguments == 1 ? cheatSwitch(words.all[1], names) : std::nullopt;
        if (!on) {
            return {};
        }
        block.runs = block.taken = *on;
    }
    script.blocks.push_back(block);
    return done();
}

CheatResult nextBranch(CheatScript& script, const CheatWords& words, const CheatNames& names) {
    const bool isElse = sameNoCase(words.all[0], "else");
    if (script.blocks.empty() || script.blocks.back().hadElse || (isElse && words.all.size() != 1)) {
        return {};
    }
    CheatScript::Block& block = script.blocks.back();
    const bool mayRun = block.outerRuns && !block.taken;
    if (mayRun && !isElse) {
        const auto on = words.arguments == 1 ? cheatSwitch(words.all[1], names) : std::nullopt;
        if (!on) {
            return {};
        }
        block.runs = *on;
    } else {
        block.runs = mayRun;
    }
    block.taken = block.taken || block.runs;
    block.hadElse = isElse;
    return done();
}

CheatResult endIf(CheatScript& script, const CheatWords& words) {
    if (script.blocks.empty() || words.all.size() != 1) {
        return {};
    }
    script.blocks.pop_back();
    return done();
}

void report(CheatScript& script, const std::string& message) {
    if (script.logLinesLeft > 0) {
        --script.logLinesLeft;
        diag::info("cheats: " + message);
    }
}

bool isFileNameLetter(char c) {
    return isLetterOrDigit(c) || std::string_view("/\\ ._-+()[]'&,!").find(c) != std::string_view::npos;
}

// None for a path that could lead out of the folder.
std::optional<fs::path> includedFile(const fs::path& folder, std::string_view name) {
    if (folder.empty() || name.empty() || !std::ranges::all_of(name, isFileNameLetter)) {
        return std::nullopt;
    }
    fs::path file = folder;
    for (std::size_t at = 0; at <= name.size();) {
        const std::size_t end = std::min(name.find_first_of("/\\", at), name.size());
        const std::string_view part = name.substr(at, end - at);
        at = end + 1;
        if (part == ".") {
            continue;
        }
        if (part.find_first_not_of(". ") == std::string_view::npos) {
            return std::nullopt;
        }
        file /= part;
    }
    return file;
}

std::optional<std::string> readCheatFile(CheatScript& script, const fs::path& file) {
    std::error_code error;
    if (!fs::is_regular_file(file, error)) {
        return std::nullopt;
    }
    const auto size = fs::file_size(file, error);
    if (error || size > kMaxFileBytes) {
        report(script, std::format("{} is too long and was not run", diag::utf8(file.filename())));
        return std::nullopt;
    }
    std::ifstream in(file, std::ios::binary);
    std::string text(static_cast<std::size_t>(size), '\0');
    in.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(std::max<std::streamsize>(in.gcount(), 0)));
    return text;
}

std::string_view takeLine(std::string_view& text) {
    const std::size_t end = text.find_first_of("\r\n");
    const std::string_view line = text.substr(0, end);
    if (end == std::string_view::npos) {
        text = {};
        return line;
    }
    const bool pair = end + 1 < text.size() && text[end + 1] != text[end] && (text[end + 1] == '\r' || text[end + 1] == '\n');
    text.remove_prefix(end + (pair ? 2 : 1));
    return line;
}

void add(CheatResult& file, CheatResult&& line) {
    if (line.window == CheatResult::Window::Clear) {
        file.output.clear();
    }
    for (auto& text : line.output) {
        if (file.output.size() < kMaxOutput) {
            file.output.push_back(std::move(text));
        }
    }
    line.output.clear();
    auto inner = std::exchange(line.lines, {});
    if (line.familyFunds || line.request || line.terrainType || line.history || line.window != CheatResult::Window::None) {
        inner.push_back(std::move(line));
    }
    for (auto& asked : inner) {
        if (file.lines.size() < kMaxAsked) {
            file.lines.push_back(std::move(asked));
        }
    }
}

bool runFile(CheatProperties& properties, CheatLot* lot, const fs::path& file, std::string_view text, CheatResult* did);

CheatResult include(CheatProperties& properties, CheatLot* lot, const CheatWords& words, bool mayMiss) {
    CheatScript& script = properties.script;
    const auto file = words.arguments == 1 ? includedFile(script.folder, words.all[1]) : std::nullopt;
    if (!file || script.nesting >= kMaxNesting) {
        return {};
    }
    const auto text = readCheatFile(script, *file);
    if (!text) {
        return doneIf(mayMiss);
    }
    ++script.nesting;
    CheatResult result;
    result.ok = runFile(properties, lot, *file, *text, &result);
    --script.nesting;
    result.reported = !result.ok;
    return result;
}

std::optional<fs::path> typedFile(std::string_view name) {
    try {
        std::error_code error;
        fs::path file = fs::absolute(fs::path(std::u8string(name.begin(), name.end())), error);
        return error || file.parent_path().empty() ? std::nullopt : std::optional(std::move(file));
    } catch (const std::system_error&) {
        return std::nullopt;
    }
}

// The original runs a file from anywhere, also from within another file.
CheatResult runNamedFile(CheatProperties& properties, CheatLot* lot, const CheatWords& words) {
    CheatScript& script = properties.script;
    if (words.all.size() != 2) {
        return done();
    }
    if (!script.folder.empty()) {
        return include(properties, lot, words, false);
    }
    if (script.nesting >= kMaxNesting) {
        return {};
    }
    script.fileLinesLeft = kMaxFileLines;
    script.logLinesLeft = kMaxLogLines;
    const auto file = typedFile(words.all[1]);
    const auto text = file ? readCheatFile(script, *file) : std::nullopt;
    CheatResult result;
    if (!text) {
        result.output.push_back(std::format("{} can't be run. The file is missing or larger than {} KB.", words.all[1], kMaxFileBytes / 1024));
        return result;
    }
    ++script.nesting;
    result.ok = runFile(properties, lot, *file, *text, &result);
    --script.nesting;
    result.reported = script.logLinesLeft < kMaxLogLines;
    // BUGFIX: the original leaves an open comment of the file in force, so later lines do nothing.
    script.openComments = 0;
    return result;
}

bool runFile(CheatProperties& properties, CheatLot* lot, const fs::path& file, std::string_view text, CheatResult* did) {
    CheatScript& script = properties.script;
    const auto tell = [&](const std::string& message) {
        report(script, message);
        if (did != nullptr && did->output.size() < kMaxOutput) {
            did->output.push_back(message);
        }
    };
    const fs::path outerFolder = std::exchange(script.folder, file.parent_path());
    const std::size_t outerBlocks = script.blocks.size();
    const std::string name = diag::utf8(file.filename());
    // A long file counts for more lines, so including it again and again ends too.
    script.fileLinesLeft -= static_cast<int>(text.size() / 256);
    bool ok = true;
    bool inMacro = false;
    int number = 0;
    while (ok && !text.empty()) {
        ++number;
        const std::string_view line = takeLine(text);
        if (script.fileLinesLeft <= 0) {
            tell(std::format("{} is left at line {}, as the files have too many lines", name, number));
            ok = false;
            break;
        }
        --script.fileLinesLeft;
        // NeoTS2 has no macros. The lines of one must not run by themselves.
        if (inMacro) {
            inMacro = !sameNoCase(firstWord(line), "enddef");
            continue;
        }
        CheatResult result = runCheat(properties, lot, line);
        if (!result.unknown.empty()) {
            tell(std::format("{} line {}: NeoTS2 doesn't have the command {}", name, number, result.unknown.substr(0, 64)));
            inMacro = sameNoCase(result.unknown, "define");
            continue;
        }
        if (!result.ok && (result.output.empty() || result.reported)) {
            if (!result.reported) {
                tell(std::format("{} line {} has an error", name, number));
            }
            ok = script.ignoreErrors;
        }
        if (did != nullptr) {
            add(*did, std::move(result));
        }
    }
    if (ok && script.blocks.size() != outerBlocks) {
        tell(std::format("{} has an if without its endif", name));
        ok = false;
    }
    script.folder = outerFolder;
    return ok;
}

} // namespace

std::optional<CheatWords> cheatWords(std::string_view line) {
    CheatWords words;
    bool switches = false;
    for (std::size_t i = 0;;) {
        while (i < line.size() && isBlank(line[i])) {
            ++i;
        }
        if (i == line.size()) {
            return words;
        }
        const auto end = wordEnd(line, i);
        if (!end) {
            return std::nullopt;
        }
        const bool enclosed = line[i] == '"' || line[i] == '(';
        const std::string_view word = enclosed ? line.substr(i + 1, *end - i - 1) : line.substr(i, *end - i);
        if (!enclosed && word == "-") {
            return std::nullopt;
        }
        switches = switches || (!enclosed && isSwitch(word));
        if (!words.all.empty() && !switches) {
            ++words.arguments;
        }
        words.all.push_back(word);
        i = *end + (enclosed ? 1 : 0);
    }
}

bool isSwitch(std::string_view word) {
    return word.size() > 1 && word[0] == '-' && isLetter(word[1]);
}

std::optional<std::span<const std::string_view>> switchWords(const CheatWords& words, std::string_view name) {
    const auto found = std::ranges::find_if(words.all, [&](std::string_view word) { return sameNoCase(word, name); });
    if (found == words.all.end()) {
        return std::nullopt;
    }
    return std::span(found + 1, std::find_if(found + 1, words.all.end(), isSwitch));
}

std::string typedLine(std::string_view line) {
    std::string out(line);
    const std::size_t end = std::min(out.find(' '), out.size());
    out.erase(std::remove(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(end), '_'), out.begin() + static_cast<std::ptrdiff_t>(end));
    return out;
}

std::optional<std::string> withoutComments(CheatScript& script, std::string_view line) {
    std::string out;
    std::size_t kept = 0, from = 0;
    for (;;) {
        const std::size_t mark = line.find('#', from);
        const char next = mark != std::string_view::npos && mark + 1 < line.size() ? line[mark + 1] : '\0';
        if (next != '<' && next != '>') {
            if (script.openComments == 0) {
                out += line.substr(kept, mark == std::string_view::npos ? mark : mark - kept);
            }
            return out;
        }
        from = mark + 1;
        if (next == '<') {
            if (script.openComments == 0) {
                out += line.substr(kept, mark - kept);
            }
            ++script.openComments;
        } else if (script.openComments == 0) {
            return std::nullopt;
        } else if (--script.openComments == 0) {
            kept = from = mark + 2;
        }
    }
}

std::optional<std::string> withVariables(const CheatScript& script, std::string line) {
    if (line.find('$') == std::string::npos) {
        return line;
    }
    if (line.size() > kMaxVariableLine) {
        return std::nullopt;
    }
    std::string out;
    std::size_t at = 0;
    for (std::size_t mark = line.find('$'); mark != std::string::npos; mark = line.find('$', at)) {
        out.append(line, at, mark - at);
        at = mark + 1;
        if (at < line.size() && line[at] == '$') {
            out += '$';
            ++at;
            continue;
        }
        const bool braces = at < line.size() && line[at] == '{';
        at += braces ? 1 : 0;
        std::size_t end = at;
        while (end < line.size() && (isLetterOrDigit(line[end]) || line[end] == '_' || line[end] == ':')) {
            ++end;
        }
        if (end == at || (line[at] >= '0' && line[at] <= '9') || (braces && (end == line.size() || line[end] != '}'))) {
            return std::nullopt;
        }
        // A colon in front names the outermost variables, and all are kept there.
        const std::size_t name = line[at] == ':' ? at + 1 : at;
        const auto variable = script.variables.find(std::string_view(line).substr(name, end - name));
        if (variable == script.variables.end() || out.size() + variable->second.size() > kMaxVariableLine) {
            return std::nullopt;
        }
        out += braces ? variable->second : "(" + variable->second + ")";
        at = end + (braces ? 1 : 0);
    }
    out.append(line, at);
    return out;
}

bool isSkipped(const CheatScript& script, std::string_view line) {
    if (script.blocks.empty() || script.blocks.back().runs) {
        return false;
    }
    static constexpr std::array<std::string_view, 4> kBranches{"if", "elseif", "else", "endif"};
    return std::ranges::find(kBranches, firstWord(line)) == kBranches.end();
}

CheatNames cheatNames(const CheatProperties& properties) {
    return [&properties](std::string_view function, std::string_view name) -> std::optional<float> {
        if (function == "varExists") {
            return properties.script.variables.contains(name) ? 1.0f : 0.0f;
        }
        const auto value = properties.value(name);
        if (!value) {
            return std::nullopt;
        }
        if (const bool* on = std::get_if<bool>(&*value)) {
            return function == "boolProp" ? std::optional(*on ? 1.0f : 0.0f) : std::nullopt;
        }
        if (const float* number = std::get_if<float>(&*value)) {
            return function == "floatProp" ? std::optional(*number) : std::nullopt;
        }
        if (const auto* number = std::get_if<std::int32_t>(&*value)) {
            return function == "sintProp" ? std::optional(static_cast<float>(*number)) : std::nullopt;
        }
        return function == "intProp" || function == "uintProp" ? std::optional(static_cast<float>(std::get<std::uint32_t>(*value))) : std::nullopt;
    };
}

std::optional<CheatResult> runScriptCommand(CheatProperties& properties, CheatLot* lot, const CheatWords& words, const CheatNames& names) {
    CheatScript& script = properties.script;
    const auto is = [&](std::string_view command) { return sameNoCase(words.all[0], command); };
    if (is("boolProp") || is("intProp") || is("uintProp") || is("sintProp") || is("floatProp")) {
        return setProperty(properties, words, names);
    }
    if (is("alias")) {
        return setAlias(script, words);
    }
    if (is("set") || is("setb") || is("seti")) {
        return setVariable(script, words, names);
    }
    if (is("if")) {
        return startIf(script, words, names);
    }
    if (is("elseif") || is("else")) {
        return nextBranch(script, words, names);
    }
    if (is("endif")) {
        return endIf(script, words);
    }
    if (is("include") || is("sinclude")) {
        return include(properties, lot, words, is("sinclude"));
    }
    if (is("run")) {
        return runNamedFile(properties, lot, words);
    }
    if (is("ignoreErrors")) {
        const auto on = words.arguments == 1 ? cheatSwitch(words.all[1], names) : std::nullopt;
        script.ignoreErrors = on.value_or(script.ignoreErrors);
        return doneIf(on.has_value());
    }
    return std::nullopt;
}

void runStartupCheats(CheatProperties& properties, std::span<const fs::path> files) {
    for (const auto& file : files) {
        properties.script.fileLinesLeft = kMaxFileLines;
        properties.script.logLinesLeft = kMaxLogLines;
        const auto text = readCheatFile(properties.script, file);
        if (!text) {
            continue;
        }
        runFile(properties, nullptr, file, *text, nullptr);
        // BUGFIX: the original leaves an if without its endif, or an open comment, in force after the file, so later
        // lines do nothing.
        properties.script.dropUnfinished();
    }
}

} // namespace ts2::sim
