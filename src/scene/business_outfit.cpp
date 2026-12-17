#include "scene/business_outfit.hpp"

#include "formats/propset.hpp"

#include <string>
#include <vector>

namespace ts2::scene {

namespace {

constexpr std::uint32_t kHair = 0x01, kTop = 0x04, kBody = 0x08, kBottom = 0x10;
constexpr std::uint32_t kAllParts = 0x3FFF;
constexpr std::uint32_t kEveryday = 0x01, kHuman = 1;

std::uint32_t listKey(std::uint32_t category, std::uint32_t part) {
    return category << 16 | part;
}

std::string textOf(const AgeData& data, const char* property, const char* missing) {
    const auto it = data.properties.find(property);
    return it != data.properties.end() && !it->second.empty() ? it->second : std::string(missing);
}

} // namespace

void copyOutfit(AgeData& data, std::uint32_t from, std::uint32_t to, std::uint32_t parts) {
    if (from == to) {
        return;
    }
    const std::uint32_t wanted = parts == 0 ? kAllParts : parts;
    for (std::uint32_t part = 1; part < kAllParts; part <<= 1) {
        if ((wanted & part) == 0) {
            continue;
        }
        const auto it = data.lists.find(listKey(from, part));
        if (it != data.lists.end() && !it->second.empty()) {
            data.lists[listKey(to, part)] = it->second;
        } else {
            data.lists.erase(listKey(to, part));
        }
    }
}

AgeData businessOutfitStart(AgeData sim, std::uint32_t wearing, const AgeData* worn) {
    if (wearing != kWorkOutfit) {
        copyOutfit(sim, wearing, kWorkOutfit);
        return sim;
    }
    if (worn != nullptr) {
        for (const std::uint32_t part : {kHair, kTop, kBody, kBottom}) {
            const auto it = worn->lists.find(listKey(kWorkOutfit, part));
            if (it != worn->lists.end() && !it->second.empty()) {
                sim.lists[listKey(kWorkOutfit, part)] = it->second;
            } else {
                sim.lists.erase(listKey(kWorkOutfit, part));
            }
        }
    }
    return sim;
}

content::LotOutfit businessOutfit(const AgeData& planned) {
    constexpr const char* kNoGuid = "00000000-0000-0000-0000-000000000000";
    // Its "validparts" (0x3A6): hair colour, hair, outfits, age, gender and species.
    constexpr std::uint32_t kPutsOn = 0x3A6;
    content::LotOutfit outfit;
    outfit.made = true;
    auto& p = outfit.properties;
    p["product"] = std::to_string(0xFFFF);
    p["age"] = textOf(planned, "age", "0");
    p["gender"] = textOf(planned, "gender", "0");
    p["species"] = std::to_string(propset::number(planned.properties, "species") != 0 ? propset::number(planned.properties, "species") : kHuman);
    p["allowedparts"] = std::to_string(0x3F);
    p["stretch"] = textOf(planned, "stretch", "1");
    p["skincolor"] = kNoGuid;
    p["haircolor"] = textOf(planned, "haircolor", kNoGuid);
    p["eyecolor"] = kNoGuid;
    p["skeletonkeyidx"] = "0";
    p["fitness"] = "0";
    p["validparts"] = std::to_string(kPutsOn);
    p["activecat"] = std::to_string(kWorkOutfit);
    p["creatorid"] = kNoGuid;
    // The skeleton of a new outfit's age data, an adult human's whatever the age.
    outfit.references = {{0xE519C933, 0x1C0532FA, 0xFF6B8A91, 0x3CC1ADAA}};
    std::uint32_t lists = 0;
    for (const std::uint32_t part : {kHair, kTop, kBody, kBottom}) {
        const auto list = planned.lists.find(listKey(part == kHair ? kEveryday : kWorkOutfit, part));
        if (list == planned.lists.end() || list->second.empty()) {
            continue;
        }
        const std::string number = std::to_string(lists++);
        p["ls" + number] = std::to_string(list->second.size());
        p["lk" + number] = std::to_string(listKey(kWorkOutfit, part));
        for (std::size_t i = 0; i < list->second.size(); ++i) {
            p["le" + number + "_" + std::to_string(i)] = std::to_string(outfit.references.size());
            outfit.references.push_back(list->second[i]);
        }
    }
    p["listcnt"] = std::to_string(lists);
    return outfit;
}

bool businessOutfitSuits(const content::LotOutfit& outfit, std::uint32_t age, std::uint32_t gender, std::uint32_t species) {
    const auto suits = [&](const char* property, std::uint32_t sims) {
        const std::uint32_t madeFor = propset::number(outfit.properties, property);
        return madeFor == 0 || (madeFor & sims) != 0;
    };
    return suits("age", age) && suits("gender", gender) && suits("species", species);
}

} // namespace ts2::scene
