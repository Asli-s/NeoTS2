#include "scene/edited_sim.hpp"

#include "formats/propset.hpp"
#include "scene/sims.hpp"

#include <algorithm>

namespace ts2::scene {

namespace {

constexpr std::uint32_t kTeen = 0x04, kAdult = 0x08, kElder = 0x10, kYoungAdult = 0x40;
constexpr std::uint32_t kHuman = 1, kEveryday = 1;
constexpr const char* kGreyHair = "00000005-0000-0000-0000-000000000000";

std::uint32_t listKey(std::uint32_t category, std::uint32_t part) {
    return category << 16 | part;
}

// Young adults share the catalog's adult parts.
std::uint32_t catalogAge(std::uint32_t age) {
    return age == kYoungAdult ? kAdult : age;
}

std::size_t genderIndex(std::uint32_t gender) {
    return gender == 1 ? 0 : 1;
}

const std::string& property(const AgeData& data, const char* name) {
    static const std::string none;
    const auto it = data.properties.find(name);
    return it != data.properties.end() ? it->second : none;
}

} // namespace

std::string shownHairColour(const OutfitCatalog& catalog, const std::string& tone, std::uint32_t age, std::uint32_t gender) {
    constexpr std::uint32_t kHidden = 1;
    const std::string own = catalogGuid(tone);
    const bool offered = std::any_of(catalog.hairTones.begin(), catalog.hairTones.end(), [&](const CatalogPart& t) {
        return (t.age & catalogAge(age)) && (t.gender & gender) && (t.species & kHuman) && !(t.flags & kHidden) && catalogGuid(t.family) == own;
    });
    return !offered && age == kElder ? std::string(kGreyHair) : tone;
}

EditedSim EditedSim::made(std::uint32_t age, std::uint32_t gender, std::vector<std::uint32_t> ages, const OutfitCatalog& catalog,
                          OutfitRandom& random) {
    EditedSim sim;
    sim.age_ = age;
    sim.gender_ = gender;
    sim.ages_ = std::move(ages);
    const MadeLook first = makeLook({age, gender, 0}, {}, catalog, random);
    sim.skin_ = property(first.data, "skincolor");
    sim.hairColour_ = property(first.data, "haircolor");
    sim.eyes_ = property(first.data, "eyecolor");
    sim.faceTemplate_ = first.faceFamily;
    for (const auto& key : first.faceOverlays) {
        if (const CatalogPart* overlay = findPart(catalog, key)) {
            sim.faceOverlays_.push_back(overlay->family);
        }
    }
    sim.randomize(kSkin | kHairColour | kHairs | kClothes, catalog, random);
    return sim;
}

AgeData EditedSim::wardrobeData(std::uint32_t age, std::uint32_t gender, const OutfitCatalog& catalog) const {
    AgeData data;
    data.properties = {{"age", std::to_string(age)},
                       {"gender", std::to_string(gender)},
                       {"species", std::to_string(kHuman)},
                       {"fitness", "0"},
                       {"stretch", age == kTeen ? "0.94" : "1"},
                       {"skincolor", skin_},
                       {"haircolor", shownHairColour(catalog, hairColour_, age, gender)},
                       {"eyecolor", eyes_}};
    if (const auto it = wardrobes_.find({age, gender}); it != wardrobes_.end()) {
        data.lists = it->second;
    }
    return data;
}

void EditedSim::randomize(std::uint32_t parts, const OutfitCatalog& catalog, OutfitRandom& random) {
    MadeLook main;
    main.data = wardrobeData(age_, gender_, catalog);
    if (parts & kSkin) {
        redrawLook(main, {.skin = true}, catalog, random);
        skin_ = property(main.data, "skincolor");
    }
    if (parts & kHairColour) {
        // Drawn as for an adult, so an elder has a colour to go back to.
        main.data.properties["age"] = std::to_string(kAdult);
        redrawLook(main, {.hairColour = true}, catalog, random);
        hairColour_ = property(main.data, "haircolor");
        main.data.properties["age"] = std::to_string(age_);
        main.data.properties["haircolor"] = shownHairColour(catalog, hairColour_, age_, gender_);
    }
    if (parts & (kHairs | kClothes)) {
        drawClothes(parts, catalog, random);
    }
    if (parts & kFace) {
        redrawLook(main, {.face = true}, catalog, random);
        eyes_ = property(main.data, "eyecolor");
        faceTemplate_ = main.faceFamily;
        faceOverlays_.clear();
        for (const auto& key : main.faceOverlays) {
            if (const CatalogPart* overlay = findPart(catalog, key)) {
                faceOverlays_.push_back(overlay->family);
            }
        }
    }
    // A hair drawn is worn in every outfit but the bare skin, the PlantSim's and the spare one.
    if (parts & kHairs) {
        fitHairs(catalog, {0, 1, 2, 3, 4, 5, 6, 8, 9, 12});
    } else {
        fitHairs(catalog);
    }
}

// Starting clothes (catalog flag 4) are drawn first, then from everything, so a starting piece stays
// only where nothing else fits.
void EditedSim::drawClothes(std::uint32_t parts, const OutfitCatalog& catalog, OutfitRandom& random) {
    LookDraw draw;
    draw.hair = (parts & kHairs) != 0;
    draw.clothes = (parts & kClothes) != 0;
    for (const std::uint32_t age : ages_) {
        for (const std::uint32_t gender : {2u, 1u}) {
            MadeLook look;
            look.data = wardrobeData(age, gender, catalog);
            draw.starting = true;
            redrawLook(look, draw, catalog, random);
            draw.starting = false;
            redrawLook(look, draw, catalog, random);
            std::erase_if(look.data.lists, [](const auto& list) {
                const std::uint32_t part = list.first & 0xFFFF;
                return part != kHairPart && part != kTopPart && part != kBottomPart && part != kBodyPart;
            });
            wardrobes_[{age, gender}] = std::move(look.data.lists);
        }
    }
    if (draw.hair) {
        for (const std::uint32_t gender : {1u, 2u}) {
            const auto wardrobe = wardrobes_.find({age_, gender});
            if (wardrobe == wardrobes_.end()) {
                continue;
            }
            const auto hair = wardrobe->second.find(listKey(kEveryday, kHairPart));
            if (hair != wardrobe->second.end() && !hair->second.empty()) {
                hairs_[genderIndex(gender)].fill(hair->second.front());
            }
        }
    }
}

// A hair with no version for the Sim gives way to another for good. Going back to the earlier age
// doesn't bring it back.
void EditedSim::fitHairs(const OutfitCatalog& catalog, const std::vector<std::size_t>& outfits) {
    AgeData data = wardrobeData(age_, gender_, catalog);
    const std::string colour = property(data, "haircolor");
    data.properties["age"] = std::to_string(catalogAge(age_));
    Lists& lists = wardrobes_[{age_, gender_}];
    HairSlots& hairs = hairs_[genderIndex(gender_)];
    for (const std::size_t outfit : outfits) {
        if (!hairs[outfit]) {
            continue;
        }
        const std::uint32_t category = 1u << outfit;
        if (const auto fitted = outfitHair(catalog, data, *hairs[outfit], category, colour, true)) {
            lists[listKey(category, kHairPart)] = {*fitted};
            hairs[outfit] = *fitted;
        } else {
            lists.erase(listKey(category, kHairPart));
        }
    }
}

// By category bit: everyday, formal, undies, pajamas, swimwear, athletic and outerwear.
void EditedSim::fitHairs(const OutfitCatalog& catalog) {
    fitHairs(catalog, {0, 5, 6, 4, 3, 9, 12});
}

bool EditedSim::setAge(std::uint32_t age, const OutfitCatalog& catalog) {
    if (age == age_ || std::find(ages_.begin(), ages_.end(), age) == ages_.end()) {
        return false;
    }
    age_ = age;
    fitHairs(catalog);
    return true;
}

bool EditedSim::setGender(std::uint32_t gender, const OutfitCatalog& catalog) {
    if (gender == gender_ || (gender != 1 && gender != 2)) {
        return false;
    }
    gender_ = gender;
    fitHairs(catalog);
    return true;
}

bool EditedSim::setSkin(const std::string& tone, const OutfitCatalog& catalog) {
    if (catalogGuid(tone) == catalogGuid(skin_)) {
        return false;
    }
    skin_ = tone;
    fitHairs(catalog);
    return true;
}

MadeLook EditedSim::look(const OutfitCatalog& catalog) const {
    MadeLook look;
    look.data = wardrobeData(age_, gender_, catalog);
    defaultSkinOutfits(look.data, catalog);
    look.faceFamily = faceTemplate_;
    look.faceOverlays = faceOverlayKeys(catalog, faceOverlays_, catalogAge(age_), gender_, kHuman,
                                        age_ == kElder ? std::string(kGreyHair) : hairColour_);
    return look;
}

} // namespace ts2::scene
