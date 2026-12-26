#include "sim/character_file.hpp"

#include "formats/dbpf.hpp"
#include "formats/object_archive.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <optional>
#include <set>
#include <stdexcept>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kNameMapType = 0x4E524546;   // NREF
constexpr std::uint32_t kInstalledPacksType = 0xEBFEE342;
constexpr std::uint32_t kNewGroup = 0xFFFFFFFF;
constexpr std::size_t kNameBytes = 64;
constexpr std::size_t kFieldsStart = kNameBytes;
// The object definition's fields up to its second name: that name's length sits where field
// 0x6C would be, then its bytes.
constexpr std::size_t kSecondNameAt = kFieldsStart + 2 * 0x6C;
constexpr std::size_t kTypeField = 0x09, kGuidField = 0x0E, kOwnGuidField = 0x1D, kTemplateGuidField = 0x46;
constexpr std::size_t kCatalogStringsField = 0x29;
constexpr std::size_t kVersionField = 0;
constexpr std::uint16_t kDefinitionVersion = 141;
constexpr std::uint8_t kPersonType = 2;
constexpr int kMostCharacterFiles = 32000;

std::uint16_t fieldAt(std::span<const std::uint8_t> objd, std::size_t field) {
    const std::size_t at = kFieldsStart + 2 * field;
    return static_cast<std::uint16_t>(objd[at] | objd[at + 1] << 8);
}

std::optional<std::uint16_t> templateNameText(std::span<const TemplateResource> templ) {
    std::optional<std::uint16_t> strings;
    for (const TemplateResource& resource : templ) {
        if (resource.key.type == types::kObjectDefinition && resource.body.size() >= kFieldsStart + 2 * (kCatalogStringsField + 1)) {
            strings = fieldAt(resource.body, kCatalogStringsField);
        }
    }
    return strings;
}

void setField(std::vector<std::uint8_t>& objd, std::size_t field, std::uint16_t value) {
    const std::size_t at = kFieldsStart + 2 * field;
    objd[at] = static_cast<std::uint8_t>(value);
    objd[at + 1] = static_cast<std::uint8_t>(value >> 8);
}

void setGuid(std::vector<std::uint8_t>& objd, std::size_t field, std::uint32_t guid) {
    setField(objd, field, static_cast<std::uint16_t>(guid));
    setField(objd, field + 1, static_cast<std::uint16_t>(guid >> 16));
}

std::vector<std::uint8_t> renamedDefinition(std::span<const std::uint8_t> templ, const NewCharacter& character) {
    if (templ.size() < kSecondNameAt + 4) {
        throw std::runtime_error("character file: template object definition too short");
    }
    const std::uint32_t secondName = static_cast<std::uint32_t>(templ[kSecondNameAt]) | templ[kSecondNameAt + 1] << 8 |
                                     templ[kSecondNameAt + 2] << 16 | static_cast<std::uint32_t>(templ[kSecondNameAt + 3]) << 24;
    if (templ.size() != kSecondNameAt + 4 + secondName) {
        throw std::runtime_error("character file: template object definition of a layout not known");
    }
    const std::string name = character.fileName + " - " + character.firstName;
    if (name.size() >= kNameBytes) {
        throw std::runtime_error("character file: name too long");
    }
    std::vector<std::uint8_t> out(templ.begin(), templ.begin() + kSecondNameAt);
    std::fill(out.begin(), out.begin() + kNameBytes, std::uint8_t{0});
    std::copy(name.begin(), name.end(), out.begin());
    setField(out, kVersionField, kDefinitionVersion);  // some pet templates have an older one
    setField(out, kTypeField, kPersonType);
    setGuid(out, kGuidField, character.guid);
    setGuid(out, kOwnGuidField, character.guid);
    setGuid(out, kTemplateGuidField, character.templateGuid);
    const auto length = static_cast<std::uint32_t>(name.size());
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(length >> (8 * i)));
    }
    out.insert(out.end(), name.begin(), name.end());
    return out;
}

} // namespace

std::string newCharacterFileName(std::string_view hood, std::span<const std::string> existing) {
    // Names are compared in any case, as Windows finds the files, so a renamed file is never overwritten.
    const auto lower = [](std::string s) {
        for (char& c : s) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return s;
    };
    std::set<std::string> taken;
    for (const std::string& file : existing) {
        taken.insert(lower(file));
    }
    for (int n = 0; n < kMostCharacterFiles; ++n) {
        char digits[8];
        std::snprintf(digits, sizeof digits, "%05d", n);
        std::string name = std::string(hood) + "_User" + digits;
        if (!taken.contains(lower(name + ".package"))) {
            return name;
        }
    }
    return {};
}

std::vector<std::string> inEveryLanguage(const std::vector<std::vector<std::string>>& lists, std::size_t row) {
    if (lists.empty() || row >= lists[0].size()) {
        return {};
    }
    std::vector<std::string> out(kNameLanguages);
    for (std::size_t i = 0; i < kNameLanguages; ++i) {
        const auto* list = i < lists.size() ? &lists[i] : nullptr;
        const bool own = list != nullptr && row < list->size() && (i == 0 || !(*list)[row].empty());
        out[i] = own ? (*list)[row] : lists[0][row];
    }
    return out;
}

namespace {

// The name text of a Sim that keeps its template's first name: in each of the game's languages the
// template's lines (the US English ones where it lacks the language), with the third line, the
// surname, made empty. Lines the template lacks before it are empty.
std::vector<str::Entry> keptNames(const str::Record& templ) {
    constexpr std::uint8_t kUsEnglish = 1;
    const auto linesOf = [&](std::uint8_t language) {
        std::vector<const str::Entry*> lines;
        for (const str::Entry& e : templ.entries) {
            if (e.language == language) {
                lines.push_back(&e);
            }
        }
        return lines;
    };
    const std::vector<const str::Entry*> us = linesOf(kUsEnglish);
    std::vector<str::Entry> out;
    for (std::size_t i = 0; i < kNameLanguages; ++i) {
        const auto language = static_cast<std::uint8_t>(i + 1);
        std::vector<const str::Entry*> lines = linesOf(language);
        if (lines.empty()) {
            lines = us;
        }
        constexpr std::size_t kSurnameLine = 2;
        for (std::size_t line = 0; line < std::max(lines.size(), kSurnameLine + 1); ++line) {
            if (line == kSurnameLine) {
                out.push_back({language, "", kNewNameComment});
            } else {
                out.push_back(line < lines.size() ? str::Entry{language, lines[line]->value, lines[line]->description} : str::Entry{language, "", ""});
            }
        }
    }
    return out;
}

} // namespace

std::string templateFirstName(std::span<const TemplateResource> templ) {
    constexpr std::uint8_t kUsEnglish = 1;
    const std::optional<std::uint16_t> strings = templateNameText(templ);
    for (const TemplateResource& resource : templ) {
        if (resource.key.type != types::kCatalogString || !strings || resource.key.instance != *strings) {
            continue;
        }
        if (const std::optional<str::Record> names = str::readRecord(resource.body)) {
            for (const str::Entry& e : names->entries) {
                if (e.language == kUsEnglish) {
                    return e.value;
                }
            }
        }
    }
    return {};
}

dbpf::PackageImage newCharacterPackage(std::span<const TemplateResource> templ, const NewCharacter& character,
                                       std::span<const std::uint8_t> installedPacks) {
    if (character.firstName.empty()) {
        throw std::runtime_error("character file: no first name");
    }
    dbpf::PackageImage out;
    std::optional<std::uint16_t> catalogStrings;
    // The template's own name text gives way to the new Sim's, as the game's files hold one.
    const std::optional<std::uint16_t> templateStrings = templateNameText(templ);
    const TemplateResource* templateNames = nullptr;
    for (const TemplateResource& resource : templ) {
        // A template's own installed packs record gives way to the new file's.
        if (resource.key.type == kNameMapType || resource.key.type == kInstalledPacksType) {
            continue;
        }
        if (resource.key.type == types::kCatalogString && templateStrings && resource.key.instance == *templateStrings) {
            templateNames = &resource;
            continue;
        }
        const dbpf::ResourceKey key{resource.key.type, kNewGroup, resource.key.instance, resource.key.instanceHigh};
        if (resource.key.type == types::kObjectDefinition) {
            const std::vector<std::uint8_t> definition = renamedDefinition(resource.body, character);
            catalogStrings = fieldAt(definition, kCatalogStringsField);
            out.resources.push_back(dbpf::storeResource(key, definition));
        } else {
            out.resources.push_back(dbpf::storeResource(key, resource.body));
        }
    }
    if (!catalogStrings) {
        throw std::runtime_error("character file: template without an object definition");
    }
    str::Record name;
    const bool petLines = character.isPet && !character.keepsTemplateNames && templateNames != nullptr;
    if (character.keepsTemplateNames) {
        const std::optional<str::Record> kept = templateNames != nullptr ? str::readRecord(templateNames->body) : std::nullopt;
        if (!kept) {
            throw std::runtime_error("character file: template without a name text");
        }
        name.entries = keptNames(*kept);
    } else if (petLines) {
        const std::optional<str::Record> kept = str::readRecord(templateNames->body);
        if (!kept || character.languageNames.size() != kNameLanguages) {
            throw std::runtime_error("character file: a pet without a readable name text or its names in every language");
        }
        name.entries = keptNames(*kept);
        std::size_t line = 0;
        for (std::size_t i = 0; i < name.entries.size(); ++i) {
            str::Entry& e = name.entries[i];
            line = i > 0 && name.entries[i - 1].language == e.language ? line + 1 : 0;
            const auto& [first, surname] = character.languageNames[e.language - 1];
            if (line == 0) {
                e.value = first;
            } else if (line == 2) {
                e.value = surname;
            }
        }
    } else if (character.languageNames.empty()) {
        name.entries = {{1, character.firstName, kNewNameComment}, {1, "", kNewNameComment}, {1, character.surname, kNewNameComment}};
    }
    // Only the first name and surname lines are given in each language, so the line between them
    // has no comment.
    for (std::size_t i = 0; !petLines && i < character.languageNames.size(); ++i) {
        const auto language = static_cast<std::uint8_t>(i + 1);
        const auto& [first, surname] = character.languageNames[i];
        name.entries.push_back({language, first, kNewNameComment});
        name.entries.push_back({language, "", ""});
        name.entries.push_back({language, surname, kNewNameComment});
    }
    out.resources.push_back(dbpf::storeResource({types::kCatalogString, kNewGroup, *catalogStrings, 0}, str::writeRecord(name)));
    out.resources.push_back(dbpf::storeResource({kInstalledPacksType, kNewGroup, 1, 0}, installedPacks));
    for (std::size_t i = 0; i < out.resources.size(); ++i) {
        out.dataOrder.push_back(i);
    }
    return out;
}

} // namespace ts2::sim

namespace ts2::sim {

namespace {

// Sets name line `nameLine` (0 first name, 1 bio, 2 surname) to `text` as the game commits names.
// All three lines are written as shown, falling back to US English where `language` has no text,
// into `language` and into US English too. A language with no lines yet starts as a copy of US
// English.
void commitNames(str::Record& record, std::size_t nameLine, const std::string& text, std::uint8_t language) {
    constexpr std::uint8_t kUsEnglish = 1;
    constexpr std::size_t kLines = 3;
    const auto linesOf = [&record](std::uint8_t lang) {
        std::vector<std::size_t> at;
        for (std::size_t i = 0; i < record.entries.size(); ++i) {
            if (record.entries[i].language == lang) {
                at.push_back(i);
            }
        }
        return at;
    };
    const std::vector<std::size_t> english = linesOf(kUsEnglish);
    if (english.size() <= nameLine) {
        throw std::runtime_error("the character file's names have no such US English line");
    }
    std::vector<std::size_t> own = linesOf(language);
    std::array<std::string, kLines> shown;
    for (std::size_t i = 0; i < kLines; ++i) {
        if (i < own.size() && (language == kUsEnglish || !record.entries[own[i]].value.empty())) {
            shown[i] = record.entries[own[i]].value;
        } else if (i < english.size()) {
            shown[i] = record.entries[english[i]].value;
        }
    }
    shown[nameLine] = text;
    if (own.empty()) {
        // The copy goes in the game's language order.
        auto place = record.entries.begin();
        while (place != record.entries.end() && str::languageOrder(place->language) <= str::languageOrder(language)) {
            ++place;
        }
        std::vector<str::Entry> copy;
        for (const std::size_t i : english) {
            copy.push_back(record.entries[i]);
            copy.back().language = language;
        }
        record.entries.insert(place, copy.begin(), copy.end());
    }
    const auto write = [&](std::uint8_t lang) {
        std::vector<std::size_t> at = linesOf(lang);
        // Lines past the end are added empty, as the game's table adds them.
        auto end = record.entries.begin() + static_cast<std::ptrdiff_t>(at.back() + 1);
        while (at.size() < kLines) {
            end = record.entries.insert(end, str::Entry{lang, "", ""}) + 1;
            at = linesOf(lang);
        }
        for (std::size_t i = 0; i < kLines; ++i) {
            record.entries[at[i]].value = shown[i];
        }
    };
    write(language);
    if (language != kUsEnglish) {
        write(kUsEnglish);
    }
}

std::vector<std::uint8_t> rewriteNameLine(std::span<const std::uint8_t> characterFile, std::size_t nameLine, const std::string& text,
                                          std::uint8_t language) {
    dbpf::PackageImage package = dbpf::readImage(characterFile);
    dbpf::Package reader(characterFile);
    std::optional<std::uint16_t> catalogStrings;
    for (const auto& entry : reader.entries()) {
        if (entry.key.type == types::kObjectDefinition) {
            const std::vector<std::uint8_t> definition = reader.read(entry);
            // A definition too short to hold the field is a broken file.
            if (definition.size() < kFieldsStart + 2 * (kCatalogStringsField + 1)) {
                throw std::runtime_error("the character file's object definition is cut short");
            }
            catalogStrings = fieldAt(definition, kCatalogStringsField);
        }
    }
    if (!catalogStrings) {
        throw std::runtime_error("the character file has no object definition");
    }
    for (auto& resource : package.resources) {
        if (resource.key.type != types::kCatalogString || resource.key.instance != *catalogStrings) {
            continue;
        }
        std::optional<str::Record> record;
        for (const auto& entry : reader.entries()) {
            if (entry.key == resource.key) {
                record = str::readRecord(reader.read(entry));
            }
        }
        if (!record) {
            throw std::runtime_error("the character file's names can't be read");
        }
        commitNames(*record, nameLine, text, language);
        resource = dbpf::storeResource(resource.key, str::writeRecord(*record));
        return dbpf::writeImage(package);
    }
    throw std::runtime_error("the character file has no names");
}

} // namespace

std::vector<std::uint8_t> rewriteBio(std::span<const std::uint8_t> characterFile, const std::string& bio, std::uint8_t language) {
    return rewriteNameLine(characterFile, 1, bio, language);
}

std::vector<std::uint8_t> rewriteFirstName(std::span<const std::uint8_t> characterFile, const std::string& name, std::uint8_t language) {
    return rewriteNameLine(characterFile, 0, name, language);
}

std::vector<std::uint8_t> rewriteSurname(std::span<const std::uint8_t> characterFile, const std::string& surname, std::uint8_t language) {
    return rewriteNameLine(characterFile, 2, surname, language);
}

std::vector<std::uint8_t> withArchives(std::span<const std::uint8_t> characterFile, std::span<const std::uint32_t> deleted,
                                       std::span<const ArchiveBytes> archives, std::optional<std::uint32_t> lastId) {
    dbpf::PackageImage package = dbpf::readImage(characterFile);
    dbpf::removeResources(package, [&](const dbpf::ResourceKey& key) {
        const bool gone = std::ranges::find(deleted, key.instance) != deleted.end();
        const bool copy = key.type == archive::kMaterialCopy || key.type == archive::kTextureCopy;
        return copy ? gone || std::ranges::find(archives, key.instance, &ArchiveBytes::id) != archives.end()
                    : gone && key.type == archive::kType && key.instanceHigh == 0;
    });
    const auto put = [&](const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
        for (auto& resource : package.resources) {
            if (resource.key == key) {
                resource = dbpf::storeResource(key, body);
                return;
            }
        }
        package.resources.push_back(dbpf::storeResource(key, body));
        package.dataOrder.push_back(package.resources.size() - 1);
    };
    for (const ArchiveBytes& written : archives) {
        put({archive::kType, 0xFFFFFFFF, written.id, 0}, written.bytes);
        for (const archive::PictureCopy& picture : written.pictures) {
            put({picture.type, 0xFFFFFFFF, written.id, picture.key}, picture.bytes);
        }
    }
    if (lastId) {
        constexpr std::uint32_t kCounterVersion = 4;
        std::vector<std::uint8_t> counter;
        for (const std::uint32_t word : {kCounterVersion, *lastId}) {
            for (int shift = 0; shift < 32; shift += 8) {
                counter.push_back(static_cast<std::uint8_t>(word >> shift));
            }
        }
        put({archive::kCounterType, 0xFFFFFFFF, 0, 0}, counter);
    }
    return dbpf::writeImage(package);
}

} // namespace ts2::sim
