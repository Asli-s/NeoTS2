#pragma once

#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "sim/character_models.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace ts2::sim {

// What a newborn's character file records of its look: its gender (1 female, 2 male), the
// dominant values of its skin, hair and eye genes, and the four catalog parts it wears as a baby
// (its everyday body, and its skin outfit's bald head, bare body and face, all of its skin tone).
struct BabyLook {
    std::uint32_t gender = 0;
    std::string skinTone, hairTone, eyeColour;
    std::optional<dbpf::ResourceKey> everydayBody, skinHair, skinBody, skinFace;
};

// Adds a newborn's look records to its character file as the game writes them: its age data
// (AGED), and for each of its seven ages a skin part (GZPS) of its own face, with the list of
// resources it uses (3IDR). The age data's list holds its baby face's model, its skeleton, its baby
// face part and the four catalog parts. Every outfit category takes its own face, the everyday
// outfit also the everyday body, and the skin outfit the catalog's bald head, face and body. The
// elder's part has grey hair, as every elder does. The models, meshes and materials these name are
// not written yet. Without a bald head the baby has no face of its own, and every outfit category
// wears the catalog's face in the head's place.
void addBabyLookRecords(dbpf::PackageImage& package, const BabyLook& look);

// What a made Sim's character file records of its look, for its one age: the age flag (1 toddler,
// 2 child, 4 teen, 8 adult, 0x10 elder, 0x40 young adult) and number in its face model's name
// (newFaceModelKey), gender (1 female, 2 male), stretch, tones as GUIDs, the skeleton model it
// stands on, and its outfit lists (category << 16 | part) of catalog parts. Every face list wears
// the Sim's own face, whatever it names.
struct MadeAgeLook {
    std::uint32_t ageFlag = 0, gender = 0;
    int ageNumber = 0;
    float stretch = 1.0f;
    std::string skinTone, hairTone, eyeColour;
    dbpf::ResourceKey skeleton;
    std::map<std::uint32_t, std::vector<dbpf::ResourceKey>> lists;
    // The outfit categories of each mesh overlay (a mesh beard, glasses) the face wears, in the order worn.
    std::vector<std::uint32_t> overlayCategories;
    // The ages ahead whose faces the file keeps too, youngest first.
    struct LaterAge {
        std::uint32_t ageFlag = 0;
        int ageNumber = 0;
        std::vector<std::uint32_t> overlayCategories;
    };
    std::vector<LaterAge> laterAges;
};

// Adds a made Sim's look records to its character file as Make New Character writes them: its age
// data (AGED), the list of resources the age data points into (3IDR) and the skin part (GZPS) of
// its own face. The list holds its face model, an empty key, its skeleton, then each part in the
// order the outfit lists first name it, walked in ascending key order. Lists with no parts are left
// out, as the game's files hold none. Every outfit category but the skin, 0x400 and 0x800 wears the
// own face and its mesh overlays, and categories 0x02 and 0x04 are left out. Each mesh overlay gets a
// skin part of its own (instance 2 on). Each later age then gets parts of its own, numbered on. A
// record takes the place of the template's of the same number: the headmaster's template has a part 1.
void addMadeLookRecords(dbpf::PackageImage& package, const MadeAgeLook& look);

// Adds the parts (GZPS) and resource lists of the look's own faces and their mesh overlays, as
// addMadeLookRecords numbers them, but for the first part's list, which the age data shares.
void addFacePartRecords(dbpf::PackageImage& package, const MadeAgeLook& look);

// Puts the age data and its resource list over the template's copies, for a made Sim that wears the
// face parts its outfit brought. `references` is the template's list for its age data, extended as needed.
void putOutfitFaceLookRecords(dbpf::PackageImage& package, const MadeAgeLook& look, std::vector<dbpf::ResourceKey> references);

// Adds a Sim's face shape record (LxNR, as faceshape::write makes it) to its character file: instance 1
// is the face it was born with, 2 the one plastic surgery gave it. One already there is replaced.
void addFaceShapeRecord(dbpf::PackageImage& package, std::span<const std::uint8_t> record, std::uint32_t instance = 1);

// The model (CRES) of a new Sim's face at age number `age` (0 toddler to 5 baby, 7 young adult),
// "age<number>_0_cres" in the character file's own group, or of its mesh overlay `part` (from 1).
dbpf::ResourceKey newFaceModelKey(int age, int part = 0);

// A Sim's look as its age data keeps it: its text and number properties by name (as read, such as
// "haircolor"), and its outfit lists, keyed (outfit category << 16) | part, of part keys.
struct OutfitLook {
    std::map<std::string, std::string> properties;
    std::map<std::uint32_t, std::vector<dbpf::ResourceKey>> lists;
    // The skeleton it stands on, none for the file's own. A Sim that aged can need another.
    std::optional<dbpf::ResourceKey> skeleton;
    // Set when only scripts or aging changed the look, which the game's household save writes onto the
    // old resource list. Otherwise (the appearance editor) the list is made anew.
    bool keepsResourceList = false;
};

// A character file with its age data (AGED) and that data's resource list (3IDR) rewritten for
// `look`, as the game's save writes them. Every other record stays as it was. The age data, read
// from its binary or text form, is written in binary with the game's fields in the game's order:
// product, age, gender, species, allowedparts, stretch, the three tones, skeletonkeyidx, fitness,
// validparts, activecat, creatorid and the lists. A pet's keeps the file's fields (petAgeData). A
// missing product is 0 and missing allowedparts
// 0x3F, as the game fills them. An older file's skeltype, skelgroup and skelinst become its
// skeleton's key. Each part and the skeleton take their place in the resource list, added at its
// end when it lacks them. With keepsResourceList the old list is kept whole. Otherwise it keeps only
// the entries before the first one an outfit list uses (its model and skeleton). The portrait of the age the file
// held and its shadow are left out, for the game to draw anew. Throws std::runtime_error when the
// file has no age data, it can't be read or it lacks a field the game needs.
std::vector<std::uint8_t> rewriteOutfitLook(std::span<const std::uint8_t> characterFile, const OutfitLook& look);

// A character file with the portrait for life stage flag `age` (image `age`) and its shadow (image
// `age` << 8) put in over any it held. Throws std::runtime_error when the file can't be read.
std::vector<std::uint8_t> withPortrait(std::span<const std::uint8_t> characterFile, std::uint32_t age,
                                       std::span<const std::uint8_t> portrait, std::span<const std::uint8_t> shadow);

// A character file with the Sim's face built anew for `face`, as the game's save writes it after a
// makeup change. Every part property set, model, shape, geometry node, material, texture, resource
// list and portrait goes, except the age data, the face part of the Sim's age (made the first part) and
// what it leads to. Meshes stay. The face's material gets a new name (faceMaterialName, counted on
// from `counter` past `takenMaterials`, keys as instance high << 32 | instance) and is rewritten
// (rewriteFaceMaterial), and its shape draws it. The face's mesh overlays are written as the parts
// after it, so the age data's face lists must name them. Throws std::runtime_error when the file
// can't be read, holds records whose rebuild is not known yet, or it has no face of that age.
std::vector<std::uint8_t> rebuildFace(std::span<const std::uint8_t> characterFile, const FaceOverlays& face, std::uint32_t counter,
                                      const std::set<std::uint64_t>& takenMaterials);

// Leaves of a character file what a face build keeps (see rebuildFace): its age data with that data's
// resource list, whose first two entries become the face model `model` and an empty key. Returns
// whether the parts it held cover the Sim's age and every age ahead, which are then all built anew.
// Throws std::runtime_error when the age data or its list is missing.
bool clearFaceRecords(dbpf::PackageImage& package, std::span<const std::uint8_t> characterFile, const dbpf::ResourceKey& model);

std::set<std::uint64_t> characterMaterials(const std::filesystem::path& folder);
std::set<std::uint64_t> packageMaterials(const dbpf::Package& package);

} // namespace ts2::sim
