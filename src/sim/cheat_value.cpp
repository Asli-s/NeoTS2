#include "sim/cheat_value.hpp"

#include "parse_float.hpp"
#include "sim/cheat_words.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace ts2::sim {

namespace {

// A broken file can't use up the stack.
constexpr int kMaxNesting = 64;
constexpr std::size_t kMostElements = 4;

// A number, or a list such as (2, 3).
struct Value {
    std::array<float, kMostElements> v{};
    std::size_t count = 1;
};

using Function = float (*)(float);

struct Name {
    enum class Kind { Constant, Function, Pow, Atan2, Asks, Missing };
    std::string_view name;
    Kind kind;
    float constant = 0;
    Function function = nullptr;
};

constexpr Name constant(std::string_view name, float value) {
    return {name, Name::Kind::Constant, value};
}

constexpr Name function(std::string_view name, Function f) {
    return {name, Name::Kind::Function, 0, f};
}

// Sorted by character code, as the start of a name finds the first one. A missing one is an error but keeps its place.
constexpr Name kNames[] = {
    function("abs", [](float x) { return std::fabs(x); }),
    function("acos", [](float x) { return std::acos(x); }),
    function("asin", [](float x) { return std::asin(x); }),
    function("atan", [](float x) { return std::atan(x); }),
    {"atan2", Name::Kind::Atan2},
    {"boolProp", Name::Kind::Asks},
    function("ceil", [](float x) { return std::ceil(x); }),
    {"commandExists", Name::Kind::Missing},
    function("cos", [](float x) { return std::cos(x); }),
    {"definitionExists", Name::Kind::Missing},
    {"deg2rad", Name::Kind::Missing},
    {"deg2turn", Name::Kind::Missing},
    function("exp", [](float x) { return std::exp(x); }),
    constant("false", 0),
    {"floatProp", Name::Kind::Asks},
    function("floor", [](float x) { return std::floor(x); }),
    {"intProp", Name::Kind::Asks},
    function("log", [](float x) { return std::log(x); }),
    {"match", Name::Kind::Missing},
    {"maxVersion", Name::Kind::Missing},
    {"minVersion", Name::Kind::Missing},
    constant("off", 0),
    constant("on", 1),
    constant("pi", std::numbers::pi_v<float>),
    {"pow", Name::Kind::Pow},
    {"propExists", Name::Kind::Missing},
    {"rad2deg", Name::Kind::Missing},
    {"rad2turn", Name::Kind::Missing},
    {"rnd", Name::Kind::Missing},
    function("sin", [](float x) { return std::sin(x); }),
    {"sintProp", Name::Kind::Asks},
    function("sqr", [](float x) { return x * x; }),
    function("sqrt", [](float x) { return std::sqrt(x); }),
    {"strcmp", Name::Kind::Missing},
    {"strstr", Name::Kind::Missing},
    function("tan", [](float x) { return std::tan(x); }),
    constant("true", 1),
    {"uintProp", Name::Kind::Asks},
    {"varExists", Name::Kind::Asks},
};

const Name* findName(std::string_view typed) {
    const auto found = std::ranges::find_if(kNames, [&](const Name& n) { return n.name.starts_with(typed); });
    return found != std::end(kNames) ? &*found : nullptr;
}

int compare(const Value& a, const Value& b) {
    for (std::size_t i = 0; i < std::min(a.count, b.count); ++i) {
        if (a.v[i] < b.v[i]) {
            return -1;
        }
        if (b.v[i] < a.v[i]) {
            return 1;
        }
    }
    return a.count < b.count ? -1 : a.count > b.count ? 1 : 0;
}

class Reader {
public:
    Reader(std::string_view text, const CheatNames& names) : text_(text), names_(names) {}

    std::optional<float> read() {
        const Value value = choice();
        if (failed_ || at_ != text_.size() || value.count != 1) {
            return std::nullopt;
        }
        return value.v[0];
    }

private:
    // Goes to the end, so every loop stops.
    Value fail() {
        failed_ = true;
        at_ = text_.size();
        return {};
    }

    char peek() const { return at_ < text_.size() ? text_[at_] : '\0'; }

    void skipBlanks() {
        while (isBlank(peek())) {
            ++at_;
        }
    }

    bool take(char c) {
        skipBlanks();
        if (peek() != c || c == '\0') {
            return false;
        }
        ++at_;
        return true;
    }

    bool takeWord(std::string_view word) {
        skipBlanks();
        if (!text_.substr(at_).starts_with(word)) {
            return false;
        }
        const std::size_t after = at_ + word.size();
        if (after < text_.size() && isLetterOrDigit(text_[after])) {
            return false;
        }
        at_ = after;
        return true;
    }

    std::string_view letters() {
        const std::size_t start = at_;
        while (isLetterOrDigit(peek())) {
            ++at_;
        }
        return text_.substr(start, at_ - start);
    }

    bool isTrue(const Value& value) {
        if (value.count != 1) {
            fail();
        }
        return value.v[0] != 0;
    }

    static Value truth(bool on) { return {{on ? 1.0f : 0.0f}}; }

    Value choice() {
        skipBlanks();
        const char c = peek();
        if (++nesting_ > kMaxNesting || !(isLetterOrDigit(c) || c == '.' || c == '-' || c == '+' || c == '(')) {
            return fail();
        }
        Value value = list();
        if (take('?')) {
            const bool first = isTrue(value);
            const Value a = choice();
            if (!take(':')) {
                return fail();
            }
            const Value b = choice();
            value = first ? a : b;
        }
        --nesting_;
        return value;
    }

    Value list() {
        Value value = logic();
        while (take(',')) {
            const Value next = logic();
            if (value.count + next.count > kMostElements) {
                return fail();
            }
            std::copy_n(next.v.begin(), next.count, value.v.begin() + static_cast<std::ptrdiff_t>(value.count));
            value.count += next.count;
        }
        return value;
    }

    // "and" and "or" bind alike, from the left.
    Value logic() {
        Value value = comparison();
        for (;;) {
            const bool both = takeWord("and");
            if (!both && !takeWord("or")) {
                return value;
            }
            const bool a = isTrue(value);
            const bool b = isTrue(comparison());
            value = truth(both ? a && b : a || b);
        }
    }

    Value comparison() {
        Value value = sum();
        for (;;) {
            if (take('=')) {
                value = truth(compare(value, sum()) == 0);
            } else if (take('!')) {
                if (peek() != '=') {
                    return fail();
                }
                ++at_;
                value = truth(compare(value, sum()) != 0);
            } else if (take('<')) {
                const bool orEqual = peek() == '=';
                at_ += orEqual ? 1 : 0;
                const int order = compare(value, sum());
                value = truth(order < 0 || (orEqual && order == 0));
            } else if (take('>')) {
                const bool orEqual = peek() == '=';
                at_ += orEqual ? 1 : 0;
                const int order = compare(value, sum());
                value = truth(order > 0 || (orEqual && order == 0));
            } else {
                return value;
            }
        }
    }

    Value sum() {
        Value value = product();
        for (;;) {
            const bool plus = take('+');
            if (!plus && !take('-')) {
                return value;
            }
            const Value next = product();
            for (std::size_t i = 0; i < kMostElements; ++i) {
                value.v[i] += plus ? next.v[i] : -next.v[i];
            }
            value.count = std::max(value.count, next.count);
        }
    }

    Value product() {
        Value value = signedValue();
        for (;;) {
            const char sign = take('*') ? '*' : take('/') ? '/' : take('%') ? '%' : '\0';
            if (sign == '\0') {
                return value;
            }
            const Value next = signedValue();
            const auto end = next.v.begin() + static_cast<std::ptrdiff_t>(next.count);
            if (sign != '*' && std::find(next.v.begin(), end, 0.0f) != end) {
                return fail();
            }
            value.count = std::max(value.count, next.count);
            for (std::size_t i = 0; i < value.count; ++i) {
                value.v[i] = sign == '*' ? value.v[i] * next.v[i] : sign == '/' ? value.v[i] / next.v[i] : std::fmod(value.v[i], next.v[i]);
            }
        }
    }

    Value signedValue() {
        if (++nesting_ > kMaxNesting) {
            return fail();
        }
        Value value;
        if (take('+')) {
            value = signedValue();
        } else if (take('-')) {
            value = signedValue();
            for (float& v : value.v) {
                v = -v;
            }
        } else if (takeWord("not")) {
            value = truth(!isTrue(signedValue()));
        } else {
            value = single();
        }
        --nesting_;
        return value;
    }

    Value single() {
        skipBlanks();
        const char c = peek();
        if ((c >= '0' && c <= '9') || c == '.') {
            std::size_t length = 0;
            const auto number = parseLeadingFloat(text_.substr(at_), &length);
            if (!number) {
                return fail();
            }
            at_ += length;
            return {{*number}};
        }
        const std::string_view typed = letters();
        return typed.empty() ? brackets() : named(findName(typed));
    }

    Value brackets() {
        if (!take('(')) {
            return fail();
        }
        const Value value = choice();
        return take(')') ? value : fail();
    }

    Value named(const Name* name) {
        if (name == nullptr) {
            return fail();
        }
        switch (name->kind) {
        case Name::Kind::Constant: return {{name->constant}};
        case Name::Kind::Function: {
            Value value = brackets();
            std::transform(value.v.begin(), value.v.begin() + static_cast<std::ptrdiff_t>(value.count), value.v.begin(), name->function);
            return value;
        }
        case Name::Kind::Pow: {
            const Value value = brackets();
            return {{std::pow(value.v[0], value.v[1])}};
        }
        case Name::Kind::Atan2: {
            const Value value = brackets();
            return {{std::atan2(value.v[0], value.v[1])}};
        }
        case Name::Kind::Asks: return asked(name->name);
        case Name::Kind::Missing: break;
        }
        return fail();
    }

    Value asked(std::string_view function) {
        if (!take('(')) {
            return fail();
        }
        skipBlanks();
        const std::string_view about = letters();
        if (!take(')') || !names_) {
            return fail();
        }
        const auto answer = names_(function, about);
        return answer ? Value{{*answer}} : fail();
    }

    std::string_view text_;
    const CheatNames& names_;
    std::size_t at_ = 0;
    int nesting_ = 0;
    bool failed_ = false;
};

} // namespace

std::optional<float> cheatNumber(std::string_view word, const CheatNames& names) {
    const auto value = Reader(word, names).read();
    return value && std::isfinite(*value) ? value : std::nullopt;
}

std::optional<int> cheatWholeNumber(std::string_view word, const CheatNames& names) {
    const auto value = cheatNumber(word, names);
    if (!value) {
        return std::nullopt;
    }
    return static_cast<int>(std::clamp(std::nearbyint(static_cast<double>(*value)), double{INT_MIN}, double{INT_MAX}));
}

std::optional<bool> cheatSwitch(std::string_view word, const CheatNames& names) {
    const auto value = cheatNumber(word, names);
    return value ? std::optional(*value != 0) : std::nullopt;
}

} // namespace ts2::sim
