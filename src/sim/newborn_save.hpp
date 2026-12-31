#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace ts2::faceshape {
struct FaceShape;
}

namespace ts2::scene {
class Assets;
struct BabyCatalog;
struct MadeLook;
struct OutfitCatalog;
}

namespace ts2::sim {

class LotSimulation;
struct PetLook;
struct SavedNeighbor;

// A character file a save adds for a Sim made during play.
struct NewCharacterFile {
    std::int16_t neighbor = 0;
    std::filesystem::path path;  // in the neighborhood's Characters folder, not there yet
    std::vector<std::uint8_t> bytes;
};

// The character files a save of the running lot writes for the neighbors made since the
// neighborhood in `hoodFolder` loaded, one for each without one yet: a newborn's (see
// newbornCharacterPackage), and a Sim's Make New Character made from a template (see
// madeCharacterPackage), whose look `madeLook` gives by neighbor id, or a pet's (see
// petCharacterPackage), whose look `petLook` gives, or madePetLook without one. Each is named
// after the first free file number, made from its template as installed, and gets
// `installedPacks` (see installedPacksRecord). Its face material names count on from its GUID,
// as the game counts both with time, past the names the other files have. Every file's scenegraph
// names carry a group number of its own.
//
// A Sim whose file can't be made is left out and the others are kept. A made Sim whose look or names in every
// language aren't known can't be made.
//
// `grown` gives the bytes of a file made earlier for a Sim who has grown up since, which are then
// written under the new file's name. With `only`, no other neighbor's file is made.
struct NewCharacterFiles {
    std::vector<NewCharacterFile> files;
    // Every neighbor made this run that has a character file once the save is written: those in
    // `files` and those an earlier save wrote (LotSimulation::addCharacterFile).
    std::set<std::int16_t> neighbors;
    // The others, which the save leaves out, and why the first of them can't be made.
    std::set<std::int16_t> leftOut;
    std::string problem;
};
using MadeLookOf = std::function<const scene::MadeLook*(std::int16_t)>;
using PetLookOf = std::function<const PetLook*(std::int16_t)>;
using GrownFileOf = std::function<std::optional<std::vector<std::uint8_t>>(std::int16_t)>;
NewCharacterFiles newCharacterFiles(LotSimulation& simulation, scene::Assets& assets, const scene::BabyCatalog& catalog,
                                    const std::filesystem::path& hoodFolder, const scene::OutfitCatalog* outfits = nullptr,
                                    const MadeLookOf& madeLook = {}, bool laterAges = false,
                                    const PetLookOf& petLook = {}, const GrownFileOf& grown = {},
                                    std::optional<std::int16_t> only = std::nullopt, std::span<const std::uint8_t> installedPacks = {});

// An NPC without a character file, such as the alien, has it in its object's group.
std::optional<faceshape::FaceShape> parentFaceShape(LotSimulation& simulation, std::int16_t parent);

bool isPet(const SavedNeighbor& neighbor);
// A pet made or born this run.
bool isMadePet(const SavedNeighbor& neighbor);

// The look of a pet made or born during play. A born one's is in its genes. A made one's is its
// outfit's, or one of the breeds in the user folder's `petBreeds` drawn at random, so each call can
// give another. Throws std::runtime_error saying why when there is none.
PetLook madePetLook(LotSimulation& simulation, scene::Assets& assets, const std::filesystem::path& petBreeds, const SavedNeighbor& pet);

} // namespace ts2::sim
