#pragma once

#include "scene/age_data.hpp"
#include "scene/face_sliders.hpp"
#include "scene/jewelry.hpp"
#include "scene/outfit_catalog.hpp"
#include "scene/outfit_hair.hpp"
#include "scene/sim_heads.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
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
    // The Sim's own hair colour. An elder of one of the game's colours shows grey instead.
    const std::string& hairColour() const { return hairColour_; }

    // Setters from here on tell whether anything changed.
    const std::vector<std::string>& faceOverlays() const { return faceOverlays_; }
    // The age data's "eyecolor" overlay family.
    const std::string& eyeColour() const { return eyes_; }
    bool setFaceOverlays(std::vector<std::string> families);
    // `overlays` wear the eye colour in the old colour's place.
    bool setEyeColour(const std::string& family, std::vector<std::string> overlays);
    // The hair tone its eyebrows and facial hair show: grey for an elder.
    std::string faceHairTone() const;

    // Its names as typed. `last` is a student's own, and empty in a family.
    const std::string& firstName() const { return firstName_; }
    const std::string& lastName() const { return lastName_; }
    void setNames(std::string first, std::string last) {
        firstName_ = std::move(first);
        lastName_ = std::move(last);
    }

    // Slot n is the outfit category of bit n.
    const HairSlots& hairSlots() const { return hairs_[gender_ == 1 ? 0 : 1]; }
    bool setHairs(const std::string& tone, const HairSlots& slots, const OutfitCatalog& catalog);

    // An elder keeps its own hair colour when the head's is grey.
    bool useHead(const SimHead& head, const OutfitCatalog& catalog);
    // The Sim bin's pick: the head, the template's skin tone and its clothes in each category it has.
    bool useSim(const SimHead& head, const OutfitCatalog& catalog);
    const std::string& headName() const { return faceShapeName_; }

    // The face its sliders and presets start from: a head's face shape, else its face template.
    const std::shared_ptr<const faceshape::FaceShape>& startFace() const { return faceShape_; }
    const std::string& faceTemplate() const { return faceTemplate_; }
    // Its face changes in Create a Sim, in order. A new head or random face starts them again.
    const std::vector<FaceStep>& faceSteps() const { return faceSteps_; }
    void setEditedFace(std::vector<FaceStep> steps, std::shared_ptr<const faceshape::FaceShape> face);

    // Parts are 4 top, 8 body, 16 bottom.
    const std::vector<scenegraph::Link>& clothes(std::uint32_t category, std::uint32_t part) const;
    // A body takes the place of the category's top and bottom, and a top or bottom of its body. A top
    // or bottom with nothing for the other half also gets the first piece the clothing bins (`binned`)
    // offer for it.
    bool wearClothing(const scenegraph::Link& piece, std::uint32_t category, std::uint32_t part,
                      const std::vector<const CatalogPart*>& binned);

    // The jewelry of each outfit category at its age and gender.
    JewelryLists jewelry() const;
    // Puts `piece` on in place of the one of catalog bin `bin` in each of `outfits` (category bits), or
    // only takes that one off. A piece put on goes along to the other ages that have a version of it,
    // but one taken off stays on at an age it was worn at before, as in the original game.
    void wearJewelry(std::uint32_t outfits, std::uint32_t bin, const std::optional<scenegraph::Link>& piece, const OutfitCatalog& catalog);

    // The age data's fitness: 0 normal, 2 fat (1 fit is never made in Create a Sim).
    std::uint32_t fitness() const { return fitness_; }
    bool setFitness(std::uint32_t fitness);

    // Takes off what was deleted with a package of Downloads. `gone` is no longer in the catalog. The skin
    // becomes the game's medium one, the eyes light blue, and clothes the first piece offered of their kind.
    // A Sim whose hair is gone gets black hair. Other face overlays only come off. True when the Sim
    // wore any of it.
    bool dropParts(const std::vector<CatalogPart>& gone, const OutfitCatalog& catalog, const std::vector<const CatalogPart*>& binned);

    MadeLook look(const OutfitCatalog& catalog) const;

private:
    using Lists = std::map<std::uint32_t, std::vector<scenegraph::Link>>;

    AgeData wardrobeData(std::uint32_t age, std::uint32_t gender, const OutfitCatalog& catalog) const;
    void drawClothes(std::uint32_t parts, const OutfitCatalog& catalog, OutfitRandom& random);
    void fitHairs(const OutfitCatalog& catalog, const std::vector<std::size_t>& outfits);
    void fitHairs(const OutfitCatalog& catalog);
    void putOnJewelry(std::uint32_t category, std::uint32_t bin, const std::optional<scenegraph::Link>& piece, const OutfitCatalog& catalog);
    void fitJewelry(const OutfitCatalog& catalog);
    bool dropFace(const std::vector<CatalogPart>& gone, const OutfitCatalog& catalog);
    bool dropHairs(const std::vector<CatalogPart>& gone, const OutfitCatalog& catalog);
    bool dropClothes(const std::vector<CatalogPart>& gone, const std::vector<const CatalogPart*>& binned);

    std::string firstName_, lastName_;
    std::uint32_t age_ = 8, gender_ = 2;
    std::string skin_, hairColour_, eyes_;
    std::uint32_t fitness_ = 0;
    std::string faceTemplate_;                // a face template's family, empty for the plain face
    std::shared_ptr<const faceshape::FaceShape> faceShape_;  // wins over the face template
    std::string faceShapeName_;
    std::vector<FaceStep> faceSteps_;
    std::shared_ptr<const faceshape::FaceShape> editedFace_;
    std::uint64_t editedFaceId_ = 0;  // so each edited face is drawn as its own
    std::vector<std::string> faceOverlays_;   // families of its eyes, eyebrows, facial hair and so on
    std::vector<std::uint32_t> ages_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, Lists> wardrobes_;  // hairs, clothes and jewelry by age and gender
    std::array<HairSlots, 2> hairs_;          // female, then male
    // The pieces picked, by outfit category and bin. Female, then male.
    std::array<std::map<std::pair<std::uint32_t, std::uint32_t>, scenegraph::Link>, 2> pickedJewelry_;
};

// The hair colour a Sim of one of the game's colours shows at an age: grey for an elder, its own
// otherwise. A custom colour made for that age stays.
std::string shownHairColour(const OutfitCatalog& catalog, const std::string& tone, std::uint32_t age, std::uint32_t gender);

} // namespace ts2::scene
