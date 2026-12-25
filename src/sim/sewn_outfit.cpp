#include "sim/sewn_outfit.hpp"

#include "formats/hash.hpp"
#include "formats/qfs.hpp"
#include "formats/reference_list.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>

namespace ts2::sim {

namespace {

namespace fs = std::filesystem;
using scenegraph::Link;

constexpr std::uint32_t kMaterialType = 0x49596978, kMaterialGroup = 0x1C0532FA;
constexpr const char* kFlesh = "flesh";

// The start of a pattern's material names. Young adults wear the adults' patterns.
const char* materialPrefix(const SewnClothes& clothes) {
    constexpr std::uint32_t kToddler = 1, kChild = 2, kTeen = 4, kElder = 0x10, kFemale = 1;
    const bool woman = (clothes.gender & kFemale) != 0;
    switch (clothes.age) {
    case kToddler: return "pu";
    case kChild: return "cu";
    case kTeen: return woman ? "tf" : "tm";
    case kElder: return woman ? "ef" : "em";
    default: return woman ? "af" : "am";
    }
}

Link fabricMaterial(const SewnClothes& clothes, std::size_t part) {
    const auto key = hash::scenegraphKey(std::format("{}bodysewingmachine_part{}_dm{}_txmt", materialPrefix(clothes), part + 1, clothes.fabrics[part] + 1));
    return {kMaterialType, kMaterialGroup, key.instance, key.instanceHigh};
}

propset::Property number(std::string name, std::uint32_t value) {
    propset::Property p;
    p.name = std::move(name);
    p.word = value;
    return p;
}

const propset::Property* find(const std::vector<propset::Property>& properties, const std::string& name) {
    const auto it = std::ranges::find(properties, name, &propset::Property::name);
    return it != properties.end() ? &*it : nullptr;
}

std::optional<Link> materialOf(const OutfitRecord& outfit, std::string_view subset) {
    const auto* count = find(outfit.properties, "numoverrides");
    // Each override has its own properties, so a set can't have more than it has properties.
    const std::size_t overrides = count != nullptr ? std::min<std::size_t>(count->word, outfit.properties.size()) : 0;
    for (std::size_t i = 0; i < overrides; ++i) {
        const auto* name = find(outfit.properties, std::format("override{}subset", i));
        const auto* at = find(outfit.properties, std::format("override{}resourcekeyidx", i));
        if (name != nullptr && name->text == subset && at != nullptr && at->word < outfit.links.size()) {
            return outfit.links[at->word];
        }
    }
    return std::nullopt;
}

std::optional<std::vector<std::uint8_t>> stored(const dbpf::PackageImage& package, const dbpf::ResourceKey& key) {
    const auto it = std::ranges::find(package.resources, key, &dbpf::StoredResource::key);
    if (it == package.resources.end()) {
        return std::nullopt;
    }
    return it->compressed ? qfs::decompress(it->bytes) : it->bytes;
}

} // namespace

OutfitRecord sewnOutfit(OutfitRecord pattern, const SewnClothes& clothes) {
    constexpr std::size_t kModelLinks = 2;  // the model and the shape come before the materials
    const auto flesh = materialOf(pattern, kFlesh);
    if (!flesh || pattern.links.size() < kModelLinks) {
        throw std::runtime_error("the sewing pattern has no skin material");
    }
    OutfitRecord out;
    out.links.assign(pattern.links.begin(), pattern.links.begin() + kModelLinks);
    for (propset::Property& p : pattern.properties) {
        if (p.name == "age") {
            p.word = clothes.age;
        }
        if (!p.name.starts_with("override") && p.name != "numoverrides") {
            out.properties.push_back(std::move(p));
        }
    }
    std::vector<std::pair<std::string, Link>> materials{{kFlesh, *flesh}};
    for (std::size_t part = 0; part < kSewnParts; ++part) {
        materials.emplace_back(std::format("part{}", part + 1), fabricMaterial(clothes, part));
    }
    out.properties.push_back(number("numoverrides", static_cast<std::uint32_t>(materials.size())));
    for (std::size_t i = 0; i < materials.size(); ++i) {
        propset::Property subset;
        subset.type = propset::kStringType;
        subset.name = std::format("override{}subset", i);
        subset.text = materials[i].first;
        out.properties.push_back(number(std::format("override{}shape", i), 0));
        out.properties.push_back(std::move(subset));
        out.properties.push_back(number(std::format("override{}resourcekeyidx", i), static_cast<std::uint32_t>(out.links.size())));
        out.links.push_back(materials[i].second);
    }
    return out;
}

// BUGFIX: the game adds the fabrics' digits to the pattern's number and stops there. The patterns are
// numbered one after another, so a toddler girl's outfit in the second fabric was the toddler boy's in
// the first, and a young adult got the adult's. A number another outfit has is passed over here.
Link addSewnOutfit(dbpf::PackageImage& package, const Link& pattern, const SewnClothes& clothes, const OutfitRecord& outfit,
                   const std::function<bool(const Link&)>& taken) {
    constexpr std::uint32_t kNextTry = 1000;  // past the fabrics' three digits
    const auto properties = propset::writeBinary(outfit.properties);
    const auto links = reflist::write(outfit.links);
    Link key = pattern;
    key.instanceHigh = 0;
    key.instance += clothes.fabrics[0] + clothes.fabrics[1] * 10u + clothes.fabrics[2] * 100u;
    for (;; key.instance += kNextTry) {
        const dbpf::ResourceKey own{key.type, key.group, key.instance, key.instanceHigh};
        const dbpf::ResourceKey ownLinks{reflist::kType, key.group, key.instance, key.instanceHigh};
        const auto oldProperties = stored(package, own), oldLinks = stored(package, ownLinks);
        if (oldProperties && oldLinks) {
            if (*oldProperties == properties && *oldLinks == links) {
                return key;
            }
            continue;
        }
        if (oldProperties || oldLinks || taken(key)) {
            continue;
        }
        for (const auto& [name, bytes] : {std::pair{own, &properties}, std::pair{ownLinks, &links}}) {
            package.dataOrder.push_back(package.resources.size());
            package.resources.push_back(dbpf::storeResource(name, *bytes));
        }
        // The directory of compressed resources goes last, so the outfits already there stay in place.
        package.directoryIndexPosition = package.resources.size();
        package.directoryDataPosition = package.dataOrder.size();
        return key;
    }
}

Link storeSewnOutfit(const fs::path& file, const Link& pattern, const SewnClothes& clothes, const OutfitRecord& outfit,
                     const std::function<bool(const Link&)>& taken) {
    std::error_code error;
    fs::create_directories(file.parent_path(), error);
    dbpf::PackageImage package;
    if (fs::exists(file, error)) {
        std::ifstream in(file, std::ios::binary);
        const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), {}};
        package = dbpf::readImage(bytes);
    }
    const std::size_t before = package.resources.size();
    const Link key = addSewnOutfit(package, pattern, clothes, outfit, taken);
    if (package.resources.size() == before) {
        return key;
    }
    const std::vector<std::uint8_t> bytes = dbpf::writeImage(package);
    dbpf::verifyImage(bytes, package);
    // Written beside the file first, so a full disk can't break the outfits sewn before.
    fs::path written = file;
    written += ".new";
    std::ofstream out(written, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (out) {
        fs::rename(written, file, error);
    }
    if (!out || error) {
        std::error_code ignored;
        fs::remove(written, ignored);
        throw std::runtime_error("the sewn outfits' file can't be written");
    }
    return key;
}

} // namespace ts2::sim
