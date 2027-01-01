#pragma once

#include "formats/effects.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// One line of an effect script: a command word, its own values, then options with theirs.
namespace ts2::effects::script {

using Vec3 = std::array<float, 3>;

// A line that can't be read, which ends the script.
struct LineError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Takes the comments out of lines: `#` to the end of the line, and `#<` to `#>`, which can hold others and span lines.
class Comments {
public:
    std::string strip(std::string_view line);

private:
    int depth_ = 0;
};

class Line {
public:
    // Splits at blanks. Text in quotes or brackets is one word without them, and `-` with a letter after it is an option.
    explicit Line(std::string_view text);

    [[nodiscard]] bool empty() const { return words_.empty(); }
    [[nodiscard]] const std::string& command() const { return words_.front(); }

    // Each throws when there are fewer or more values.
    [[nodiscard]] std::span<const std::string> values(std::size_t least, std::size_t most) const;
    [[nodiscard]] const std::string& onlyValue() const { return values(1, 1).front(); }

    // Empty when there is no such option, so an option that can have no values needs `has` instead.
    [[nodiscard]] std::span<const std::string> option(std::string_view name, std::size_t least, std::size_t most);
    [[nodiscard]] bool has(std::string_view name, std::size_t least, std::size_t most, std::span<const std::string>& values);
    [[nodiscard]] bool flag(std::string_view name);

    // Throws when an option was not asked for: it is unknown or given twice.
    void checkAllUsed() const;

private:
    struct Option {
        std::string name;
        std::vector<std::string> values;
        bool used = false;
    };
    std::vector<std::string> words_;
    std::vector<Option> options_;
};

inline constexpr std::size_t kAnyNumber = static_cast<std::size_t>(-1);

// Each reads a word as a sum such as "(1 + 2) * 3" or a list such as "0, 0, 0.5", and throws when it isn't what was
// asked for, isn't finite or is out of its range.
float number(std::string_view word);
float number(std::string_view word, float lowest, float highest);
std::int32_t whole(std::string_view word);
bool yes(std::string_view word);
std::array<float, 2> vec2(std::string_view word);  // missing parts are 0
Vec3 vec3(std::string_view word);                  // missing parts are 0
Vec3 colour(std::string_view word);                // 3 parts, or 4 with the last one unused
// Two values, the second the first again when it is missing.
std::array<float, 2> pair(std::span<const std::string> values);
// The range `first - second` to `first + second`. The second is 0 when it is missing.
std::array<float, 2> around(std::span<const std::string> values);

struct Choice {
    std::string_view word;
    std::uint8_t value;
};
std::uint8_t choice(std::string_view word, std::span<const Choice> choices);

// The line's own values as samples, or with the option -sin a wave's strength, times per life, start and middle.
Curve curve(Line& line, float whenEmpty = 0);
Curve samples(std::span<const std::string> values);
void scale(Curve& curve, float by);
Curve constant(float value);

// How many words the text has, split at blanks alone.
std::size_t wordCount(std::string_view text);

} // namespace ts2::effects::script
