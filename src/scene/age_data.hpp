#pragma once

#include "formats/face_shape.hpp"
#include "formats/scenegraph.hpp"
#include "scene/outfit_catalog.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::scene {

// A Sim's age data (its AGED resource): its properties, and the part lists of its outfits, each
// keyed (category << 16) | part and holding part property set keys.
struct AgeData {
    std::map<std::string, std::string> properties;
    std::map<std::uint32_t, std::vector<scenegraph::Link>> lists;
    // The skeleton the file's resource list names, none for the age's own.
    std::optional<scenegraph::Link> skeleton;
};

// The age data in a character file: its property set and its resource list, which the lists point
// into. The standard lists are read ("listcntStd", or the older "listcnt").
AgeData readAgeData(const std::map<std::string, std::string>& file, const std::vector<scenegraph::Link>& references);

// The lists a Sim is dressed from: the game's working copy of its age data, made as the Sim loads. The
// copy drops an outfit's body list when the outfit also has a top or bottom list: the lists go in body
// first, and a top or bottom put in erases the body. Pascal's and Johnny Smith's shipped bath outfits
// list all three.
AgeData workingCopy(AgeData data);

// The model name of the skeleton a Sim or pet of this age and species stands on ("auskel"). `species`
// is its flag: 1 human, 2 large dog, 4 small dog, 8 cat.
std::string skeletonOf(std::uint32_t age, std::uint32_t species);

// A pet young enough for the puppy and kitten skeletons, poses and idles.
bool isYoungPet(std::uint32_t age);

// The part property sets in a character file (the Sim's own faces and parts), in the file's order.
std::vector<CatalogPart> characterParts(const std::filesystem::path& characterFile);
std::vector<CatalogPart> characterParts(std::span<const std::uint8_t> characterFile);

// The game's generator for an aging Sim's new clothes. It is seeded once a run, from the time
// since the run started, so its picks can't be repeated from a save.
class OutfitRandom {
public:
    explicit OutfitRandom(std::uint32_t seed) : state_(seed) {}
    // A draw from 0 to n - 1, nothing drawn for 0.
    std::uint32_t below(std::uint32_t n);

private:
    std::uint32_t state_;
};

// The age data a Sim gets on reaching `age` (age flag: 1 toddler, 2 child, 4 teen, 8 adult, 0x10 elder,
// 0x40 young adult), as the game makes it: the old data copied, faces of exactly the new age from the
// Sim's own parts (`ownParts`, its character file's part property sets), default skin outfits, each hair
// turned into the new age's of its family (elders go grey, and a baby gets one drawn from the catalog),
// clothes at random and PlantSim parts kept or swapped. A pet's outfits take each kind of part its file holds for the new age and keep the others.
// Nullopt for a pet with no part of the new age among them, or a teen becoming a young adult with no
// young adult face. The parts of an age a file lacks are made first (see sim/young_adult_file.hpp).
std::optional<AgeData> ageUp(const AgeData& old, std::uint32_t age, const std::vector<CatalogPart>& ownParts,
                             const OutfitCatalog& catalog, OutfitRandom& random);

// A Sim Make New Character makes from a template, before its look: its age flag, gender (1 female,
// 2 male) and skin (1 to 4 a tone of its own, anything else one drawn from the catalog).
struct NewCharacter {
    std::uint32_t age = 0, gender = 0;
    int skin = 0;
};

// A made Sim's look as the game draws it: its age data, the family of its face template (none for
// the plain face) and its face overlays (eyebrows, eyes...) in the order drawn. A head from the
// head bin gives a face shape, which wins over the face template.
struct MadeLook {
    AgeData data;
    std::string faceFamily;
    std::shared_ptr<const faceshape::FaceShape> faceShape;
    std::string faceShapeName;
    std::vector<scenegraph::Link> faceOverlays;
    // The age data's fitness 2.
    bool fat = false;
    // Set when an outfit brought its own face (lock bit 8). The Sim wears the face parts of this
    // group as they are, and no face is drawn or built for it.
    std::optional<std::uint32_t> outfitFaceGroup;
    std::vector<std::string> problems;
};

// The look Make New Character gives a human made from a template. The catalog is drawn from for clothes
// of flag 4, then for all but the skin among parts without flags 1 or 8 (hair colour, hair, eyebrows,
// eyes, facial hair 74 in 100 for males past childhood, glasses 9 in 100, a face template, clothes), then
// for the skin unless the Sim has its own tone. Last, `outfits` (the outfit object's age data) of exactly
// its age, gender and species go on what their "validparts" name, a uniform replacing the outfits it lists.
struct HairFamilies;
// `families` is the Sim builder's hairs found by family (see HairFamilies), which the look's hair
// spread reads and adds to.
MadeLook makeLook(const NewCharacter& who, const std::vector<AgeData>& outfits, const OutfitCatalog& catalog, OutfitRandom& random,
                  HairFamilies* families = nullptr);

// A `starting` draw takes only the catalog's starting parts (flag 4), any other only parts without
// flags 1 or 8.
struct LookDraw {
    bool skin = false, hairColour = false, hair = false, clothes = false;
    bool face = false;
    bool starting = false;
};
void redrawLook(MadeLook& look, const LookDraw& what, const OutfitCatalog& catalog, OutfitRandom& random);

// The one of an outfit object's age data (`outfits`, in the order listed) a Sim of `age` and
// `gender` flags wears, as Change Outfit picks it: among those whose age and gender are 0 or share
// a bit with the Sim's, one drawn by a generator seeded with the Sim's GUID when there are several.
// Null when none fits.
const AgeData* pickOutfit(const std::vector<AgeData>& outfits, std::uint32_t age, std::uint32_t gender, std::uint32_t simGuid);

// Puts on `data` what `outfit`'s "validparts" names, as the game copies an outfit into a Sim's age
// data: its tops, bottoms, bodies and faces replace the Sim's in each outfit it has them for. Gives
// what isn't put on yet.
std::vector<std::string> putOn(AgeData& data, const AgeData& outfit);
// The same with the outfit's hair: its hair colour, and its hairs in the outfits it has them for.
std::vector<std::string> putOn(AgeData& data, const AgeData& outfit, const OutfitCatalog& catalog);

// Puts a piece of clothing in an outfit's lists (keyed as AgeData::lists) for a human of these age
// and gender flags. `part` is 4 top, 8 body or 0x10 bottom. A body takes the place of the top and
// bottom, and a top or bottom that of the body. A top or bottom with nothing for the other half also
// gets the first piece offered for it (firstClothing, from the clothing bins' parts `binned`). False
// when nothing changed.
bool wearPiece(std::map<std::uint32_t, std::vector<scenegraph::Link>>& lists, const scenegraph::Link& piece, std::uint32_t category,
               std::uint32_t part, std::uint32_t age, std::uint32_t gender, const std::vector<const CatalogPart*>& binned);

// Picks the bare skin outfit (category 0x80) anew for the Sim's skin tone, as the game does after a
// skin change: per part, the catalog's first that matches the Sim's fitness, else the last of fitness
// 0, else the first. Pets keep theirs.
void defaultSkinOutfits(AgeData& data, const OutfitCatalog& catalog);

struct HairFamilies;

using FilesFound = std::function<bool(const std::vector<scenegraph::Link>&)>;

// Checks a neighbor's outfits before a script makes its Sim: a list with a piece that the catalog lacks,
// that doesn't fit or whose files are missing gets a piece drawn at random, whose own files aren't checked.
// This is how a townie first gets an outerwear outfit. The maternity outfit takes the body of `maternity`
// (see pickOutfit) when there is one.
void checkNeighborOutfits(AgeData& data, const OutfitCatalog& catalog, OutfitRandom& random, const AgeData* maternity,
                          HairFamilies* families = nullptr, const FilesFound& filesFound = {});

// Plan Outfit's rack for a Sim of age data `sim` planning outfit category `category`: the pieces of
// its household's wardrobe (`wardrobe`, in key order) it may wear, in that order. A piece fits when
// its age, gender and species share a bit with the Sim's, its category is 0 or shares a bit with
// `category`, and its skin and hair tones are none or the Sim's. Hidden pieces are offered too. A
// piece with a top goes in the tops, else one with a bottom in the bottoms, else a body in the bodies.
struct OutfitRack {
    std::vector<scenegraph::Link> tops, bottoms, bodies;
};
OutfitRack outfitRack(const OutfitCatalog& catalog, const std::vector<scenegraph::Link>& wardrobe, const AgeData& sim, std::uint32_t category);

// How many outfits a household's wardrobe (`wardrobe`) makes for humans of `age`, `gender` and
// outfit category `category` (flags, all bits for any), as Get Outfits Information counts them for
// a dresser's Plan Outfit: its tops times its bottoms, plus its bodies. A piece counts when its age,
// gender and species share a bit with those asked, and its category is 0 or shares one. Its skin and
// hair tones aren't looked at.
std::uint32_t wardrobeOutfitCount(const OutfitCatalog& catalog, const std::vector<scenegraph::Link>& wardrobe, std::uint32_t age,
                                  std::uint32_t gender, std::uint32_t category);

// Whether each top and bottom of `cart` can be worn in `category` with a piece of the wardrobe or the
// cart, by a human of at least one age and gender both are for. Whole outfits always can.
// BUGFIX: the game wants a new outfit for every age the cart is for, so it also warns about an adult's
// top and bottom that go together when only one of them fits young adults too.
bool cartMakesOutfits(const OutfitCatalog& catalog, const std::vector<scenegraph::Link>& wardrobe,
                      const std::vector<scenegraph::Link>& cart, std::uint32_t category);

// The outfit a Sim wears in `category`, by part: its hair, face, top, body, bottom and glasses lists
// (parts 1, 2, 4, 8, 0x10 and 0x20). Plan Outfit starts from it.
std::map<std::uint32_t, std::vector<scenegraph::Link>> wornOutfit(const AgeData& sim, std::uint32_t category);

// The outfit Plan Outfit shows and OK gives the Sim once something was picked: the one it wears in
// `category` with the picked top and bottom, or else body, in place of its clothes.
struct OutfitPick {
    std::optional<scenegraph::Link> top, bottom, body;
};
std::map<std::uint32_t, std::vector<scenegraph::Link>> plannedOutfit(const AgeData& sim, std::uint32_t category, const OutfitPick& pick);

// Plan Outfit's OK: the Sim's six lists of `category` become `planned` (by part, as plannedOutfit
// gives them). False with nothing changed when every list the Sim has there is still in the plan,
// as the game then treats OK as Cancel.
bool wearPlannedOutfit(AgeData& sim, std::uint32_t category, const std::map<std::uint32_t, std::vector<scenegraph::Link>>& planned);

// Puts clothes bought in a shop on a Sim, each in outfit category `category` in place of the piece it
// wears there. A body takes the place of the top and bottom, and a top or bottom that of the body.
// Pieces the catalog lacks, or of several parts, are left out. False when nothing changed.
bool wearBoughtClothes(std::map<std::uint32_t, std::vector<scenegraph::Link>>& lists, std::uint32_t category,
                       const std::vector<scenegraph::Link>& pieces, const OutfitCatalog& catalog);

} // namespace ts2::scene
