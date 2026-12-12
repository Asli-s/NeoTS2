#pragma once

#include "scene/age_data.hpp"
#include "scene/outfit_catalog.hpp"
#include "scene/outfit_hair.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ts2::scene {

// A human Sim's look while it is made in Create a Sim, with clothes for every age and gender. Ages are
// age flags (1 toddler, 2 child, 4 teen, 8 adult, 0x10 elder, 0x40 young adult), genders 1 female, 2 male.
class EditedSim {
public:
    static constexpr std::uint32_t kSkin = 1, kHairColour = 2, kFace = 4, kHairs = 8, kClothes = 0x70, kEverything = ~0u;

    static EditedSim made(std::uint32_t age, std::uint32_t gender, std::vector<std::uint32_t> ages, const OutfitCatalog& catalog,
                          OutfitRandom& random);

    void randomize(std::uint32_t parts, const OutfitCatalog& catalog, OutfitRandom& random);

    bool setAge(std::uint32_t age, const OutfitCatalog& catalog);
    bool setGender(std::uint32_t gender, const OutfitCatalog& catalog);
    bool setSkin(const std::string& tone, const OutfitCatalog& catalog);

    std::uint32_t age() const { return age_; }
    std::uint32_t gender() const { return gender_; }
    const std::string& skin() const { return skin_; }
    const std::string& hairColour() const { return hairColour_; }

    // `last` is a student's own, and empty in a family.
    const std::string& firstName() const { return firstName_; }
    const std::string& lastName() const { return lastName_; }
    void setNames(std::string first, std::string last) {
        firstName_ = std::move(first);
        lastName_ = std::move(last);
    }

    MadeLook look(const OutfitCatalog& catalog) const;

private:
    using Lists = std::map<std::uint32_t, std::vector<scenegraph::Link>>;

    AgeData wardrobeData(std::uint32_t age, std::uint32_t gender, const OutfitCatalog& catalog) const;
    void drawClothes(std::uint32_t parts, const OutfitCatalog& catalog, OutfitRandom& random);
    void fitHairs(const OutfitCatalog& catalog, const std::vector<std::size_t>& outfits);
    void fitHairs(const OutfitCatalog& catalog);

    std::string firstName_, lastName_;
    std::uint32_t age_ = 8, gender_ = 2;
    std::string skin_, hairColour_, eyes_;
    std::string faceTemplate_;
    std::vector<std::string> faceOverlays_;
    std::vector<std::uint32_t> ages_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, Lists> wardrobes_;
    std::array<HairSlots, 2> hairs_;  // female, then male
};

// An elder shows grey hair unless the catalog offers its colour for elders.
std::string shownHairColour(const OutfitCatalog& catalog, const std::string& tone, std::uint32_t age, std::uint32_t gender);

} // namespace ts2::scene
