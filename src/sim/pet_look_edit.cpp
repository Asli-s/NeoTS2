#include "sim/pet_look_edit.hpp"

#include "formats/dbpf.hpp"
#include "formats/reference_list.hpp"
#include "sim/new_breed.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>
#include <utility>

namespace ts2::sim {

namespace {

using Properties = std::vector<propset::Property>;

constexpr std::uint32_t kPartType = 0xEBCF3E27;
constexpr std::uint32_t kMostListed = 256;  // a broken file could claim any number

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

bool numbered(std::string_view name, std::string_view stem) {
    return name.size() > stem.size() && name.starts_with(stem) &&
           std::ranges::all_of(name.substr(stem.size()), [](unsigned char c) { return std::isdigit(c) != 0; });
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
    return p.name == "coatlayers" || numbered(p.name, "coattex") || numbered(p.name, "coatmask") || numbered(p.name, "coatmaskamt");
}

bool isCollar(const propset::Property& p) {
    return p.name == "numpacc" || numbered(p.name, "pacc");
}

} // namespace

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
    std::vector<std::string> out;
    const std::uint32_t count = std::min(wordOf(look.ageData, "numpacc"), kMostListed);
    for (std::uint32_t i = 0; i < count; ++i) {
        out.push_back(textOf(look.ageData, "pacc" + std::to_string(i)));
    }
    return out;
}

void setCollars(PetLook& look, const std::vector<std::string>& families) {
    Properties made{number("numpacc", static_cast<std::uint32_t>(families.size()))};
    for (std::size_t i = 0; i < families.size(); ++i) {
        made.push_back(text("pacc" + std::to_string(i), families[i]));
    }
    replaceList(look.ageData, std::move(made), isCollar,
                [](const propset::Property& p) { return p.name == "numpbd" || numbered(p.name, "pbd"); });
}

void takeCoat(PetLook& look, const Properties& coat) {
    setCoatMarks(look, coatMarks(PetLook{coat, {}, {}}));
    for (const char* name : {"eyecolor", "alteyecolor"}) {
        const auto* eye = find(coat, name);
        const auto own = std::ranges::find(look.ageData, name, &propset::Property::name);
        if (eye != nullptr && own != look.ageData.end()) {
            own->text = eye->text;
        }
    }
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
