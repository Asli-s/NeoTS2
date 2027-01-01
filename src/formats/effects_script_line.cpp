#include "formats/effects_script_line.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <utility>

namespace ts2::effects::script {

namespace {

// Limits that guard against broken files. The game's own effects stay far below.
constexpr std::size_t kLongestLine = 64 * 1024, kMostSamples = 256;
constexpr int kDeepestBrackets = 32, kDeepestComments = 64;

bool blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool digit(char c) { return c >= '0' && c <= '9'; }

struct Value {
    std::array<float, 4> parts{};
    std::size_t size = 1;
};

Value checked(Value value) {
    if (!std::all_of(value.parts.begin(), value.parts.end(), [](float v) { return std::isfinite(v); })) {
        throw LineError("a number is too large or divided by 0");
    }
    return value;
}

class Expression {
public:
    explicit Expression(std::string_view text) : text_(text) {}

    Value whole() {
        const Value value = list();
        skipBlanks();
        if (at_ != text_.size()) {
            throw LineError("can't read \"" + std::string(text_) + "\" as a number");
        }
        return value;
    }

private:
    Value list() {
        Value value = sum();
        while (take(',')) {
            const Value more = sum();
            if (value.size + more.size > value.parts.size()) {
                throw LineError("too many numbers in \"" + std::string(text_) + "\"");
            }
            std::copy_n(more.parts.begin(), more.size, value.parts.begin() + static_cast<std::ptrdiff_t>(value.size));
            value.size += more.size;
        }
        return value;
    }

    Value sum() {
        Value value = product();
        for (;;) {
            const bool plus = take('+');
            if (!plus && !take('-')) {
                return value;
            }
            const Value other = product();
            for (std::size_t i = 0; i < value.parts.size(); ++i) {
                value.parts[i] += plus ? other.parts[i] : -other.parts[i];
            }
            value.size = std::max(value.size, other.size);
            value = checked(value);
        }
    }

    Value product() {
        Value value = signedValue();
        for (;;) {
            const char sign = take('*') ? '*' : take('/') ? '/' : take('%') ? '%' : '\0';
            if (sign == '\0') {
                return value;
            }
            const Value other = signedValue();
            value.size = std::max(value.size, other.size);
            for (std::size_t i = 0; i < value.size; ++i) {
                float& part = value.parts[i];
                part = sign == '*' ? part * other.parts[i] : sign == '/' ? part / other.parts[i] : std::fmod(part, other.parts[i]);
            }
            value = checked(value);
        }
    }

    Value signedValue() {
        bool negative = false;
        for (;;) {
            if (take('-')) {
                negative = !negative;
            } else if (!take('+')) {
                break;
            }
        }
        Value value = operand();
        for (float& part : value.parts) {
            part = negative ? -part : part;
        }
        return value;
    }

    Value operand() {
        if (take('(')) {
            if (++depth_ > kDeepestBrackets) {
                throw LineError("too many brackets");
            }
            const Value value = list();
            if (!take(')')) {
                throw LineError("a ')' is missing");
            }
            --depth_;
            return value;
        }
        skipBlanks();
        const std::size_t start = at_;
        const auto skipDigits = [&] {
            while (at_ < text_.size() && digit(text_[at_])) {
                ++at_;
            }
        };
        if (at_ < text_.size() && letter(text_[at_])) {
            while (at_ < text_.size() && (letter(text_[at_]) || digit(text_[at_]))) {
                ++at_;
            }
            return named(text_.substr(start, at_ - start));
        }
        skipDigits();
        std::size_t digits = at_ - start;
        if (at_ < text_.size() && text_[at_] == '.') {
            const std::size_t point = ++at_;
            skipDigits();
            digits += at_ - point;
        }
        if (digits == 0) {
            throw LineError("can't read \"" + std::string(text_) + "\" as a number");
        }
        if (at_ < text_.size() && (text_[at_] == 'e' || text_[at_] == 'E')) {
            const std::size_t power = at_++;
            if (at_ < text_.size() && (text_[at_] == '+' || text_[at_] == '-')) {
                ++at_;
            }
            const std::size_t first = at_;
            skipDigits();
            if (at_ == first) {
                at_ = power;
            }
        }
        return checked({{std::strtof(std::string(text_.substr(start, at_ - start)).c_str(), nullptr)}, 1});
    }

    static Value named(std::string_view word) {
        if (word == "true" || word == "on") {
            return {{1}, 1};
        }
        if (word == "false" || word == "off") {
            return {{0}, 1};
        }
        if (word == "pi") {
            return {{std::numbers::pi_v<float>}, 1};
        }
        throw LineError("the word \"" + std::string(word) + "\" can't be used in a number yet");
    }

    void skipBlanks() {
        while (at_ < text_.size() && blank(text_[at_])) {
            ++at_;
        }
    }

    bool take(char c) {
        skipBlanks();
        if (at_ >= text_.size() || text_[at_] != c) {
            return false;
        }
        ++at_;
        return true;
    }

    std::string_view text_;
    std::size_t at_ = 0;
    int depth_ = 0;
};

Value parts(std::string_view word, std::size_t least, std::size_t most) {
    const Value value = Expression(word).whole();
    if (value.size < least || value.size > most) {
        throw LineError("\"" + std::string(word) + "\" has the wrong number of parts");
    }
    return value;
}

void checkCount(std::size_t count, std::size_t least, std::size_t most, std::string_view of) {
    if (count < least || count > most) {
        throw LineError(std::string(of) + (count < least ? " needs more values" : " has too many values"));
    }
}

} // namespace

std::string Comments::strip(std::string_view line) {
    std::string out;
    std::size_t at = 0;
    while (at < line.size()) {
        const std::size_t mark = line.find('#', at);
        if (depth_ == 0) {
            out += line.substr(at, mark == std::string_view::npos ? mark : mark - at);
        }
        if (mark == std::string_view::npos) {
            break;
        }
        const char next = mark + 1 < line.size() ? line[mark + 1] : '\0';
        if (next == '<') {
            if (++depth_ > kDeepestComments) {
                throw LineError("too many comments in each other");
            }
        } else if (next == '>' && depth_ > 0) {
            --depth_;
        } else if (next == '>') {
            throw LineError("a #> without its #<");
        } else {
            break;
        }
        at = mark + 2;
    }
    return out;
}

Line::Line(std::string_view text) {
    if (text.size() > kLongestLine) {
        throw LineError("the line is too long");
    }
    const auto add = [&](std::string word) {
        if (options_.empty()) {
            words_.push_back(std::move(word));
        } else {
            options_.back().values.push_back(std::move(word));
        }
    };
    std::size_t at = 0;
    while (at < text.size()) {
        const char c = text[at];
        if (blank(c)) {
            ++at;
        } else if (c == '"') {
            const std::size_t end = text.find('"', at + 1);
            if (end == std::string_view::npos) {
                throw LineError("an end quote is missing");
            }
            add(std::string(text.substr(at + 1, end - at - 1)));
            at = end + 1;
        } else if (c == '(') {
            std::size_t end = at + 1;
            for (int depth = 1; depth > 0; ++end) {
                if (end == text.size()) {
                    throw LineError("a ')' is missing");
                }
                depth += text[end] == '(' ? 1 : text[end] == ')' ? -1 : 0;
            }
            add(std::string(text.substr(at + 1, end - at - 2)));
            at = end;
        } else {
            const std::size_t start = at;
            while (at < text.size() && !blank(text[at]) && text[at] != '"' && text[at] != '(') {
                if (text[at] == ')') {
                    throw LineError("a ')' without its '('");
                }
                ++at;
            }
            const std::string_view word = text.substr(start, at - start);
            if (word == "-") {
                throw LineError("a '-' by itself");
            }
            if (!words_.empty() && word[0] == '-' && letter(word[1])) {
                options_.push_back({std::string(word.substr(1)), {}, false});
            } else {
                add(std::string(word));
            }
        }
    }
}

std::span<const std::string> Line::values(std::size_t least, std::size_t most) const {
    const auto own = std::span(words_).subspan(1);
    checkCount(own.size(), least, most, command());
    return own;
}

bool Line::has(std::string_view name, std::size_t least, std::size_t most, std::span<const std::string>& values) {
    const auto it = std::find_if(options_.begin(), options_.end(), [&](const Option& o) { return !o.used && o.name == name; });
    if (it == options_.end()) {
        return false;
    }
    it->used = true;
    checkCount(it->values.size(), least, most, "-" + it->name);
    values = it->values;
    return true;
}

std::span<const std::string> Line::option(std::string_view name, std::size_t least, std::size_t most) {
    std::span<const std::string> values;
    return has(name, least, most, values) ? values : std::span<const std::string>{};
}

bool Line::flag(std::string_view name) {
    std::span<const std::string> none;
    return has(name, 0, 0, none);
}

void Line::checkAllUsed() const {
    for (const Option& option : options_) {
        if (!option.used) {
            throw LineError("-" + option.name + " isn't known here, or is there twice");
        }
    }
}

float number(std::string_view word) { return parts(word, 1, 1).parts[0]; }

float number(std::string_view word, float lowest, float highest) {
    const float value = number(word);
    if (!(value >= lowest && value <= highest)) {
        throw LineError("\"" + std::string(word) + "\" is out of range");
    }
    return value;
}

std::int32_t whole(std::string_view word) {
    // The game's own rounding goes wrong past this, so no script can mean such a number.
    constexpr float kMost = 4194303;
    return static_cast<std::int32_t>(std::nearbyint(number(word, -kMost, kMost)));
}

bool yes(std::string_view word) { return number(word) != 0; }

std::array<float, 2> vec2(std::string_view word) {
    const Value value = parts(word, 1, 2);
    return {value.parts[0], value.parts[1]};
}

Vec3 vec3(std::string_view word) {
    const Value value = parts(word, 1, 3);
    return {value.parts[0], value.parts[1], value.parts[2]};
}

Vec3 colour(std::string_view word) {
    const Value value = parts(word, 3, 4);
    return {value.parts[0], value.parts[1], value.parts[2]};
}

std::array<float, 2> pair(std::span<const std::string> values) {
    const float first = number(values[0]);
    return {first, values.size() > 1 ? number(values[1]) : first};
}

std::array<float, 2> around(std::span<const std::string> values) {
    const float middle = number(values[0]), spread = values.size() > 1 ? number(values[1]) : 0;
    return {middle - spread, middle + spread};
}

std::uint8_t choice(std::string_view word, std::span<const Choice> choices) {
    const auto it = std::find_if(choices.begin(), choices.end(), [&](const Choice& c) { return c.word == word; });
    if (it == choices.end()) {
        throw LineError("\"" + std::string(word) + "\" isn't one of the words allowed here");
    }
    return it->value;
}

Curve samples(std::span<const std::string> values) {
    if (values.size() > kMostSamples) {
        throw LineError("too many values over a life");
    }
    Curve out;
    for (const std::string& value : values) {
        out.values.push_back(number(value));
    }
    if (std::adjacent_find(out.values.begin(), out.values.end(), std::not_equal_to<>{}) == out.values.end() && out.values.size() > 1) {
        out.values.resize(1);
    }
    return out;
}

Curve curve(Line& line, float whenEmpty) {
    Curve out;
    std::span<const std::string> wave;
    if (line.has("sin", 0, kAnyNumber, wave)) {
        constexpr float kTurn = 2 * std::numbers::pi_v<float>;
        if (wave.empty() && whenEmpty != 0) {
            out.values = {whenEmpty};
            return out;
        }
        out.packed = true;
        out.values = {1, kTurn, 0, 0};
        for (std::size_t i = 0; i < std::min(wave.size(), out.values.size()); ++i) {
            out.values[i] = number(wave[i]) * (i == 1 ? kTurn : 1);
            if (i < 2 && out.values[i] == 0) {
                throw LineError("the first two values of -sin can't be 0");
            }
        }
        return out;
    }
    out = samples(line.values(0, kAnyNumber));
    if (out.values.empty()) {
        out.values = {whenEmpty};
    }
    return out;
}

void scale(Curve& curve, float by) {
    const std::size_t scaled = curve.packed ? 1 : curve.values.size();
    for (std::size_t i = 0; i < std::min(scaled, curve.values.size()); ++i) {
        curve.values[i] *= by;
    }
}

Curve constant(float value) { return {{value}, false}; }

std::size_t wordCount(std::string_view text) {
    std::size_t count = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        count += !blank(text[i]) && (i == 0 || blank(text[i - 1])) ? 1 : 0;
    }
    return count;
}

} // namespace ts2::effects::script
