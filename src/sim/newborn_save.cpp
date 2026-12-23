#include "sim/newborn_save.hpp"

#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/face_shape.hpp"
#include "formats/propset.hpp"
#include "scene/age_data.hpp"
#include "scene/assets.hpp"
#include "scene/newborn_face.hpp"
#include "scene/sims.hpp"
#include "sim/lot_simulation.hpp"
#include "sim/newborn_file.hpp"
#include "sim/pet_file.hpp"

#include <algorithm>
#include <array>
#include <ctime>
#include <filesystem>
#include <format>
#include <map>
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

CharacterFolder readCharacterFolder(const std::filesystem::path& folder) {
    CharacterFolder out;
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

// A parent's face shape: from its character file, or for a Sim without one (an NPC such as the
// alien) from its object's group.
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

std::string gene(const SavedNeighbor& neighbor, std::uint32_t number) {
    const auto it = neighbor.genes.find(number);
    return it != neighbor.genes.end() ? it->second.dominant : std::string();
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
    if (character.fileName.empty() || templateType == nullptr || folder.installedPacks.empty()) {
        throw std::runtime_error("a new Sim's character file has no free name, template or installed packs record");
    }
    for (auto& [key, bytes] : simulation.code().everyGroupResource(templateType->group)) {
        out.templ.push_back({key, std::move(bytes)});
    }
    character.firstName = first.value_or("");
    if (character.firstName.empty() && templateType->definition.field(kKeepsName) != 0) {
        character.firstName = templateFirstName(out.templ);
    }
    if (character.firstName.empty()) {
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
    const auto parentA = parentFaceShape(simulation, neighbor->parentA);
    const auto parentB = parentFaceShape(simulation, neighbor->parentB);
    if (!parentA || !parentB) {
        throw std::runtime_error("a newborn's parent has no face shape");
    }
    scene::Newborn baby;
    baby.gender = neighbor->personData.size() > kGenderPersonData && neighbor->personData[kGenderPersonData] == 1 ? 1 : 2;
    baby.skinTone = gene(*neighbor, kSkinGene);
    baby.hairTone = gene(*neighbor, kHairGene);
    baby.eyeColour = gene(*neighbor, kEyeGene);
    baby.browDraw = neighbor->browDraw;
    const scene::NewbornOutfit outfit = scene::newbornOutfit(catalog, baby);
    constexpr std::uint32_t kHair = 1, kFace = 2, kBody = 8;
    if (!outfit.body || !outfit.skin.contains(kHair) || !outfit.skin.contains(kFace) || !outfit.skin.contains(kBody)) {
        throw std::runtime_error("the catalog has no baby outfit for a newborn's skin tone");
    }
    const auto key = [](const scenegraph::Link& l) { return dbpf::ResourceKey{l.type, l.group, l.instance, l.instanceHigh}; };
    NewbornLookParts parts;
    parts.look = {baby.gender, baby.skinTone, baby.hairTone, baby.eyeColour, key(*outfit.body), key(outfit.skin.at(kHair)),
                  key(outfit.skin.at(kBody)), key(outfit.skin.at(kFace))};
    parts.parentA = *parentA;
    parts.parentB = *parentB;
    parts.picks = neighbor->facePicks;
    parts.browFamily = scene::newbornBrowFamily(catalog, baby);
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

namespace {

// Reading the breeds opens every file of the folder, so the last read ones are kept until the folder changes.
const std::vector<scene::pet::Breed>& breedsFor(const std::filesystem::path& petBreeds, const scene::pet::Wearer& who) {
    struct Kept {
        std::filesystem::path folder;
        std::filesystem::file_time_type changed;
        std::map<std::array<std::uint32_t, 3>, std::vector<scene::pet::Breed>> breeds;
    };
    static Kept kept;
    std::error_code error;
    const auto changed = std::filesystem::last_write_time(petBreeds, error);
    if (kept.folder != petBreeds || kept.changed != changed) {
        kept = {petBreeds, changed, {}};
    }
    const auto [at, isNew] = kept.breeds.try_emplace({who.age, who.gender, who.species});
    if (isNew) {
        at->second = scene::pet::readBreeds(petBreeds, who);
    }
    return at->second;
}

} // namespace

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
    const auto& breeds = breedsFor(petBreeds, who);
    if (breeds.empty()) {
        throw std::runtime_error("the PetBreeds folder has no breed for a pet made without an outfit");
    }
    return breedPetLook(breeds[random.below(static_cast<std::uint32_t>(breeds.size()))], who, as.skin);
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
    constexpr std::uint32_t kFacialHair = 0, kEyebrows = 1, kEyes = 3, kGlasses = 5, kTextureOverlayType = 0x2C1FD8A1,
                            kMeshOverlayType = 0x0C1FE246;
    const SavedNeighbor* neighbor = simulation.world().neighbor(id);
    if (neighbor == nullptr) {
        throw std::runtime_error("a made Sim that isn't in the neighborhood");
    }
    if (!look.problems.empty()) {
        throw std::runtime_error(std::format("a made Sim's look isn't fully made yet (neighbor {}, made in outfit 0x{:08X}): {}", id,
                                             neighbor->madeAs ? neighbor->madeAs->outfit : 0u, look.problems.front()));
    }
    // Its overlays are its eyebrows, eyes, any facial hair and glasses, as Make New Character picks
    // them. The overlays are the catalog's face overlays, not its parts.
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
    const auto subtypeIs = [&](std::size_t i, std::uint32_t subtype) {
        const scene::CatalogPart* part = partOf(i);
        return part != nullptr && part->subtype == subtype && part->key.type == kTextureOverlayType;
    };
    // A Sim wearing an outfit's own face wears no drawn overlays.
    if (!look.outfitFaceGroup && (look.faceOverlays.size() < 2 || !subtypeIs(0, kEyebrows) || !subtypeIs(1, kEyes))) {
        throw std::runtime_error("a made Sim's face overlays aren't its eyebrows and eyes");
    }
    std::vector<std::string> facialHair, overlayOrder;
    std::vector<MadeLookParts::MeshOverlay> meshOverlays;
    for (std::size_t i = 2; i < look.faceOverlays.size(); ++i) {
        const scene::CatalogPart* part = partOf(i);
        const std::string family = familyOf(i);
        if (part != nullptr && part->key.type == kTextureOverlayType && part->subtype != kEyebrows && part->subtype != kEyes) {
            facialHair.push_back(family);
        } else if (part != nullptr && part->key.type == kMeshOverlayType && (part->subtype == kFacialHair || part->subtype == kGlasses)) {
            meshOverlays.push_back({part->key, family, part->category});
        } else {
            throw std::runtime_error("a made Sim's face overlay isn't facial hair, makeup or glasses");
        }
        overlayOrder.push_back(family);
    }
    for (const auto& piece : scene::wornJewelry(outfits, scene::jewelryLists(look.data))) {
        const std::string family = familyOfKey(piece.piece);
        meshOverlays.push_back({piece.piece, family, piece.outfits});
        overlayOrder.push_back(family);
    }
    const std::string browFamily = look.outfitFaceGroup ? std::string() : familyOf(0);
    FileStart start = fileStart(simulation, hoodFolder, folder, id, *neighbor);
    takeNames(simulation, id, start.character);
    MadeLookParts parts;
    parts.data = look.data;
    parts.faceFamily = look.faceFamily;
    parts.faceShape = look.faceShape;
    parts.outfitFaceGroup = look.outfitFaceGroup;
    parts.browFamily = browFamily;
    parts.facialHairFamilies = std::move(facialHair);
    parts.laterAges = laterAges;
    parts.meshOverlays = std::move(meshOverlays);
    parts.overlayOrder = std::move(overlayOrder);
    parts.group = group;
    parts.materialCounter = neighbor->guid;
    parts.takenMaterials = folder.materials;
    return finish(folder, hoodFolder, id, start.character,
                  madeCharacterPackage(assets, outfits, start.templ, start.character, folder.installedPacks, parts));
}

} // namespace

NewCharacterFiles newCharacterFiles(LotSimulation& simulation, scene::Assets& assets, const scene::BabyCatalog& catalog,
                                    const std::filesystem::path& hoodFolder, const scene::OutfitCatalog* outfits, const MadeLookOf& madeLook,
                                    bool laterAges, const PetLookOf& petLook) {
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
        CharacterFolder folder = readCharacterFolder(hoodFolder / "Characters");
        // The game numbers each package it opens in a run from 0x6F000000.
        std::uint32_t group = 0x6F000000;
        for (const std::int16_t id : made) {
            if (simulation.characterFile(id)) {
                out.neighbors.insert(id);
                continue;
            }
            if (!needsFile(id)) {
                continue;
            }
            try {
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
