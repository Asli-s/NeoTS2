#include "sim/newborn_save.hpp"

#include "content/neighborhood.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/face_shape.hpp"
#include "formats/propset.hpp"
#include "scene/age_data.hpp"
#include "scene/assets.hpp"
#include "scene/newborn_face.hpp"
#include "scene/pet_breeds.hpp"
#include "scene/sims.hpp"
#include "sim/lot_simulation.hpp"
#include "sim/newborn_file.hpp"
#include "sim/pet_file.hpp"

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <format>
#include <map>
#include <span>
#include <stdexcept>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kMaterialType = 0x49596978, kInstalledPacksType = 0xEBFEE342;
constexpr std::uint32_t kOwnGroup = 0xFFFFFFFF;
constexpr std::size_t kTemplateGuid1 = 0x46, kTemplateGuid2 = 0x47;
// Person data 0xBA, the species: 0 human.
constexpr std::size_t kSpeciesPersonData = 0xBA;

// What the neighborhood's character files hold that a new one needs: their names, the installed
// packs record and the keys of their materials.
struct CharacterFolder {
    std::vector<std::string> names;
    std::vector<std::uint8_t> installedPacks;
    std::set<std::uint64_t> materials;
};

std::vector<std::uint8_t> installedPacksOf(const std::filesystem::path& file) {
    try {
        dbpf::Package package{file};
        for (const auto& e : package.entries()) {
            if (e.key.type == kInstalledPacksType) {
                return package.read(e);
            }
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("new character files: the neighborhood's installed packs record can't be read: ") + ex.what());
    }
    return {};
}

// Not in the original game: without an `installedPacks` record the neighborhood's own is used, then another
// character's.
CharacterFolder readCharacterFolder(const std::filesystem::path& hoodFolder, std::span<const std::uint8_t> installedPacks) {
    CharacterFolder out;
    out.installedPacks.assign(installedPacks.begin(), installedPacks.end());
    if (out.installedPacks.empty()) {
        out.installedPacks = installedPacksOf(content::neighborhoodPackage(hoodFolder));
    }
    const std::filesystem::path folder = hoodFolder / "Characters";
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::filesystem::path& path = it->path();
        out.names.push_back(path.filename().string());
        if (path.extension() != ".package") {
            continue;
        }
        try {
            dbpf::Package package{path};
            for (const auto& e : package.entries()) {
                if (e.key.type == kMaterialType && e.key.group == kOwnGroup) {
                    out.materials.insert(static_cast<std::uint64_t>(e.key.instanceHigh) << 32 | e.key.instance);
                } else if (e.key.type == kInstalledPacksType && out.installedPacks.empty()) {
                    out.installedPacks = package.read(e);
                }
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("new character files: a character file that can't be read is passed over: ") + ex.what());
        }
    }
    return out;
}

} // namespace

std::optional<faceshape::FaceShape> parentFaceShape(LotSimulation& simulation, std::int16_t parent) {
    if (const auto file = simulation.characterFile(parent)) {
        return scene::faceShapeOf(*file);
    }
    const SavedNeighbor* saved = simulation.world().neighbor(parent);
    const ObjectType* type = saved != nullptr ? simulation.code().objectType(saved->guid) : nullptr;
    const auto bytes = type != nullptr ? simulation.code().characterResource(faceshape::kType, type->group) : std::nullopt;
    if (!bytes) {
        return std::nullopt;
    }
    try {
        return faceshape::parse(*bytes);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

namespace {

Gene gene(const SavedNeighbor& neighbor, std::uint32_t number) {
    const auto it = neighbor.genes.find(number);
    return it != neighbor.genes.end() ? it->second : Gene{};
}

// A new Sim's file start: its names, GUIDs and template, as for any Sim made during play.
struct FileStart {
    NewCharacter character;
    std::vector<TemplateResource> templ;
};

// A template whose definition has this field set (the Unsavory Charlatan's) gives its Sims its own name text, and
// their files are named after its first name.
constexpr std::size_t kKeepsName = 0x30;

FileStart fileStart(LotSimulation& simulation, const std::filesystem::path& hoodFolder, const CharacterFolder& folder, std::int16_t id,
                    const SavedNeighbor& neighbor) {
    World& world = simulation.world();
    const auto first = world.neighborFirstName(id);
    const auto surname = world.neighborSurname(id);
    const ObjectType* type = simulation.code().objectType(neighbor.guid);
    if (type == nullptr) {
        throw std::runtime_error("a new Sim has no object type yet");
    }
    const auto& fields = type->definition.fields;
    FileStart out;
    NewCharacter& character = out.character;
    character.fileName = newCharacterFileName(hoodFolder.filename().string(), folder.names);
    character.surname = surname.value_or("");
    character.guid = neighbor.guid;
    character.templateGuid = fields.size() > kTemplateGuid2 ? static_cast<std::uint32_t>(fields[kTemplateGuid1] | fields[kTemplateGuid2] << 16) : 0;
    const ObjectType* templateType = simulation.code().objectType(character.templateGuid);
    if (character.fileName.empty() || templateType == nullptr) {
        throw std::runtime_error("a new Sim's character file has no free name or template");
    }
    if (folder.installedPacks.empty()) {
        throw std::runtime_error("the game's name and version for a new Sim's character file can't be read");
    }
    for (auto& [key, bytes] : simulation.code().everyGroupResource(templateType->group)) {
        out.templ.push_back({key, std::move(bytes)});
    }
    character.firstName = first.value_or("");
    if (character.firstName.empty() && templateType->definition.field(kKeepsName) != 0) {
        character.firstName = templateFirstName(out.templ);
    }
    const bool born = !neighbor.madeAs;
    if (character.firstName.empty() && !born) {
        throw std::runtime_error("a new Sim has no name yet");
    }
    return out;
}

// Keeps the next file from taking this one's name or material names.
NewCharacterFile finish(CharacterFolder& folder, const std::filesystem::path& hoodFolder, std::int16_t id, const NewCharacter& character,
                        const dbpf::PackageImage& package) {
    NewCharacterFile out;
    out.neighbor = id;
    out.path = hoodFolder / "Characters" / (character.fileName + ".package");
    out.bytes = dbpf::writeImage(package);
    folder.names.push_back(character.fileName + ".package");
    for (const auto& r : package.resources) {
        if (r.key.type == kMaterialType) {
            folder.materials.insert(static_cast<std::uint64_t>(r.key.instanceHigh) << 32 | r.key.instance);
        }
    }
    return out;
}

// One newborn's file. Throws std::runtime_error saying why when it can't be made.
NewCharacterFile newbornFile(LotSimulation& simulation, scene::Assets& assets, const scene::BabyCatalog& catalog,
                             const std::filesystem::path& hoodFolder, CharacterFolder& folder, std::int16_t id, std::uint32_t group) {
    const SavedNeighbor* neighbor = simulation.world().neighbor(id);
    if (neighbor == nullptr || neighbor->genes.empty() || neighbor->parentA == 0 || neighbor->parentB == 0) {
        throw std::runtime_error("a newborn has no genes or parents");
    }
    const FileStart start = fileStart(simulation, hoodFolder, folder, id, *neighbor);
    const NewCharacter& character = start.character;
    const auto& templ = start.templ;
    scene::Newborn baby;
    baby.gender = neighbor->personData.size() > kGenderPersonData && neighbor->personData[kGenderPersonData] == 1 ? 1 : 2;
    baby.skinTone = gene(*neighbor, kSkinGene).dominant;
    const Gene hair = gene(*neighbor, kHairGene);
    baby.hairTone = scene::newbornHairTone(catalog, hair.dominant, hair.recessive, baby.gender, neighbor->guid);
    baby.eyeColour = gene(*neighbor, kEyeGene).dominant;
    baby.browDraw = neighbor->browDraw;
    const scene::NewbornOutfit outfit = scene::newbornOutfit(catalog, baby);
    constexpr std::uint32_t kHair = 1, kFace = 2, kBody = 8;
    const auto key = [](const scenegraph::Link& l) { return dbpf::ResourceKey{l.type, l.group, l.instance, l.instanceHigh}; };
    const auto skinPart = [&](std::uint32_t kind) {
        const auto it = outfit.skin.find(kind);
        return it != outfit.skin.end() ? std::optional(key(it->second)) : std::nullopt;
    };
    NewbornLookParts parts;
    parts.look = {baby.gender, baby.skinTone, baby.hairTone, baby.eyeColour, outfit.body ? std::optional(key(*outfit.body)) : std::nullopt,
                  skinPart(kHair), skinPart(kBody), skinPart(kFace)};
    parts.parentA = parentFaceShape(simulation, neighbor->parentA);
    parts.parentB = parentFaceShape(simulation, neighbor->parentB);
    parts.picks = neighbor->facePicks;
    parts.faceBlendLimits = neighbor->faceBlendLimits;
    parts.browFamily = scene::newbornBrowFamily(catalog, baby);
    parts.faceHairTone = scene::facialHairTone(catalog.hairTones, baby.hairTone, scene::kBabyAge);
    parts.group = group;
    parts.materialCounter = neighbor->guid;
    parts.takenMaterials = folder.materials;
    return finish(folder, hoodFolder, id, character, newbornCharacterPackage(assets, templ, character, folder.installedPacks, parts));
}

// Gives a made Sim's file its names in every language, or its template's when the template keeps them.
void takeNames(LotSimulation& simulation, std::int16_t id, NewCharacter& character) {
    const ObjectType* type = simulation.code().objectType(character.templateGuid);
    character.keepsTemplateNames = type != nullptr && type->definition.field(kKeepsName) != 0;
    if (character.keepsTemplateNames) {
        return;
    }
    const auto* names = simulation.world().neighborLanguageNames(id);
    if (names == nullptr || names->empty()) {
        throw std::runtime_error("a made Sim's names in every language aren't known");
    }
    character.languageNames = *names;
}

} // namespace

bool isPet(const SavedNeighbor& neighbor) {
    return neighbor.personData.size() > kSpeciesPersonData && neighbor.personData[kSpeciesPersonData] != 0;
}

bool isMadePet(const SavedNeighbor& neighbor) {
    return isPet(neighbor) && (neighbor.madeAs || neighbor.parentA != 0);
}

PetLook madePetLook(LotSimulation& simulation, scene::Assets& assets, const std::filesystem::path& petBreeds, const SavedNeighbor& neighbor) {
    const auto species = std::clamp<std::int16_t>(neighbor.personData[kSpeciesPersonData], 1, 3);
    if (!neighbor.madeAs) {
        return bornPetLook(assets, neighbor.genes, neighbor.personData[kGenderPersonData] == 1 ? 1 : 2, 1u << species);
    }
    const SavedNeighbor::MadeAs& as = *neighbor.madeAs;
    const scene::pet::Wearer who{static_cast<std::uint32_t>(as.age), static_cast<std::uint32_t>(as.gender), 1u << species};
    if (const ObjectType* outfit = simulation.code().objectType(as.outfit)) {
        std::vector<TemplateResource> parts;
        for (auto& [key, bytes] : simulation.code().everyGroupResource(outfit->group)) {
            parts.push_back({key, std::move(bytes)});
        }
        if (petOutfitFits(parts, who)) {
            return outfitPetLook(parts);
        }
    }
    static scene::OutfitRandom random(static_cast<std::uint32_t>(std::clock()));
    const auto* breed = scene::pet::randomBreed(scene::pet::keptBreeds(petBreeds, who), who, random);
    if (breed == nullptr) {
        throw std::runtime_error("the PetBreeds folder has no breed for a pet made without an outfit");
    }
    return breedPetLook(*breed, who, as.skin);
}

namespace {

// A made or born pet's file. The neighborhood gets a made one's genes with it. Throws
// std::runtime_error saying why when it can't be made.
NewCharacterFile petFile(LotSimulation& simulation, scene::Assets& assets, const std::filesystem::path& hoodFolder, CharacterFolder& folder,
                         std::int16_t id, const SavedNeighbor& neighbor, std::uint32_t group, const PetLook* look) {
    FileStart start = fileStart(simulation, hoodFolder, folder, id, neighbor);
    start.character.isPet = true;
    if (neighbor.madeAs) {
        takeNames(simulation, id, start.character);
    }
    PetLookParts parts;
    parts.look = look != nullptr ? *look : madePetLook(simulation, assets, hoodFolder.parent_path().parent_path() / "PetBreeds", neighbor);
    parts.group = group;
    parts.materialCounter = neighbor.guid;
    parts.takenMaterials = folder.materials;
    NewCharacterFile file =
        finish(folder, hoodFolder, id, start.character, petCharacterPackage(assets, start.templ, start.character, folder.installedPacks, parts));
    if (neighbor.madeAs) {
        simulation.world().setNeighborGenes(id, petGenes(assets, parts.look));
    }
    return file;
}

// One made Sim's file. Throws std::runtime_error saying why when it can't be made.
NewCharacterFile madeFile(LotSimulation& simulation, scene::Assets& assets, const scene::OutfitCatalog& outfits, const scene::MadeLook& look,
                          const std::filesystem::path& hoodFolder, CharacterFolder& folder, std::int16_t id, std::uint32_t group,
                          bool laterAges) {
    const SavedNeighbor* neighbor = simulation.world().neighbor(id);
    if (neighbor == nullptr) {
        throw std::runtime_error("a made Sim that isn't in the neighborhood");
    }
    if (!look.problems.empty()) {
        throw std::runtime_error(std::format("a made Sim's look isn't fully made yet (neighbor {}, made in outfit 0x{:08X}): {}", id,
                                             neighbor->madeAs ? neighbor->madeAs->outfit : 0u, look.problems.front()));
    }
    // The look's overlays are the catalog's face overlays, not its parts.
    const auto partOf = [&](std::size_t i) -> const scene::CatalogPart* {
        const auto& key = look.faceOverlays[i];
        const auto it = std::find_if(outfits.faceOverlays.begin(), outfits.faceOverlays.end(), [&](const scene::CatalogPart& p) {
            return p.key.type == key.type && p.key.group == key.group && p.key.instance == key.instance && p.key.instanceHigh == key.instanceHigh;
        });
        return it != outfits.faceOverlays.end() ? &*it : nullptr;
    };
    const auto familyOfKey = [&](const scenegraph::Link& key) {
        const auto bytes = assets.skinResource(key);
        const auto p = bytes ? propset::parse(*bytes) : std::map<std::string, std::string>{};
        const auto family = p.find("family");
        if (family == p.end()) {
            throw std::runtime_error("a made Sim's face overlay has no family");
        }
        return family->second;
    };
    const auto familyOf = [&](std::size_t i) { return familyOfKey(look.faceOverlays[i]); };
    MadeLookParts parts;
    std::vector<WornOverlay> worn;
    for (std::size_t i = 0; i < look.faceOverlays.size(); ++i) {
        worn.push_back({partOf(i), familyOf(i)});
    }
    sortFaceOverlays(worn, parts);
    // A Sim wearing an outfit's own face wears no drawn eyebrows.
    if (look.outfitFaceGroup) {
        parts.browFamily.clear();
    }
    for (const auto& piece : scene::wornJewelry(outfits, scene::jewelryLists(look.data))) {
        const std::string family = familyOfKey(piece.piece);
        parts.meshOverlays.push_back({piece.piece, family, piece.outfits});
        parts.overlayOrder.push_back(family);
    }
    FileStart start = fileStart(simulation, hoodFolder, folder, id, *neighbor);
    takeNames(simulation, id, start.character);
    parts.data = look.data;
    parts.faceFamily = look.faceFamily;
    parts.faceShape = look.faceShape;
    parts.outfitFaceGroup = look.outfitFaceGroup;
    parts.laterAges = laterAges;
    parts.group = group;
    parts.materialCounter = neighbor->guid;
    parts.takenMaterials = folder.materials;
    return finish(folder, hoodFolder, id, start.character,
                  madeCharacterPackage(assets, outfits, start.templ, start.character, folder.installedPacks, parts));
}

std::vector<std::uint8_t> underNameOf(std::span<const std::uint8_t> made, std::span<const std::uint8_t> grown) {
    constexpr std::uint32_t kDefinitionType = 0x4F424A44;
    dbpf::Package reader(made);
    dbpf::PackageImage package = dbpf::readImage(grown);
    for (const auto& entry : reader.entries()) {
        if (entry.key.type != kDefinitionType && entry.key.type != kInstalledPacksType) {
            continue;
        }
        for (auto& resource : package.resources) {
            if (resource.key == entry.key) {
                resource = dbpf::storeResource(entry.key, reader.read(entry));
            }
        }
    }
    return dbpf::writeImage(package);
}

} // namespace

NewCharacterFiles newCharacterFiles(LotSimulation& simulation, scene::Assets& assets, const scene::BabyCatalog& catalog,
                                    const std::filesystem::path& hoodFolder, const scene::OutfitCatalog* outfits, const MadeLookOf& madeLook,
                                    bool laterAges, const PetLookOf& petLook, const GrownFileOf& grown, std::optional<std::int16_t> only,
                                    std::span<const std::uint8_t> installedPacks) {
    NewCharacterFiles out;
    const std::set<std::int16_t>& made = simulation.world().addedNeighbors();
    if (made.empty()) {
        return out;
    }
    // A neighbor made at load for a person type gets its look from the type and has no character file, as in
    // the game's neighborhoods.
    const auto needsFile = [&](std::int16_t id) {
        const SavedNeighbor* neighbor = simulation.world().neighbor(id);
        return neighbor == nullptr || !neighbor->forType;
    };
    const auto leaveOut = [&](std::int16_t id, const char* why) {
        out.leftOut.insert(id);
        const SavedNeighbor* neighbor = simulation.world().neighbor(id);
        const ObjectType* type = neighbor != nullptr ? simulation.code().objectType(neighbor->guid) : nullptr;
        const std::string problem = std::format("{} (neighbor {}, GUID 0x{:08X}, {})", why, id, neighbor != nullptr ? neighbor->guid : 0,
                                                type != nullptr ? type->definition.name : std::string("no type"));
        out.problem += (out.problem.empty() ? "" : ", ") + problem;
    };
    try {
        CharacterFolder folder = readCharacterFolder(hoodFolder, installedPacks);
        // The game numbers each package it opens in a run from 0x6F000000.
        std::uint32_t group = 0x6F000000;
        for (const std::int16_t id : made) {
            if (only && id != *only) {
                continue;
            }
            if (simulation.characterFile(id)) {
                out.neighbors.insert(id);
                continue;
            }
            if (!needsFile(id)) {
                continue;
            }
            try {
                const auto grownBytes = grown ? grown(id) : std::nullopt;
                const SavedNeighbor* neighbor = simulation.world().neighbor(id);
                if (neighbor != nullptr && isMadePet(*neighbor)) {
                    out.files.push_back(petFile(simulation, assets, hoodFolder, folder, id, *neighbor, ++group, petLook ? petLook(id) : nullptr));
                } else if (neighbor != nullptr && neighbor->madeAs) {
                    const scene::MadeLook* look = madeLook ? madeLook(id) : nullptr;
                    if (look == nullptr || outfits == nullptr) {
                        throw std::runtime_error("a made Sim's look isn't known");
                    }
                    out.files.push_back(madeFile(simulation, assets, *outfits, *look, hoodFolder, folder, id, ++group, laterAges));
                } else {
                    out.files.push_back(newbornFile(simulation, assets, catalog, hoodFolder, folder, id, ++group));
                }
                if (grownBytes) {
                    out.files.back().bytes = underNameOf(out.files.back().bytes, *grownBytes);
                }
                out.neighbors.insert(id);
            } catch (const std::exception& ex) {
                leaveOut(id, ex.what());
            }
        }
    } catch (const std::exception& ex) {
        for (const std::int16_t id : made) {
            if (!simulation.characterFile(id) && needsFile(id)) {
                leaveOut(id, ex.what());
            } else if (simulation.characterFile(id)) {
                out.neighbors.insert(id);
            }
        }
    }
    return out;
}

} // namespace ts2::sim
