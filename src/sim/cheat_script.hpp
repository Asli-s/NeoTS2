#pragma once

#include "sim/cheat_value.hpp"
#include "sim/cheat_words.hpp"

#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::sim {

class CheatProperties;
struct CheatLot;
struct CheatResult;

struct CheatScript {
    // help leaves out an alias whose help text starts with '*'.
    struct Alias {
        std::string text, help;
    };
    struct Block {
        bool outerRuns = true;
        bool taken = false;
        bool runs = false;
        bool hadElse = false;
    };
    std::map<std::string, Alias, NoCaseLess> aliases;
    std::map<std::string, std::string, std::less<>> variables;
    std::vector<Block> blocks;
    int openComments = 0;
    bool ignoreErrors = false;
    int nesting = 0;
    std::filesystem::path folder;  // the running file's, empty for a typed line
    int fileLinesLeft = 0;
    int logLinesLeft = 0;

    [[nodiscard]] bool isTyped() const { return folder.empty() && nesting == 0; }

    void dropUnfinished() {
        blocks.clear();
        openComments = 0;
    }
};

struct CheatWords {
    std::vector<std::string_view> all;  // the command's name first
    std::size_t arguments = 0;          // up to the first switch such as -on
};

// None for an open quote or bracket and for a dash alone.
std::optional<CheatWords> cheatWords(std::string_view line);

bool isSwitch(std::string_view word);

std::optional<std::span<const std::string_view>> switchWords(const CheatWords& words, std::string_view name);

// Drops the underscores before the first space, so move_objects is moveObjects.
std::string typedLine(std::string_view line);

// A comment runs from # to the end, or from #< to #>, which may be lines apart. None for a #> too many.
std::optional<std::string> withoutComments(CheatScript& script, std::string_view line);

// $name becomes its value in brackets, ${name} the plain value and $$ a dollar sign.
std::optional<std::string> withVariables(const CheatScript& script, std::string line);

bool isSkipped(const CheatScript& script, std::string_view line);

CheatNames cheatNames(const CheatProperties& properties);

// None for another command.
std::optional<CheatResult> runScriptCommand(CheatProperties& properties, CheatLot* lot, const CheatWords& words, const CheatNames& names);

void runStartupCheats(CheatProperties& properties, std::span<const std::filesystem::path> files);

} // namespace ts2::sim
