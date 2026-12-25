#include "formats/str.hpp"

#include "formats/binary_reader.hpp"
#include "formats/binary_writer.hpp"

#include <algorithm>
#include <atomic>
#include <iterator>
#include <map>
#include <stdexcept>

namespace ts2::str {

namespace {

constexpr std::size_t kNameSize = 64;
constexpr std::uint8_t kUsEnglish = 1;

std::atomic<std::uint8_t> shownLanguage{kUsEnglish};

[[noreturn]] void fail(const std::string& message) {
    throw std::runtime_error("STR#: " + message);
}

} // namespace

std::vector<const Entry*> StringTable::forLanguage(std::uint8_t language) const& {
    std::vector<const Entry*> out;
    for (const auto& e : entries) {
        if (e.language == language) {
            out.push_back(&e);
        }
    }
    return out;
}

std::vector<const Entry*> StringTable::inLanguage(std::uint8_t language) const& {
    std::vector<const Entry*> out = forLanguage(language);
    if (language == kUsEnglish) {
        return out;
    }
    const std::vector<const Entry*> english = forLanguage(kUsEnglish);
    for (std::size_t i = 0; i < english.size(); ++i) {
        if (i >= out.size()) {
            out.push_back(english[i]);
        } else if (out[i]->value.empty()) {
            out[i] = english[i];
        }
    }
    return out;
}

std::uint8_t textLanguage() {
    return shownLanguage.load(std::memory_order_relaxed);
}

void setTextLanguage(std::uint8_t language) {
    shownLanguage.store(language == 0 || language == 0xFF ? kUsEnglish : language, std::memory_order_relaxed);
}

StringTable parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    StringTable t;

    const auto nameBytes = r.bytes(kNameSize);
    const auto nameEnd = std::find(nameBytes.begin(), nameBytes.end(), std::uint8_t{0});
    t.name.assign(nameBytes.begin(), nameEnd);

    if (r.remaining() < 2) {
        return t;
    }

    const std::uint16_t raw = r.u16();
    std::size_t count = 0;
    if (raw == 0xFFFF || raw == 0xFFFE || raw == 0xFFFD) {
        t.format = raw;
        count = r.u16();
    } else if ((raw & 0xFF) == 0) {
        t.format = 0x0000;
        count = raw >> 8;
    } else {
        t.format = raw;
        t.supported = false;
        return t;
    }

    if (count > r.remaining()) {
        fail("entry count larger than the data");
    }
    t.entries.reserve(count);

    for (std::size_t i = 0; i < count; ++i) {
        Entry e;
        switch (t.format) {
        case 0x0000:
            e.value = r.text(r.u8());
            break;
        case 0xFFFF:
            e.value = r.cString();
            break;
        case 0xFFFE:
            e.value = r.cString();
            e.description = r.cString();
            break;
        default:
            e.language = r.u8();
            e.value = r.cString();
            e.description = r.cString();
            break;
        }
        t.entries.push_back(std::move(e));
    }
    return t;
}

int languageOrder(std::uint8_t language) {
    return static_cast<std::int8_t>(static_cast<std::uint8_t>(language - 1));
}

namespace {

void putText(BinaryWriter& w, const std::string& text) {
    if (text.find('\0') != std::string::npos) {
        fail("a text with a zero byte cannot be written");
    }
    for (const char c : text) {
        w.u8(static_cast<std::uint8_t>(c));
    }
    w.u8(0);
}

} // namespace

std::optional<Record> readRecord(std::span<const std::uint8_t> data) {
    try {
        const StringTable table = parse(data);
        Record record{table.name, table.entries};
        if (!table.supported || table.format != kWrittenFormat ||
            writeRecord(record) != std::vector<std::uint8_t>(data.begin(), data.end())) {
            return std::nullopt;
        }
        return record;
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

std::string asUtf8(const std::string& s) {
    bool valid = true;
    for (std::size_t i = 0; i < s.size() && valid;) {
        const auto c = static_cast<unsigned char>(s[i]);
        const std::size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
        if (n == 0 || i + n > s.size()) {
            valid = false;
            break;
        }
        for (std::size_t k = 1; k < n; ++k) {
            valid = valid && (static_cast<unsigned char>(s[i + k]) & 0xC0) == 0x80;
        }
        i += n;
    }
    if (valid) {
        return s;
    }
    static constexpr char32_t k1252[32] = {0x20AC, 0x81, 0x201A, 0x192, 0x201E, 0x2026, 0x2020, 0x2021, 0x2C6, 0x2030, 0x160,
                                           0x2039, 0x152, 0x8D, 0x17D, 0x8F, 0x90, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                                           0x2013, 0x2014, 0x2DC, 0x2122, 0x161, 0x203A, 0x153, 0x9D, 0x17E, 0x178};
    std::string out;
    for (const char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        const char32_t cp = c >= 0x80 && c < 0xA0 ? k1252[c - 0x80] : c;
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

Record withLanguage(const StringTable& table, std::uint8_t language, std::span<const std::optional<std::string>> texts) {
    const auto english = table.forLanguage(kUsEnglish);
    if (english.empty() || language == kUsEnglish) {
        fail("a table without US English text, or US English itself, gets no translation");
    }
    Record out{table.name.substr(0, std::min(table.name.size(), kNameSize)), {}};
    // Kept in their own order within each language.
    for (const Entry& e : table.entries) {
        if (e.language != language) {
            out.entries.push_back(e);
        }
    }
    std::stable_sort(out.entries.begin(), out.entries.end(),
                     [](const Entry& a, const Entry& b) { return languageOrder(a.language) < languageOrder(b.language); });
    std::vector<Entry> made;
    for (std::size_t i = 0; i < english.size(); ++i) {
        const bool given = i < texts.size() && texts[i] && !texts[i]->empty();
        made.push_back({language, given ? *texts[i] : english[i]->value, english[i]->description});
    }
    const auto at = std::find_if(out.entries.begin(), out.entries.end(),
                                 [&](const Entry& e) { return languageOrder(e.language) > languageOrder(language); });
    out.entries.insert(at, made.begin(), made.end());
    return out;
}

Record withText(const StringTable& table, std::uint8_t language, std::size_t place, const std::string& value) {
    if (place >= 0xFFFF) {
        fail("a text past the entries a table can have");
    }
    std::map<int, std::vector<Entry>> languages;
    for (const Entry& e : table.entries) {
        languages[languageOrder(e.language)].push_back(e);
    }
    auto& own = languages[languageOrder(language)];
    if (own.empty() && language != kUsEnglish) {
        own = languages[languageOrder(kUsEnglish)];
        for (Entry& e : own) {
            e.language = language;
        }
    }
    while (own.size() <= place) {
        own.push_back({language, {}, {}});
    }
    own[place].value = value;
    Record record{table.name, {}};
    for (auto& [order, entries] : languages) {
        record.entries.insert(record.entries.end(), std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
    }
    return record;
}

std::vector<std::uint8_t> writeRecord(const Record& record) {
    if (record.name.size() > kNameSize || record.name.find('\0') != std::string::npos) {
        fail("a name the game cannot write");
    }
    if (record.entries.size() > 0xFFFF) {
        fail("too many entries to write");
    }
    BinaryWriter w;
    for (const char c : record.name) {
        w.u8(static_cast<std::uint8_t>(c));
    }
    w.zeros(kNameSize - record.name.size());
    w.u16(kWrittenFormat);
    w.u16(static_cast<std::uint16_t>(record.entries.size()));
    for (std::size_t i = 0; i < record.entries.size(); ++i) {
        const Entry& e = record.entries[i];
        if (i > 0 && languageOrder(e.language) < languageOrder(record.entries[i - 1].language)) {
            fail("entries out of the game's language order");
        }
        w.u8(e.language);
        putText(w, e.value);
        putText(w, e.description);
    }
    return w.take();
}

} // namespace ts2::str
