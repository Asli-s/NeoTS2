#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "sim/lot_save_detail.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <string>

namespace ts2::sim::lot_save_detail {

namespace {

constexpr std::uint32_t kGroup = 0xFFFFFFFF, kPicture = 0x0C7E9A76;
constexpr std::uint32_t kBinaryIndex = 0x0C560F39, kCollection = 0x6C4F359D;
// The collection every business outfit of a lot is filed under, one a lot.
constexpr dbpf::ResourceKey kOutfitCollection{kCollection, kGroup, 0xB08EF162, types::kLotOutfitInstanceHigh};
constexpr const char* kNoGuid = "00000000-0000-0000-0000-000000000000";

dbpf::ResourceKey outfitKey(std::uint32_t type, std::uint32_t number) {
    return {type, kGroup, number, types::kLotOutfitInstanceHigh};
}

scenegraph::Link linkTo(const dbpf::ResourceKey& key) {
    return {key.type, key.group, key.instance, key.instanceHigh};
}

propset::Property uintProperty(std::string name, std::uint32_t value) {
    return {propset::kUintType, std::move(name), value, {}, {}};
}

propset::Property sortIndex() {
    return {propset::kIntType, "sortindex", 0, {}, {}};
}

propset::Property textProperty(std::string name, std::string value) {
    return {propset::kStringType, std::move(name), 0, std::move(value), {}};
}

std::string textOf(const content::LotOutfit& outfit, const std::string& name) {
    const auto it = outfit.properties.find(name);
    return it != outfit.properties.end() ? it->second : std::string();
}

void put(SaveState& save, const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
    auto& resources = save.package.resources;
    const auto at = std::find_if(resources.begin(), resources.end(), [&](const dbpf::StoredResource& r) { return r.key == key; });
    if (at != resources.end()) {
        *at = dbpf::storeResource(key, body);
        return;
    }
    resources.push_back(dbpf::storeResource(key, body));
    save.package.dataOrder.push_back(resources.size() - 1);
}

void writeCollection(SaveState& save) {
    const auto& resources = save.package.resources;
    if (std::any_of(resources.begin(), resources.end(), [](const dbpf::StoredResource& r) { return r.key == kOutfitCollection; })) {
        return;
    }
    put(save, kOutfitCollection,
        propset::writeBinary({textProperty("type", "gamesim"), uintProperty("iconidx", 0), uintProperty("stringsetidx", 0),
                              textProperty("creatorid", kNoGuid), sortIndex(), uintProperty("flags", 0x1D),
                              uintProperty("stringindex", 0)}));
    const std::vector<scenegraph::Link> none(1);
    put(save, {reflist::kType, kGroup, kOutfitCollection.instance, kOutfitCollection.instanceHigh}, reflist::write(none));
}

} // namespace

std::vector<propset::Property> outfitProperties(const content::LotOutfit& outfit) {
    std::vector<propset::Property> out;
    const auto number = [&](const std::string& name) { out.push_back(uintProperty(name, propset::number(outfit.properties, name))); };
    const auto text = [&](const std::string& name) { out.push_back(textProperty(name, textOf(outfit, name))); };
    for (const char* name : {"product", "age", "gender", "species", "allowedparts"}) {
        number(name);
    }
    out.push_back({propset::kFloatType, "stretch", std::bit_cast<std::uint32_t>(std::strtof(textOf(outfit, "stretch").c_str(), nullptr)), {}, {}});
    for (const char* name : {"skincolor", "haircolor", "eyecolor"}) {
        text(name);
    }
    for (const char* name : {"skeletonkeyidx", "fitness", "validparts", "activecat"}) {
        number(name);
    }
    text("creatorid");
    number("listcnt");
    const std::uint32_t lists = propset::number(outfit.properties, "listcnt");
    for (std::uint32_t i = 0; i < lists; ++i) {
        const std::string at = std::to_string(i);
        text("ls" + at);
        text("lk" + at);
        const std::uint32_t entries = propset::number(outfit.properties, "ls" + at);
        for (std::uint32_t j = 0; j < entries; ++j) {
            number("le" + at + "_" + std::to_string(j));
        }
    }
    return out;
}

void writeLotPictures(SaveState& save) {
    constexpr std::uint32_t kMaterial = 0x49596978, kTexture = 0x1C4A276C;
    const auto putNamed = [&](std::uint32_t type, const std::string& name, const std::vector<std::uint8_t>& body) {
        const hash::ScenegraphKey key = hash::scenegraphKey(name);
        put(save, {type, kGroup, key.instance, key.instanceHigh}, body);
    };
    for (const content::LotPicture& picture : save.world.lotPictures()) {
        putNamed(kTexture, picture.name + "_txtr", picture.texture);
        putNamed(kMaterial, picture.name + "_txmt", picture.material);
    }
}

void writeLotOutfits(SaveState& save) {
    const auto& removed = save.world.removedLotOutfits();
    if (!removed.empty()) {
        dbpf::removeResources(save.package, [&](const dbpf::ResourceKey& key) {
            return key.group == kGroup && key.instanceHigh == types::kLotOutfitInstanceHigh && removed.contains(key.instance) &&
                   (key.type == types::kAgeData || key.type == reflist::kType || key.type == kBinaryIndex || key.type == kPicture);
        });
    }
    for (const auto& [number, outfit] : save.world.lotOutfits()) {
        if (!outfit.made) {
            continue;
        }
        writeCollection(save);
        const auto key = outfitKey(types::kAgeData, number);
        put(save, key, propset::writeBinary(outfitProperties(outfit)));
        // The catalog entry's reference list has the same key as the outfit's, so the two share one: the
        // outfit's own, then no picture, the collection and the outfit.
        std::vector<scenegraph::Link> references = outfit.references;
        const auto first = static_cast<std::uint32_t>(references.size());
        references.push_back({});
        references.push_back(linkTo(kOutfitCollection));
        references.push_back(linkTo(key));
        put(save, outfitKey(reflist::kType, number), reflist::write(references));
        put(save, outfitKey(kBinaryIndex, number),
            propset::writeBinary({uintProperty("iconidx", first), uintProperty("stringsetidx", first), uintProperty("binidx", first + 1),
                                  uintProperty("objectidx", first + 2), textProperty("creatorid", kNoGuid), sortIndex(),
                                  uintProperty("stringindex", 0)}));
    }
}

} // namespace ts2::sim::lot_save_detail
