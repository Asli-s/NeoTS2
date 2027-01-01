#pragma once

#include "formats/effects.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace ts2::effects {

struct ScriptReport {
    std::size_t effects = 0;  // how many it added or replaced
    std::string error;        // empty when all of it was read
    std::string file;         // where the error is, empty for the first file
    std::size_t line = 0;
};

// Gives the text of a script another one includes, or nothing when there is no such file. The name is from the first
// file's folder and as written, so it can lead out of it.
using OpenScript = std::function<std::optional<std::string>(std::string_view name)>;

// Adds the effects of an effect script, the text file main.fx, to `into`. An effect replaces one of its name and level. As
// in the original, an error ends the reading and the effects finished before it stay.
ScriptReport addScript(File& into, std::string_view text, const OpenScript& open = {});

} // namespace ts2::effects
