#include "formats/po.hpp"

#include <cstdint>
#include <stdexcept>

namespace ts2::po {

namespace {

// Far more than every text of the game in one language.
constexpr std::size_t kMaxFileBytes = 256u << 20;

std::string quotedText(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '"': out += "\\\""; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                // Other control bytes as three octal digits, which gettext reads back.
                const auto u = static_cast<unsigned char>(c);
                out += '\\';
                out += static_cast<char>('0' + (u >> 6));
                out += static_cast<char>('0' + ((u >> 3) & 7));
                out += static_cast<char>('0' + (u & 7));
            } else {
                out += c;
            }
        }
    }
    return out + "\"";
}

// A comment's text on one line: a line break in it would end the comment.
std::string oneLine(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c == '\n' || c == '\r') {
            c = ' ';
        }
    }
    return out;
}

[[noreturn]] void fail(std::size_t line, const std::string& message) {
    throw std::runtime_error("PO line " + std::to_string(line) + ": " + message);
}

// The text of a quoted string starting at `s`, which must end with its closing quote.
std::string unquoted(std::string_view s, std::size_t line) {
    if (s.size() < 2 || s.front() != '"' || s.back() != '"') {
        fail(line, "a string without its quotes");
    }
    std::string out;
    for (std::size_t i = 1; i + 1 < s.size(); ++i) {
        const char c = s[i];
        if (c == '"') {
            fail(line, "a quote inside a string must be escaped");
        }
        if (c != '\\') {
            out += c;
            continue;
        }
        if (i + 2 >= s.size()) {
            fail(line, "an escape at the end of a string");
        }
        const char e = s[++i];
        switch (e) {
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'a': out += '\a'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'v': out += '\v'; break;
        case '\\': out += '\\'; break;
        case '"': out += '"'; break;
        default:
            if (e >= '0' && e <= '7') {
                int value = e - '0';
                for (int k = 0; k < 2 && i + 2 < s.size() && s[i + 1] >= '0' && s[i + 1] <= '7'; ++k) {
                    value = value * 8 + (s[++i] - '0');
                }
                if (value == 0 || value > 0xFF) {
                    fail(line, "an octal escape out of range");
                }
                out += static_cast<char>(value);
            } else {
                fail(line, std::string("an unknown escape \\") + e);
            }
        }
    }
    return out;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

} // namespace

std::string write(const std::vector<Message>& messages, std::string_view languageCode) {
    std::string out = "msgid \"\"\nmsgstr \"\"\n\"MIME-Version: 1.0\\n\"\n\"Content-Type: text/plain; charset=UTF-8\\n\"\n"
                      "\"Content-Transfer-Encoding: 8bit\\n\"\n";
    if (!languageCode.empty()) {
        out += "\"Language: " + std::string(languageCode) + "\\n\"\n";
    }
    for (const Message& m : messages) {
        if (m.source.empty()) {
            continue;
        }
        out += '\n';
        for (const auto& note : m.notes) {
            out += "#. " + oneLine(note) + '\n';
        }
        for (const auto& reference : m.references) {
            out += "#: " + oneLine(reference) + '\n';
        }
        if (m.fuzzy) {
            out += "#, fuzzy\n";
        }
        if (!m.context.empty()) {
            out += "msgctxt " + quotedText(m.context) + '\n';
        }
        out += "msgid " + quotedText(m.source) + '\n';
        out += "msgstr " + quotedText(m.translation) + '\n';
    }
    return out;
}

std::vector<Message> read(std::string_view text) {
    if (text.size() > kMaxFileBytes) {
        throw std::runtime_error("PO: a file over 256 MB");
    }
    if (text.substr(0, 3) == "\xEF\xBB\xBF") {
        text.remove_prefix(3);
    }
    std::vector<Message> out;
    Message current;
    bool started = false;  // a keyword of the current message was read
    std::string* last = nullptr;  // the string a continuation line adds to
    const auto finish = [&] {
        if (started && !current.source.empty()) {
            out.push_back(std::move(current));
        }
        current = {};
        started = false;
        last = nullptr;
    };
    std::size_t lineNumber = 0;
    while (!text.empty()) {
        ++lineNumber;
        const std::size_t end = text.find('\n');
        const std::string_view line = trimmed(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (line.empty()) {
            continue;
        }
        if (line[0] == '#') {
            if (started) {
                finish();
            }
            last = nullptr;
            if (line.substr(0, 2) == "#~") {
                continue;
            } else if (line.substr(0, 2) == "#.") {
                current.notes.emplace_back(trimmed(line.substr(2)));
            } else if (line.substr(0, 2) == "#:") {
                current.references.emplace_back(trimmed(line.substr(2)));
            } else if (line.substr(0, 2) == "#,") {
                current.fuzzy = current.fuzzy || line.find("fuzzy") != std::string_view::npos;
            }
            continue;
        }
        if (line[0] == '"') {
            if (!last) {
                fail(lineNumber, "a string with no keyword before it");
            }
            *last += unquoted(line, lineNumber);
            continue;
        }
        const std::size_t space = line.find_first_of(" \t");
        const std::string_view keyword = line.substr(0, space);
        const std::string_view value = space == std::string_view::npos ? std::string_view{} : trimmed(line.substr(space));
        if (keyword == "msgctxt") {
            if (started) {
                finish();
            }
            current.context = unquoted(value, lineNumber);
            last = &current.context;
        } else if (keyword == "msgid") {
            // A msgid after a msgctxt belongs to the same message.
            if (started && (current.context.empty() || !current.source.empty())) {
                finish();
            }
            current.source = unquoted(value, lineNumber);
            last = &current.source;
        } else if (keyword == "msgstr") {
            current.translation = unquoted(value, lineNumber);
            last = &current.translation;
        } else if (keyword == "msgid_plural" || keyword.substr(0, 7) == "msgstr[") {
            fail(lineNumber, "plural forms aren't used by the game's text");
        } else {
            fail(lineNumber, "an unknown keyword");
        }
        started = true;
    }
    finish();
    return out;
}

} // namespace ts2::po
