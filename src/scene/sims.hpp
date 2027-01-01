#pragma once

#include "formats/anim.hpp"
#include "formats/scenegraph.hpp"
#include "scene/age_data.hpp"
#include "scene/assets.hpp"
#include "scene/builder.hpp"
#include "scene/jewelry.hpp"
#include "scene/outfit_catalog.hpp"
#include "scene/overlay_fit.hpp"
#include "scene/rig.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::scene {

// A Sim's age in its age data (AGED "age").
constexpr std::uint32_t kToddlerAge = 0x01, kChildAge = 0x02, kTeenAge = 0x04, kAdultAge = 0x08, kElderAge = 0x10,
                        kBabyAge = 0x20, kYoungAdultAge = 0x40;

// A Sim's species in its age data (AGED "species"), a flag. Person data 0xBA counts them 0 to 3 instead.
constexpr std::uint32_t kHumanSpecies = 0x01, kDogSpecies = 0x02, kSmallDogSpecies = 0x04, kCatSpecies = 0x08;

// The kinds of part a Sim wears (a property set's "parts").
constexpr std::uint32_t kHairPart = 1, kFacePart = 2, kTopPart = 4, kBodyPart = 8, kBottomPart = 16;

// One part a Sim wears (hair, face, body...): a model and the materials replacing its groups' own.
struct SimPart {
    std::uint32_t part = 0;  // one of the kinds above
    std::string model;       // resource node name, without "_cres"
    // Where the part's reference list says the model is. Custom meshes are rarely where their name
    // alone would lead. Empty when no file is in use, and the model is then found by its name.
    std::optional<scenegraph::Link> modelKey;
    std::vector<scenegraph::MaterialOverride> overrides;
    std::shared_ptr<const MeshEdit> meshEdit;  // a change to its mesh first, or none
    std::vector<JointAdjust> jointAdjusts;     // the rest places its model gives the Sim's joints
    std::vector<HairJoint> hairJoints;
    std::vector<TargetMorphs> targetMorphs;
    std::uint32_t shoe = 0;  // the shoes on it (1 bare feet, 2 leather, 3 heels...), 0 for none
};

// What a Sim wears, from its character file: the parts its age data (AGED) lists for the outfit
// category it has active (1 everyday, 8 formal, 16 pajamas...), each through its part property set
// (GZPS) and that set's reference list. With no hair listed (a baby), its skin outfit's bald head.
// Leaves the character file in use in `assets`.
struct SimLook {
    std::uint32_t category = 0;
    std::uint32_t age = 0;     // one of the age flags below
    std::uint32_t gender = 0;  // 1 female, 2 male
    std::uint32_t species = 1; // 1 human (also when the age data says 0)
    std::string skinTone;     // e.g. "00000004-0000-0000-0000-000000000000"
    // The materials of its bald head, bare top and bottom, and a toddler's bare body (its skin
    // outfit), e.g. "emtopnaked_nude_s5", "pubodynaked_nude_s1".
    std::string skinHair, skinTop, skinBottom, skinBody;
    // Textures drawn over the face's own, bottom first (a newborn's eyes and eyebrows).
    std::vector<std::string> faceOverlays;
    // A PlantSim's plant skin (outfit category 0x800), laid over the skin above: its head, and its
    // body under any top, bottom or full outfit. Empty for other Sims.
    std::string plantHead, plantBody;
    // The materials of each skin part's first set by subset name (top, bottom, body, hair), and of
    // each set in a PlantSim's plant body list. The skin under a clothing group is picked from these
    // (see clothesComposites).
    std::map<std::uint32_t, std::vector<scenegraph::MaterialOverride>> skinSets;
    std::vector<std::vector<scenegraph::MaterialOverride>> plantBodySets;
    std::string skeleton;      // its skeleton's model (e.g. "auskel"), without "_cres"
    float stretch = 1;         // its skeleton's bones are this much longer (teens 0.94: the adult skeleton, smaller)
    bool fat = false;
    std::vector<SimPart> parts;
    std::vector<std::string> problems;
};
// `category` (a flag) picks the outfit, by default the one the file has active.
SimLook simLook(Assets& assets, const std::filesystem::path& characterFile, std::optional<std::uint32_t> category = std::nullopt);
// A character file's age data, nullopt when it has none. The file becomes the one in use.
std::optional<AgeData> characterAgeData(Assets& assets, const std::filesystem::path& characterFile);
// The age data of an NPC without a character file, such as the Grim Reaper, which its object's
// group in the object packages holds. That group becomes the character in use. Nullopt without it.
std::optional<AgeData> characterGroupAgeData(Assets& assets, std::uint32_t group);
// The same from age data held apart from the file, such as an aged Sim's. The Sim's character file
// must be the one in use, for its own parts.
SimLook simLook(Assets& assets, const AgeData& data, std::optional<std::uint32_t> category = std::nullopt);

// A newborn before it has a character file: its gender (1 female, 2 male), the dominant values of
// its skin, hair and eye genes, the draw that picks its eyebrows and the change that blends its
// face from its parents' (none for the plain baby face).
struct Newborn {
    std::uint32_t gender = 0;
    std::string skinTone, hairTone, eyeColour;
    std::uint32_t browDraw = 0;
    std::shared_ptr<const MeshEdit> face;
};

// The outfit catalog's entries made for babies: part property sets and texture overlays, each with
// its key, in the order the catalog is read, and all its hair tones. Reading them takes a while and can
// run on any thread. Setting `stop` ends it early.
struct BabyCatalog {
    std::vector<std::pair<scenegraph::Link, std::map<std::string, std::string>>> parts, overlays;
    std::vector<CatalogPart> hairTones;
};
BabyCatalog readBabyCatalog(const std::vector<std::filesystem::path>& skinPackages, const std::atomic<bool>* stop = nullptr);

// The catalog parts a newborn wears: its skin outfit's by part (kFacePart, kHairPart, kBodyPart), and its
// everyday body (the diaper). A part the catalog has none of is missing.
struct NewbornOutfit {
    std::map<std::uint32_t, scenegraph::Link> skin;
    std::optional<scenegraph::Link> body;
};
NewbornOutfit newbornOutfit(const BabyCatalog& catalog, const Newborn& baby);

// The dominant colour when an adult can have it as it is, else the recessive one when that can be had, else
// what stands for the dominant one.
std::string newbornHairTone(const BabyCatalog& catalog, const std::string& dominant, const std::string& recessive, std::uint32_t gender,
                            std::uint32_t seed);

// What a newborn wears, picked from the outfit catalog as the game picks it for a baby: the skin
// outfit's bald head, face and bare body of its tone, and the one baby body worn every day (the
// diaper). On the face, its eye colour and then eyebrows of its hair tone, one of the baby
// eyebrows drawn by `browDraw`.
SimLook newbornLook(Assets& assets, const BabyCatalog& catalog, const Newborn& baby);

// The family of the baby eyebrows `browDraw` picks for the newborn (newbornLook draws them). Its
// face materials at every age take that family's eyebrows. Empty when the catalog has none.
std::string newbornBrowFamily(const BabyCatalog& catalog, const Newborn& baby);

// What a Sim made by Make New Character wears in outfit category `category`, from its made look
// (see makeLook): its age data's parts, its own face in every outfit (the bare skin outfit's face
// changed into its face template's), its eyebrows, eyes and facial hair drawn on the face, and its
// mesh beard and glasses fitted to its face as its character file has them.
SimLook madeSimLook(Assets& assets, const OutfitCatalog& catalog, const MadeLook& made, std::uint32_t category);

// The Sim Create-A-Sim and the mirror draw a hair's picture on, the same for every Sim of the age
// (a flag below) and gender (1 female, 2 male): its bare skin outfit of medium skin at the default
// fitness, wearing only the hair set `hair`, with a teen's stretch for teens.
SimLook hairPictureLook(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, const scenegraph::Link& hair);
// The same Sim bald, as a face overlay's picture shows it.
SimLook facePictureLook(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender);
SimLook presetPictureLook(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, const std::string& family);
// The Sim Plan Outfit draws a clothing piece's picture on: the game's Create-A-Sim mannequin (the bare
// skin outfit of its own skin tone) of the age and gender, wearing the piece `piece` in place of its
// top, bottom and body as the piece covers them.
SimLook clothingPictureLook(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, const scenegraph::Link& piece);
// The Sim the shop windows try clothes and jewelry on: the same mannequin wearing all of `pieces`, and `hair` when given.
SimLook shopViewLook(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender,
                     const std::vector<scenegraph::Link>& pieces, const std::optional<scenegraph::Link>& hair);

// Whether the game takes a worn list as it stands. A deleted custom outfit fails this. Uses the character file in use.
bool listFound(Assets& assets, const std::vector<scenegraph::Link>& list);

// Whether a Sim wears only the last entry of an outfit's list of this part (kHairPart...). A Sim
// wears one hair, top, bottom and body each, so the game takes the last of those (a PlantSim's
// everyday hair list holds its old hair, then the leaf crown). Faces and accessories keep every entry,
// and so does a pet's body, whose list also holds its fur.
bool wearsLastEntryOnly(std::uint32_t part, std::uint32_t species);

// Whether `skinTone` is the alien skin, the fifth of the game's own skin colours (its "_s5" skins).
bool alienSkin(const std::string& skinTone);

// The material whose texture is the Sim's bare skin under its clothes, as the game picks it: its
// skin outfit's body (toddlers) or else top under a body outfit, its bottom under a top and bottom.
// Empty when it has none.
std::string skinUnderClothes(const SimLook& look, bool separates = false);

// The materials a Sim's tops, bottoms and bodies are drawn with over its skin, as the game builds
// them, keyed by (index in `look.parts`, index in that part's overrides). The groups are taken by
// subset name, a bottom's as the top's. Each name with a SimSkin material gets one composite that
// all its groups use: the skin set's material for that name, then the plant body's, then the name's
// own SimSkin materials in order. A layer without a base texture, or whose textures are missing, is
// left out, so a clothing group with no texture shows the skin. A top and a bottom lie over the
// bottom's skin, a body over its own or else the top's. A name the skin set has no material for
// takes the default skin set's (see defaultSkinSet), asked for only then: from `defaultSkin` when
// given, otherwise from the assets' catalog. Groups left out keep their material.
std::map<std::pair<std::size_t, std::size_t>, std::string> clothesComposites(
    SceneBuilder& builder, Assets& assets, const SimLook& look,
    const std::function<std::vector<scenegraph::MaterialOverride>()>& defaultSkin = {});

// The part the game falls back to for a clothing group its Sim's skin set has no material for: the
// first skin part the catalog lists in skin tone 2 (medium) for the Sim's age (a young adult's asked
// as an adult's), gender and species, among full bodies, then bottoms, then tops. Null when there
// is none. For the head under a hair, `parts` is kHairPart alone.
const CatalogPart* defaultSkinPart(const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, std::uint32_t species,
                                   std::initializer_list<std::uint32_t> parts = {kBodyPart, kBottomPart, kTopPart});
// That part's materials by subset name. Empty when there is none or it can't be read.
std::vector<scenegraph::MaterialOverride> defaultSkinSet(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age,
                                                         std::uint32_t gender, std::uint32_t species,
                                                         std::initializer_list<std::uint32_t> parts = {kBodyPart, kBottomPart, kTopPart});

// The material for a hair's scalp (its "hair" subset) drawn over the Sim's bald head and plant head,
// named as the game names the composite ("_amhairbald_skin_s5_amhairpompodore_grey"). A layer with
// no texture is left out as in clothesComposites. `material` when it isn't SimSkin or no layer has a texture.
// A Sim without a bald head of its own, such as one whose custom skin was removed, takes the medium
// skin's: from `defaultHead` when given, otherwise from the assets' catalog.
std::string hairOverScalp(SceneBuilder& builder, Assets& assets, const SimLook& look, const std::string& material,
                          const std::function<std::vector<scenegraph::MaterialOverride>()>& defaultHead = {});

// An empty tone takes any.
struct FaceTones {
    std::string skin, hair;
};

// The textures a face draws over its skin for overlay `families` (its eyes, eyebrows, makeup and
// facial hair, as the face lists them), bottom first, as the game builds a face: each family's first
// texture overlay of the Sim's age, gender, species and tones in the catalog, one per bin (a later
// family of the same bin takes its place), ordered by layer with the list's order kept for equal
// layers. Mesh overlays (glasses, mesh beards) draw no texture here.
std::vector<std::string> faceOverlayTextures(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender,
                                             std::uint32_t species, const std::vector<std::string>& families, const FaceTones& tones);

// A face overlay's texture and the name of its material (without "_txmt"), which a face material's
// composite name is made of.
struct FaceOverlayLayer {
    std::string texture, material;
};
// The overlays faceOverlayTextures draws, in the same order, with their materials' names.
std::vector<FaceOverlayLayer> faceOverlayLayers(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender,
                                                std::uint32_t species, const std::vector<std::string>& families, const FaceTones& tones);

// A family with none for the Sim, such as a beard on a child, is left out.
std::vector<scenegraph::Link> faceOverlayKeys(const OutfitCatalog& catalog, const std::vector<std::string>& families, std::uint32_t age,
                                              std::uint32_t gender, std::uint32_t species, const FaceTones& tones);

// A face's mesh overlay (glasses, a mesh beard) fitted to a Sim's own face: its catalog part, the
// pieces it's drawn from and its fitted positions (three floats per vertex).
struct FittedFaceOverlay {
    CatalogPart part;
    MeshOverlayCatalog pieces;
    std::vector<float> positions;
};

// Catalog mesh overlay `key` fitted to `face`, a Sim's face positions vertex for vertex with the
// catalog base face of its age, gender and skin tone (see fitMeshOverlay). The part is left empty.
// None, with `problem` set, when a piece isn't in the catalog or the sizes don't fit.
std::optional<FittedFaceOverlay> fitToFace(Assets& assets, const scenegraph::Link& key, std::uint32_t age, std::uint32_t gender,
                                           const std::string& skinTone, std::span<const float> face, std::string& problem);

// Fitted to the face the age data's everyday face list starts with. Uses the character file in use. None,
// with `problem` set, when one can't be fitted.
std::optional<std::vector<FittedFaceOverlay>> fittedFaceOverlays(Assets& assets, const OutfitCatalog& catalog, const AgeData& data,
                                                                 const std::vector<std::string>& families, const std::string& hairTone,
                                                                 std::string& problem);

// The look's mesh overlays replaced by those among `families`: the face parts after its first (the
// overlays its character file holds fitted) go, and each its outfit keeps on is fitted to its face
// and put on, as the save writes them. `jewelry` goes on after them, each in its own outfits. Uses
// the character file in use. After wearFaceShape its `shape` is the face they are fitted to.
void wearMeshOverlays(Assets& assets, const OutfitCatalog& catalog, SimLook& look, const std::vector<std::string>& families,
                      const FaceTones& tones, const std::vector<WornJewelry>& jewelry = {}, const faceshape::FaceShape* shape = nullptr);

// The mesh overlays (glasses, mesh beards, jewelry) among `families` for a Sim of that age, gender and species.
std::vector<const CatalogPart*> meshOverlayParts(const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, std::uint32_t species,
                                                 const std::vector<std::string>& families, const FaceTones& tones);

// Gives the look a face of another shape, as plastic surgery does: the catalog's bare face of its age,
// gender and skin tone, moved to `shape`. `name` tells one shape from another. The overlays go on after.
// False, with the look unchanged, when it has no face or the shape none of its age.
bool wearFaceShape(Assets& assets, SimLook& look, const faceshape::FaceShape& shape, const std::string& name);

// The name the game files a face overlay's Create-A-Sim picture under, whose CRC (hash::crc32) is the
// picture's instance: "<age><gender>_<family>_<hair tone>", such as "adultmale_<GUID>_<GUID>". The
// hair tone is that of the family's overlay picked for `hairTone` (zero for overlays of no tone).
// A pet's name has its species after the gender, such as "adultfemalesmalldog". `species` is a flag.
// Empty when the catalog has no such overlay.
std::string overlayPictureName(const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, const std::string& family,
                               const std::string& hairTone, std::uint32_t species = 1);

// The name a clothing piece's picture has in the game's picture cache for a Sim of `age` and `gender`:
// the age and gender words, then the piece's group, type and instance as signed decimals, then its
// hair tone when it has one. Empty for an age or gender with no word.
std::string clothingPictureName(std::uint32_t age, std::uint32_t gender, const CatalogPart& piece);

// The material for a face with the look's face overlays drawn over it (a newborn's eyes and
// eyebrows). `material` when there are none.
std::string faceWithOverlays(SceneBuilder& builder, const SimLook& look, const std::string& material);

// The bone (lowercase) a Sim's slot `slot` sits at: the Sim's SLOT resource names it through the
// Sim's "Model - Bones" string table, both in its character file. A file with no trees and no such
// table reads the template person's, as the game does. Empty when unknown.
std::string simSlotBone(Assets& assets, const std::filesystem::path& characterFile, std::size_t slot);
// All of them, by slot, read at once. With `targeting`, the bones of its targeting slots instead.
std::vector<std::string> simSlotBones(Assets& assets, const std::filesystem::path& characterFile, bool targeting = false);
// The same for an NPC without a character file, such as the Grim Reaper: the object type `guid`'s
// own SLOT and string table in the object packages. Empty when unknown.
std::vector<std::string> npcSlotBones(Assets& assets, std::uint32_t guid, bool targeting = false);

// The animation a Sim of this age and species (SimLook::age, SimLook::species) stands idle with, as
// the game's idle code names it for each age (adults' when its age has none). A pet's comes from its
// species' idle controller. Empty when unknown.
std::string standingIdle(Assets& assets, std::uint32_t age, std::uint32_t species = kHumanSpecies);

// A pet's animation prefix: d- large dog, l- small dog, f- cat, w- puppy, k- kitten. Empty for a human.
std::string petPrefix(std::uint32_t age, std::uint32_t species);

// The pose the game keeps under everything a Sim of this age plays (<age>-pose-neutral-stand, a
// toddler's p-sitPose-slotRigged, adults' when its age has none). A pet's is the same with its
// species' prefix (d- large dog, l- small dog, f- cat, w- puppy, k- kitten). Empty when unknown.
std::string standingPose(Assets& assets, std::uint32_t age, std::uint32_t species = kHumanSpecies);

// An animation by name (without "_anim"). Nullopt when missing or unreadable.
[[nodiscard]] std::optional<anim::Animation> loadAnimation(Assets& assets, const std::string& name);

// A skeleton's joints with an animation applied at `ms`: each joint the animation has a rotation
// (Euler degrees, x then y then z) or translation for takes those instead of its own. The others
// keep the skeleton's. Without an animation, the bind pose.
Pose posedSkeleton(Assets& assets, const std::string& skeleton, const anim::Animation* animation, float ms);

} // namespace ts2::scene
