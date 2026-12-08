// Fan translations of the game's text. `export` writes the install's texts into PO files for a
// translation editor such as Poedit, each different text once. `import` makes a package of the
// translated tables to put in the save folder's Downloads, where its tables replace the install's.
// A text left untranslated keeps its US English, or the install's own text in a language it has.
#include "content/install.hpp"
#include "content/resource_index.hpp"
#include "content/ui_data.hpp"
#include "diag/log.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/po.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"
#include "paths/languages.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;
using namespace ts2;

namespace {

// The resource types that hold the game's text, and their names in a message's context.
constexpr std::array<std::pair<std::uint32_t, const char*>, 3> kTextTypes{{
    {types::kStringTable, "STR#"},
    {types::kCatalogString, "CTSS"},
    {types::kInteractionStrings, "TTAs"},
}};

// A PO file is far smaller than this. A bigger one isn't read.
constexpr std::uintmax_t kMaxPoBytes = 256u << 20;
// How many of a text's places its message lists for the translator.
constexpr std::size_t kListedPlaces = 3;

const char* typeName(std::uint32_t type) {
    for (const auto& [t, name] : kTextTypes) {
        if (t == type) {
            return name;
        }
    }
    return nullptr;
}

// The language codes translation editors know, by the game's language names.
std::string languageCode(std::string_view name) {
    static const std::map<std::string_view, std::string_view> codes{
        {"English", "en"}, {"UK English", "en_GB"}, {"French", "fr"}, {"German", "de"}, {"Italian", "it"},
        {"Spanish", "es"}, {"Dutch", "nl"}, {"Danish", "da"}, {"Swedish", "sv"}, {"Norwegian", "nb"},
        {"Finnish", "fi"}, {"Hebrew", "he"}, {"Russian", "ru"}, {"Portuguese", "pt"}, {"Japanese", "ja"},
        {"Polish", "pl"}, {"Simplified Chinese", "zh_CN"}, {"Traditional Chinese", "zh_TW"}, {"Thai", "th"},
        {"Korean", "ko"}, {"Hindi", "hi"}, {"Arabic", "ar"}, {"Bulgarian", "bg"}, {"Ukranian", "uk"},
        {"Czech", "cs"}, {"Greek", "el"}, {"Hungarian", "hu"}, {"Icelandic", "is"}, {"Romanian", "ro"},
        {"Slovak", "sk"}, {"Albanian", "sq"}, {"Turkish", "tr"}, {"Brazilian Portuguese", "pt_BR"},
    };
    const auto it = codes.find(name);
    return it == codes.end() ? std::string() : std::string(it->second);
}

std::string hex(std::uint32_t value) {
    char text[11];
    std::snprintf(text, sizeof text, "0x%08X", value);
    return text;
}

using Key = std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>;

Key keyOf(const dbpf::ResourceKey& k) {
    return {k.type, k.group, k.instance, k.instanceHigh};
}

// A text's place: its table's key and its number among US English's texts.
struct Place {
    dbpf::ResourceKey key;
    std::size_t number = 0;
};

// "STR# 0x7F3A262A 0x00000081 #5", with the instance's high half before the number when it has one.
std::string contextOf(const Place& p) {
    std::string out = std::string(typeName(p.key.type)) + " " + hex(p.key.group) + " " + hex(p.key.instance);
    if (p.key.instanceHigh != 0) {
        out += " " + hex(p.key.instanceHigh);
    }
    return out + " #" + std::to_string(p.number);
}

std::optional<std::uint32_t> hexValue(std::string_view s) {
    if (s.size() < 3 || s.substr(0, 2) != "0x") {
        return std::nullopt;
    }
    std::uint32_t v = 0;
    const auto [end, error] = std::from_chars(s.data() + 2, s.data() + s.size(), v, 16);
    return error == std::errc() && end == s.data() + s.size() ? std::optional(v) : std::nullopt;
}

std::optional<Place> placeOf(std::string_view context) {
    std::vector<std::string_view> words;
    for (std::size_t at = 0; at < context.size();) {
        const std::size_t end = std::min(context.find(' ', at), context.size());
        if (end > at) {
            words.push_back(context.substr(at, end - at));
        }
        at = end + 1;
    }
    if (words.size() < 4 || words.size() > 5 || words.back().size() < 2 || words.back()[0] != '#') {
        return std::nullopt;
    }
    Place p;
    for (const auto& [t, name] : kTextTypes) {
        if (words[0] == name) {
            p.key.type = t;
        }
    }
    const auto group = hexValue(words[1]), instance = hexValue(words[2]);
    const auto high = words.size() == 5 ? hexValue(words[3]) : std::optional<std::uint32_t>(0);
    const std::string_view number = words.back().substr(1);
    const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), p.number);
    if (p.key.type == 0 || !group || !instance || !high || error != std::errc() || end != number.data() + number.size()) {
        return std::nullopt;
    }
    p.key.group = *group;
    p.key.instance = *instance;
    p.key.instanceHigh = *high;
    return p;
}

// A text worth translating has a letter or a digit. Dots, dashes and spaces stay as they are.
bool worthTranslating(std::string_view text) {
    return std::any_of(text.begin(), text.end(), [](char c) {
        const auto u = static_cast<unsigned char>(c);
        return u >= 0x80 || (u >= '0' && u <= '9') || ((u | 0x20) >= 'a' && (u | 0x20) <= 'z');
    });
}

// "Double Deluxe - Base" for a package under Double Deluxe/Base/TSData, the pack it belongs to.
std::string packOf(const fs::path& package, const fs::path& install) {
    std::string out;
    for (const auto& part : package.lexically_relative(install)) {
        const std::string name = diag::utf8(part);
        if (name == "TSData" || name == "..") {
            break;
        }
        out += (out.empty() ? "" : " - ") + name;
    }
    return out.empty() ? "Other" : out;
}

std::string shownPath(const fs::path& package, const fs::path& install) {
    std::string out = diag::utf8(package.lexically_relative(install));
    std::replace(out.begin(), out.end(), '\\', '/');
    return out;
}

// A text table of the install as the game loads it.
struct Table {
    dbpf::ResourceKey key;
    str::StringTable table;
    fs::path package;
    bool interface = false;  // from the UI and text packages, not the object packages
};

// Calls `visit` with every text table of the install, each key once, in the two sets the game loads
// them in: the shared UI and text packages, then the object packages. A table in both is taken from
// the first. Tables the game can't read either are left out.
void forEachTable(const fs::path& install, const std::function<void(const Table&)>& visit) {
    content::ResourceIndex ui, objects;
    for (const auto& p : content::uiPackages(install)) {
        ui.addPackage(p.path, p.localGroup);
    }
    const auto products = content::findProducts(install);
    for (const auto& path : content::overridePackages(products)) {
        objects.addPackage(path);
    }
    for (const auto& path : content::objectLoadOrder(products)) {
        objects.addPackage(path);
    }
    std::set<Key> seen;
    for (content::ResourceIndex* index : {&ui, &objects}) {
        for (const auto& resource : index->resources()) {
            const dbpf::ResourceKey& key = resource.entry.key;
            if (!typeName(key.type) || key.group == 0xFFFFFFFF || !seen.insert(keyOf(key)).second) {
                continue;
            }
            Table t{key, {}, index->packagePath(resource.package), index == &ui};
            try {
                t.table = str::parse(index->read(resource));
            } catch (const std::exception&) {
                continue;
            }
            if (!t.table.forLanguage(1).empty()) {
                visit(t);
            }
        }
    }
}

int exportText(const fs::path& install, std::uint8_t language, const fs::path& folder) {
    // Each different text once, in the file of the pack it first comes from.
    struct Text {
        std::string file;
        std::vector<Place> places;
        std::string table, note, package;
    };
    std::vector<std::string> order;
    std::unordered_map<std::string, Text> texts;
    std::size_t places = 0;
    forEachTable(install, [&](const Table& t) {
        const auto english = t.table.forLanguage(1);
        for (std::size_t i = 0; i < english.size(); ++i) {
            const std::string source = str::asUtf8(english[i]->value);
            if (!worthTranslating(source)) {
                continue;
            }
            ++places;
            auto [it, added] = texts.try_emplace(source);
            if (added) {
                order.push_back(source);
                it->second.file = packOf(t.package, install) + (t.interface ? " - Interface" : " - Objects");
                it->second.table = str::asUtf8(t.table.name);
                it->second.note = str::asUtf8(english[i]->description);
                it->second.package = shownPath(t.package, install);
            }
            it->second.places.push_back({t.key, i});
        }
    });
    std::map<std::string, std::vector<po::Message>> byFile;
    for (const std::string& source : order) {
        const Text& text = texts[source];
        po::Message m;
        m.source = source;
        std::string listed;
        for (std::size_t k = 0; k < text.places.size() && k < kListedPlaces; ++k) {
            listed += (k ? ", " : "") + contextOf(text.places[k]);
        }
        if (text.places.size() > kListedPlaces) {
            listed += " and " + std::to_string(text.places.size() - kListedPlaces) + " more";
        }
        m.notes.push_back("Used at " + listed);
        if (!text.table.empty()) {
            m.notes.push_back("Table: " + text.table);
        }
        if (!text.note.empty()) {
            m.notes.push_back("Note: " + text.note);
        }
        m.references.push_back(text.package);
        byFile[text.file].push_back(std::move(m));
    }
    const auto poPath = [&](const std::string& file) {
        const std::string name = file + ".po";
        return folder / fs::path(std::u8string(name.begin(), name.end()));
    };
    // A translator's work is never written over.
    for (const auto& entry : byFile) {
        if (fs::exists(poPath(entry.first))) {
            std::fprintf(stderr, "%s already exists, export into an empty folder\n", diag::utf8(poPath(entry.first)).c_str());
            return 1;
        }
    }
    fs::create_directories(folder);
    const std::string code = languageCode(paths::languageName(language));
    for (const auto& [file, messages] : byFile) {
        const std::string name = file + ".po";
        std::ofstream out(poPath(file), std::ios::binary | std::ios::trunc);
        out << po::write(messages, code);
        if (!out) {
            std::fprintf(stderr, "can't write %s\n", name.c_str());
            return 1;
        }
    }
    std::printf("%zu different texts at %zu places, in %zu files\n", order.size(), places, byFile.size());
    return 0;
}

int importText(const fs::path& install, std::uint8_t language, const fs::path& folder, const fs::path& target) {
    // Translations of a text wherever it is, and of a text at one place (a message with a context).
    std::unordered_map<std::string, std::string> byText;
    std::map<Key, std::map<std::size_t, std::string>> byPlace;
    std::size_t files = 0, unreadable = 0;
    for (const auto& item : fs::directory_iterator(folder)) {
        if (!item.is_regular_file() || item.path().extension() != ".po") {
            continue;
        }
        if (item.file_size() > kMaxPoBytes) {
            std::fprintf(stderr, "%s: a file over 256 MB\n", diag::utf8(item.path().filename()).c_str());
            return 1;
        }
        std::ifstream in(item.path(), std::ios::binary);
        if (!in) {
            std::fprintf(stderr, "can't read %s\n", diag::utf8(item.path().filename()).c_str());
            return 1;
        }
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        try {
            for (const auto& m : po::read(text)) {
                if (m.fuzzy || m.translation.empty()) {
                    continue;
                }
                if (m.context.empty()) {
                    byText[m.source] = m.translation;
                } else if (const auto place = placeOf(m.context)) {
                    byPlace[keyOf(place->key)][place->number] = m.translation;
                } else {
                    ++unreadable;
                }
            }
            ++files;
        } catch (const std::exception& e) {
            std::fprintf(stderr, "%s: %s\n", diag::utf8(item.path().filename()).c_str(), e.what());
            return 1;
        }
    }
    // Written beside the target first, so a failed build keeps the package already there.
    fs::path partial = target;
    partial += ".part";
    std::ofstream out(partial, std::ios::binary | std::ios::trunc);
    if (!out) {
        std::fprintf(stderr, "can't create %s\n", diag::utf8(partial).c_str());
        return 1;
    }
    // A language the install has keeps its own texts where no translation is given.
    const auto installed = paths::installLanguages(install);
    const bool hasOwn = std::find(installed.begin(), installed.end(), language) != installed.end();
    std::size_t tables = 0, translated = 0, cleared = 0;
    try {
        dbpf::PackageWriter writer(out);
        forEachTable(install, [&](const Table& t) {
            const auto english = t.table.forLanguage(1);
            const auto own = t.table.forLanguage(language);
            const auto exact = byPlace.find(keyOf(t.key));
            std::vector<std::optional<std::string>> given(english.size());
            bool any = false;
            for (std::size_t i = 0; i < english.size(); ++i) {
                if (exact != byPlace.end()) {
                    if (const auto it = exact->second.find(i); it != exact->second.end()) {
                        given[i] = it->second;
                    }
                }
                if (!given[i]) {
                    if (const auto it = byText.find(str::asUtf8(english[i]->value)); it != byText.end()) {
                        given[i] = it->second;
                    }
                }
                any = any || given[i].has_value();
                translated += given[i] ? 1 : 0;
                if (hasOwn && !given[i] && i < own.size() && !own[i]->value.empty()) {
                    given[i] = own[i]->value;
                }
            }
            // The game's own texts for this language are old US English drafts in some tables. They
            // would show over the current US English, so such a table is written with it in their place.
            bool stale = false;
            for (std::size_t i = 0; i < own.size() && !stale && !hasOwn; ++i) {
                stale = i >= english.size() || (!own[i]->value.empty() && own[i]->value != english[i]->value);
            }
            if (!any && !stale) {
                return;
            }
            cleared += any ? 0 : 1;
            const auto body = str::writeRecord(str::withLanguage(t.table, language, given));
            const auto stored = dbpf::storeResource(t.key, body);
            writer.add(t.key, stored.bytes, stored.compressed, stored.uncompressedSize);
            ++tables;
        });
        constexpr std::uint32_t kHeaderWord40 = 0x00010000;
        writer.finish(kHeaderWord40);
    } catch (...) {
        out.close();
        std::error_code ignored;
        fs::remove(partial, ignored);
        throw;
    }
    out.close();
    std::error_code error;
    if (out) {
        fs::rename(partial, target, error);
    }
    if (!out || error) {
        std::fprintf(stderr, "writing the package failed\n");
        fs::remove(partial, error);
        return 1;
    }
    std::printf("%zu texts translated, %zu tables written (%zu only to replace old drafts), from %zu files\n", translated, tables, cleared,
                files);
    if (unreadable > 0) {
        std::printf("%zu messages with a context that names no place were left out\n", unreadable);
    }
    return 0;
}

std::uint8_t languageArgument(const std::string& text) {
    if (const std::uint8_t named = paths::languageNamed(text)) {
        return named;
    }
    int number = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc() && end == text.data() + text.size() && number > 1 && number < 256 &&
                   !paths::languageName(static_cast<std::uint8_t>(number)).empty()
               ? static_cast<std::uint8_t>(number)
               : 0;
}

int usage() {
    std::fprintf(stderr,
                 "Usage:\n"
                 "  translate export <install folder> <language> <folder for the PO files>\n"
                 "  translate import <install folder> <language> <folder of the PO files> <package to write>\n"
                 "The language is the game's name for it (\"Turkish\") or its number (34). Put the package in the\n"
                 "save folder's Downloads, named \"Translation - <language>.package\", so the launcher offers the language.\n");
    return 2;
}

int run(const std::vector<fs::path>& args) {
    if (args.size() < 4) {
        return usage();
    }
    const std::string command = diag::utf8(args[0]);
    const fs::path& install = args[1];
    const std::uint8_t language = languageArgument(diag::utf8(args[2]));
    if (language == 0 || language == 1) {
        std::fprintf(stderr, "unknown language: %s (US English is the source)\n", diag::utf8(args[2]).c_str());
        return 2;
    }
    try {
        if (command == "export" && args.size() == 4) {
            return exportText(install, language, args[3]);
        }
        if (command == "import" && args.size() == 5) {
            return importText(install, language, args[3], args[4]);
        }
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    return usage();
}

} // namespace

// Paths arrive as the system gives them: wide on Windows, so folder names like "The Sims™ 2" work.
#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
    return run(std::vector<fs::path>(argv + 1, argv + argc));
}
#else
int main(int argc, char** argv) {
    return run(std::vector<fs::path>(argv + 1, argv + argc));
}
#endif
