#pragma once

#include "formats/dbpf_writer.hpp"
#include "formats/face_shape.hpp"
#include "formats/scenegraph.hpp"
#include "sim/character_file.hpp"
#include "sim/character_look.hpp"
#include "scene/age_data.hpp"
#include "sim/genetics.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace ts2::scene {
class Assets;
}

namespace ts2::sim {

// What a newborn's look in its character file is made from, beyond its template and names.
struct NewbornLookParts {
    BabyLook look;
    // Without both parents and picks it has the plain base face.
    std::optional<faceshape::FaceShape> parentA, parentB;
    FacePicks picks;
    bool faceBlendLimits = true;
    // The family of the baby eyebrows the birth drew (scene::newbornBrowFamily).
    std::string browFamily;
    // The hair tone of its eyebrows, empty for its own.
    std::string faceHairTone;
    // The number the file's scenegraph names carry ("#0x<group>!"). The game gives the open file
    // 0x6F000000 and a count, and reads names without it, so any such number loads.
    std::uint32_t group = 0x6F000000;
    // The first face material's name counter. The game counts it with time and counts on past a
    // name another loaded file has, one more for each age's material in turn.
    std::uint32_t materialCounter = 0;
    // The keys (instance high << 32 | instance) of the materials other character files have, whose
    // names the counter skips.
    std::set<std::uint64_t> takenMaterials;
};

// A newborn's whole character file as the game writes it at a birth: the template copy
// (newCharacterPackage), its look records (addBabyLookRecords), its face shape blended from its
// parents, and for each of its seven ages (baby, toddler, child, teen, young adult, adult, elder) its
// face's two geometry nodes and meshes (near and far away), shape, model and material. The
// portraits are left out, as the game draws a Sim's missing portraits itself and saves them with
// its file. Without a bald head for its skin it has no face as a baby. Resources go in the order they are
// made, as the game reads them by key.
//
// Throws std::runtime_error when the catalog lacks a base face, skeleton or material the newborn
// needs, or a parent's face doesn't fit its base face.
dbpf::PackageImage newbornCharacterPackage(scene::Assets& assets, std::span<const TemplateResource> templ, const NewCharacter& character,
                                           std::span<const std::uint8_t> installedPacks, const NewbornLookParts& parts);

// What a made Sim's look in its character file is made from: its look as Make New Character drew
// it (scene::MadeLook), and the file's names as for a newborn.
struct MadeLookParts {
    // Its age data: "age", "gender", "stretch" and the tones, and its outfit lists.
    scene::AgeData data;
    // Its face template's family as the catalog keeps it (none for the plain face), and the GUID
    // of its eyebrow overlay's family.
    std::string faceFamily, browFamily;
    // A head bin template's face shape, written in place of the one the face template makes.
    std::shared_ptr<const faceshape::FaceShape> faceShape;
    // The hair tone of its eyebrows and facial hair, empty for its hair colour. An elder's is always grey.
    std::string faceHairTone;
    // Its facial hair and makeup families' GUIDs.
    std::vector<std::string> facialHairFamilies;
    // Its mesh overlays (a mesh beard, glasses, jewelry), after the facial hair: each catalog part, its
    // family's GUID and its outfit categories, which for jewelry are the outfits it is worn in.
    struct MeshOverlay {
        scenegraph::Link part;
        std::string family;
        std::uint32_t category = 0;
    };
    std::vector<MeshOverlay> meshOverlays;
    // Every overlay after the eyebrows and eyes in the order it wears them, mesh ones mixed in.
    std::vector<std::string> overlayOrder;
    std::uint32_t group = 0x6F000000;
    std::uint32_t materialCounter = 0;
    std::set<std::uint64_t> takenMaterials;
    // Create a Sim also writes the faces of the ages ahead, Make New Character only the Sim's own.
    bool laterAges = false;
    // Make New Character lists the eyebrows before the eyes. Create a Sim's files have either order.
    bool browFirst = true;
    // Set when the Sim wears the face parts an outfit brought, in this group.
    std::optional<std::uint32_t> outfitFaceGroup;
};

// An overlay a made Sim's face wears: its catalog part (none when the catalog lacks it) and its family's GUID.
struct WornOverlay {
    const scene::CatalogPart* part = nullptr;
    std::string family;
};

// Fills the eyebrows, facial hair, makeup and mesh overlays of `parts` from a face's overlays in any
// order. A face from Create a Sim's bin or from Make a Child can list its eyes before its eyebrows, and a
// face can have no eyebrows. The eyes are left out, as the age data names them. Throws
// std::runtime_error for an overlay of another kind.
void sortFaceOverlays(std::span<const WornOverlay> worn, MadeLookParts& parts);

// Age flags from `ageFlag` on, youngest first. Empty for a baby or an unknown flag.
std::vector<std::uint32_t> agesFrom(std::uint32_t ageFlag);

// A made Sim's whole character file as Make New Character writes it: the template copy, its look
// records (addMadeLookRecords), its face shape, and for its own age its face's geometry nodes,
// meshes, shape, model and material. The material lists its eyebrows and eyes in `browFirst`'s
// order, then facial hair and mesh overlays. Each mesh overlay is fitted to the face
// (scene::fitMeshOverlay) and written as a part of its own: node, mesh, a material per subset
// named on from the face's, shape and model. With `laterAges` each age ahead follows the same way,
// with the catalog's mesh overlays of the same families for that age. A Sim wearing its template's
// own face keeps the template's face records instead. Portraits are left out.
//
// Throws std::runtime_error when the catalog lacks a base face, skeleton or material the Sim
// needs or a piece of a mesh overlay, its age or gender isn't known, or a face template can't be read.
dbpf::PackageImage madeCharacterPackage(scene::Assets& assets, const scene::OutfitCatalog& catalog,
                                        std::span<const TemplateResource> templ, const NewCharacter& character,
                                        std::span<const std::uint8_t> installedPacks, const MadeLookParts& parts);

// A Sim's character file with the face plastic surgery gave it (`parts.faceShape`), as the game's
// face build leaves it: every old face record goes (see clearFaceRecords), the new shape is instance 2
// and the shape the Sim was born with stays instance 1. The Sim's own age gets its face records as a
// made Sim's does, and the ages ahead too with `parts.laterAges` or when the file held them all. The
// age data must name the new face and its mesh overlays already. Portraits are left out.
// Throws std::runtime_error as madeCharacterPackage does, and without a face shape.
std::vector<std::uint8_t> reshapedCharacterFile(scene::Assets& assets, const scene::OutfitCatalog& catalog,
                                                std::span<const std::uint8_t> characterFile, const MadeLookParts& parts);

std::vector<std::uint8_t> agedCharacterFile(scene::Assets& assets, const scene::OutfitCatalog& catalog,
                                            std::span<const std::uint8_t> characterFile, const MadeLookParts& parts);

} // namespace ts2::sim
