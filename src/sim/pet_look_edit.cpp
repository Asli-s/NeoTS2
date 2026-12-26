#include "sim/pet_look_edit.hpp"

#include "content/downloads.hpp"
#include "formats/dbpf.hpp"
#include "formats/reference_list.hpp"
#include "sim/new_breed.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <exception>
#include <iterator>
#include <string_view>
#include <utility>

namespace ts2::sim {

namespace {

using Properties = std::vector<propset::Property>;

constexpr std::uint32_t kPartType = 0xEBCF3E27;
constexpr std::uint32_t kMostListed = 256;  // a broken file could claim any number
constexpr const char* kNullGuid = "00000000-0000-0000-0000-000000000000";

propset::Property number(const std::string& name, std::uint32_t value) {
    return {propset::kUintType, name, value, {}, {}};
}

propset::Property text(const std::string& name, const std::string& value) {
    return {propset::kStringType, name, 0, value, {}};
}

const propset::Property* find(const Properties& from, std::string_view name) {
    const auto it = std::ranges::find(from, name, &propset::Property::name);
    return it != from.end() ? &*it : nullptr;
}

std::uint32_t wordOf(const Properties& from, std::string_view name) {
    const auto* p = find(from, name);
    return p != nullptr ? p->word : 0;
}

std::string textOf(const Properties& from, std::string_view name) {
    const auto* p = find(from, name);
    return p != nullptr ? p->text : std::string();
}

// Puts `made` where the first property `old` takes stood, or right after the last one `after` takes.
template <typename Old, typename After>
void replaceList(Properties& in, Properties made, Old old, After after) {
    auto at = std::ranges::find_if(in, old);
    if (at == in.end()) {
        at = std::find_if(in.rbegin(), in.rend(), after).base();
        if (at == in.begin()) {
            at = in.end();
        }
    }
    const auto place = at - in.begin();
    std::erase_if(in, old);
    in.insert(in.begin() + std::min<std::ptrdiff_t>(place, std::ssize(in)), std::make_move_iterator(made.begin()), std::make_move_iterator(made.end()));
}

bool isCoatLayer(const propset::Property& p) {
    return p.name == "coatlayers" || isNumbered(p.name, "coattex") || isNumbered(p.name, "coatmask") || isNumbered(p.name, "coatmaskamt");
}

bool isCollar(const propset::Property& p) {
    return p.name == "numpacc" || isNumbered(p.name, "pacc");
}

bool isBodyOption(const propset::Property& p) {
    return isNumbered(p.name, "petbodyoption");
}

bool isSculptStep(const propset::Property& p) {
    return p.name == "numpsd" || isNumbered(p.name, "psd");
}

bool isMeshOverlay(const propset::Property& p) {
    return p.name == "numpbd" || isNumbered(p.name, "pbd");
}

bool isFurKind(const propset::Property& p) {
    return p.name == "coatflags";
}

bool isCoatShape(const propset::Property& p) {
    return p.name == "coatshapemod" || p.name == "coatshapemodamt";
}

std::vector<std::string> listOf(const Properties& from, std::string_view count, const std::string& stem) {
    std::vector<std::string> out;
    const std::uint32_t listed = std::min(wordOf(from, count), kMostListed);
    for (std::uint32_t i = 0; i < listed; ++i) {
        out.push_back(textOf(from, stem + std::to_string(i)));
    }
    return out;
}

Properties listed(const std::string& count, const std::string& stem, const std::vector<std::string>& families) {
    Properties made{number(count, static_cast<std::uint32_t>(families.size()))};
    for (std::size_t i = 0; i < families.size(); ++i) {
        made.push_back(text(stem + std::to_string(i), families[i]));
    }
    return made;
}

std::string guidOf(const Properties& from, std::string_view name) {
    const std::string guid = textOf(from, name);
    return guid == kNullGuid ? std::string() : guid;
}

template <typename Taken, typename After>
void takeList(PetLook& look, const Properties& from, Taken taken, After after) {
    Properties made;
    std::ranges::copy_if(from, std::back_inserter(made), taken);
    replaceList(look.ageData, std::move(made), taken, after);
}

} // namespace

bool isNumbered(std::string_view name, std::string_view stem) {
    return name.size() > stem.size() && name.starts_with(stem) &&
           std::ranges::all_of(name.substr(stem.size()), [](unsigned char c) { return std::isdigit(c) != 0; });
}

std::string plainCoatColour(std::uint32_t species) {
    constexpr std::uint32_t kCat = 8;
    return species == kCat ? "815e9f4a-2c5f-42eb-950d-5060cbd2567d" : "4d7b1f8e-0d23-4f13-b5d3-343f2dc9f1ee";
}

std::vector<CoatMark> coatMarks(const PetLook& look) {
    std::vector<CoatMark> out;
    const std::uint32_t count = std::min(wordOf(look.ageData, "coatlayers"), kMostListed);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::string n = std::to_string(i);
        const auto* amount = find(look.ageData, "coatmaskamt" + n);
        out.push_back({textOf(look.ageData, "coattex" + n), textOf(look.ageData, "coatmask" + n), amount != nullptr ? amount->word : 255});
    }
    return out;
}

void setCoatMarks(PetLook& look, const std::vector<CoatMark>& marks) {
    if (marks.empty()) {
        return;
    }
    Properties made{number("coatlayers", static_cast<std::uint32_t>(marks.size()))};
    for (std::size_t i = 0; i < marks.size(); ++i) {
        const std::string n = std::to_string(i);
        made.push_back(text("coattex" + n, marks[i].colour));
        made.push_back(text("coatmask" + n, marks[i].marking));
        made.push_back(number("coatmaskamt" + n, std::min(marks[i].amount, 255u)));
    }
    replaceList(look.ageData, std::move(made), isCoatLayer, [](const propset::Property& p) { return p.name == "alteyecolor"; });
}

std::uint32_t furKind(const PetLook& look) {
    return wordOf(look.ageData, "coatflags");
}

void setFurKind(PetLook& look, std::uint32_t kind) {
    if (const auto it = std::ranges::find(look.ageData, "coatflags", &propset::Property::name); it != look.ageData.end()) {
        it->word = kind;
    } else {
        look.ageData.push_back(number("coatflags", kind));
    }
}

std::vector<std::string> collars(const PetLook& look) {
    return listOf(look.ageData, "numpacc", "pacc");
}

void setCollars(PetLook& look, const std::vector<std::string>& families) {
    replaceList(look.ageData, listed("numpacc", "pacc", families), isCollar, isMeshOverlay);
}

PetEyes petEyes(const PetLook& look) {
    return {guidOf(look.ageData, "eyecolor"), guidOf(look.ageData, "alteyecolor")};
}

void setPetEyes(PetLook& look, const PetEyes& eyes) {
    // A look may leave an empty eye out, as most breeds do with their second one.
    const auto put = [&](const char* name, const std::string& family, const char* after) {
        if (family.empty() && find(look.ageData, name) == nullptr) {
            return;
        }
        replaceList(look.ageData, {text(name, family.empty() ? kNullGuid : family)}, [&](const propset::Property& p) { return p.name == name; },
                    [&](const propset::Property& p) { return p.name == after; });
    };
    put("eyecolor", eyes.right, "haircolor");
    put("alteyecolor", eyes.left, "listcntOverride");
}

std::string bodyOption(const PetLook& look, std::uint32_t option) {
    return guidOf(look.ageData, "petbodyoption" + std::to_string(option));
}

void setBodyOption(PetLook& look, std::uint32_t option, const std::string& family) {
    const std::string name = "petbodyoption" + std::to_string(option);
    replaceList(look.ageData, {text(name, family)}, [&](const propset::Property& p) { return p.name == name; },
                [](const propset::Property& p) { return p.name == "alteyecolor" || p.name == "listcntOverride" || p.name == "petbodyoption0"; });
}

std::vector<std::string> furPieces(const PetLook& look) {
    return listOf(look.ageData, "numpbd", "pbd");
}

void setFurPieces(PetLook& look, const std::vector<std::string>& families) {
    replaceList(look.ageData, listed("numpbd", "pbd", families), isMeshOverlay, isSculptStep);
}

void takeCoat(PetLook& look, const Properties& coat) {
    setCoatMarks(look, coatMarks(PetLook{coat, {}, {}}));
    if (PetEyes eyes{guidOf(coat, "eyecolor"), guidOf(coat, "alteyecolor")}; !eyes.right.empty()) {
        setPetEyes(look, eyes);
    }
}

void takeBreed(PetLook& look, const scene::pet::Breed& breed) {
    const Properties& from = breed.ageData;
    takeCoat(look, from);
    takeList(look, from, isBodyOption, [](const propset::Property& p) { return p.name == "listcntOverride"; });
    takeList(look, from, isSculptStep, isCoatLayer);
    takeList(look, from, isMeshOverlay, isSculptStep);
    takeList(look, from, isFurKind, [](const propset::Property& p) { return isCollar(p) || isMeshOverlay(p); });
    takeList(look, from, isCoatShape, isFurKind);
}

std::optional<PetLook> petLookOf(dbpf::Package& character) {
    auto breed = breedOf(character);
    if (!breed) {
        return std::nullopt;
    }
    PetLook look{std::move(breed->ageData), breed->skeleton, {}};
    for (const dbpf::IndexEntry& e : character.entries()) {
        if (e.key.type == kPartType) {
            look.stages.insert(propset::number(propset::parse(character.read(e)), "age"));
        }
    }
    look.stages.insert(wordOf(look.ageData, "age"));
    return look;
}

std::vector<scenegraph::Link> ageDataKeys(const std::filesystem::path& package) try {
    constexpr std::uint32_t kAgeData = 0xAC598EAC, kOwnGroup = 0xFFFFFFFF;
    const dbpf::Package read{package};
    const std::uint32_t own = content::packageNameGroup(package);
    std::vector<scenegraph::Link> keys;
    for (const dbpf::IndexEntry& e : read.entries()) {
        if (e.key.type == kAgeData) {
            keys.push_back({e.key.type, e.key.group == kOwnGroup ? own : e.key.group, e.key.instance, e.key.instanceHigh});
        }
    }
    return keys;
} catch (const std::exception&) {
    return {};
}

std::vector<std::uint8_t> withPetLook(scene::Assets& assets, std::span<const std::uint8_t> characterFile, const PetLookParts& parts) {
    // Age data, parts, models, nodes, shapes, meshes, materials and resource lists.
    static constexpr std::array<std::uint32_t, 8> kRebuilt{0xAC598EAC, 0xEBCF3E27, 0xE519C933, 0x7BA3838C, 0xFC6EB1F7,
                                                           0xAC4F8687, 0x49596978, 0xAC506764};
    dbpf::PackageImage package = dbpf::readImage(characterFile);
    dbpf::removeResources(package, [](const dbpf::ResourceKey& key) { return std::ranges::find(kRebuilt, key.type) != kRebuilt.end(); });
    addPetLook(package, assets, parts);
    return dbpf::writeImage(package);
}

} // namespace ts2::sim
