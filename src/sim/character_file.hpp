#pragma once

#include "formats/object_archive.hpp"
#include "formats/dbpf_writer.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::sim {

// A resource of the template a new character is made from, as the installed game holds it (the
// highest pack's version of each key).
struct TemplateResource {
    dbpf::ResourceKey key;
    std::vector<std::uint8_t> body;
};

struct NewCharacter {
    std::string fileName;    // the package's name without ".package", "<hood>_User<5 digits>"
    std::string firstName;   // empty for a baby born without one
    std::string surname;
    std::uint32_t guid = 0;          // its new object type
    std::uint32_t templateGuid = 0;  // the template it is made from
    // For a Sim Make New Character named, its first name and surname in each language (by language
    // - 1). Empty for a newborn, whose names are written in US English alone.
    std::vector<std::pair<std::string, std::string>> languageNames;
    // Set for a Sim of a template that keeps its own first name (definition field 0x30). Its name
    // text then takes the template's own lines in each language, the US English ones where the
    // template lacks a language, with an empty surname.
    bool keepsTemplateNames = false;
    // Set for a pet. Where its template has a name text, the pet's takes that one's lines and their
    // comments in each language, with its own name and surname put in.
    bool isPet = false;
};

// The comment every text of a Sim's name gets when the game names a new Sim. Where the game takes
// it from is not known yet. Every Sim born in a game of this version has it.
inline constexpr const char* kNewNameComment = "Sims 2 EP16: Needs Text";

// The first number from 0 with no "<hood>_User<number>.package" among `existing` (the names of the
// Characters folder's files), as five digits. Empty when all of 0 to 31999 are taken, the game's
// limit.
std::string newCharacterFileName(std::string_view hood, std::span<const std::string> existing);

// The game's languages a made Sim's name is written in.
inline constexpr std::size_t kNameLanguages = 44;

// Row `row` of a name table in each of the game's 44 languages, as Make New Character names a Sim:
// the row in that language, or the US English row when the table lacks the language, is shorter, or
// holds an empty text there. `lists` holds the table's texts by language - 1. Empty when the US
// English list has no such row.
std::vector<std::string> inEveryLanguage(const std::vector<std::vector<std::string>>& lists, std::size_t row);

// A new character's package as the game starts it: every resource of `templ` (the template's
// group) but its name map (NREF), under group 0xFFFFFFFF. The object definition becomes a person
// (type 2) under the new GUID, with the template's GUID in fields 0x46 and 0x47, named
// "<file> - <first name>". It gets the name text the object definition points to (CTSS), in each
// language of `languageNames` when it has them, and `installedPacks`, the installed packs record
// (0xEBFEE342) every file the game writes holds. Its look is not in it. Throws std::runtime_error for a template without an object definition,
// one of a layout not known, or a name too long.
dbpf::PackageImage newCharacterPackage(std::span<const TemplateResource> templ, const NewCharacter& character,
                                       std::span<const std::uint8_t> installedPacks);

// The first US English line of a template's name text. Empty when the template has none.
std::string templateFirstName(std::span<const TemplateResource> templ);

// A character file with the Sim's bio replaced, as the game's save writes it. The game commits first
// name, bio and surname together, as shown in `language` (1 US English), into that language and
// into US English. Other languages are kept. Throws std::runtime_error when the US English names
// lack the line or the file can't be read.
std::vector<std::uint8_t> rewriteBio(std::span<const std::uint8_t> characterFile, const std::string& bio, std::uint8_t language);

// The same for the first name and the surname, as the game's save writes ones a script changed.
std::vector<std::uint8_t> rewriteFirstName(std::span<const std::uint8_t> characterFile, const std::string& name, std::uint8_t language);
std::vector<std::uint8_t> rewriteSurname(std::span<const std::uint8_t> characterFile, const std::string& surname, std::uint8_t language);

// A character file (or the neighborhood's package) with the object archives `deleted` taken out,
// then `archives` (0x4F6FD33D, by id) put in over any of the same id, and its archive counter
// (0x0F9F0C21) set to `lastId` when given, as the game keeps inventory objects. A deleted archive
// or one put in anew takes its old copies of the lot's materials with it. Throws std::runtime_error when the file can't be read.
struct ArchiveBytes {
    std::uint32_t id = 0;
    std::span<const std::uint8_t> bytes;
    std::span<const archive::PictureCopy> pictures;
};
std::vector<std::uint8_t> withArchives(std::span<const std::uint8_t> characterFile, std::span<const std::uint32_t> deleted,
                                       std::span<const ArchiveBytes> archives, std::optional<std::uint32_t> lastId);

} // namespace ts2::sim
