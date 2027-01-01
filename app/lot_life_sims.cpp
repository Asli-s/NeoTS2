// Sims drawn during play: those the loader builds, newborns, made Sims, new ages and outfit changes.
#include "lot_life.hpp"

#include "diag/log.hpp"
#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "scene/cas_picture.hpp"
#include "scene/pie_head.hpp"
#include "scene/portrait.hpp"
#include "scene/newborn_face.hpp"
#include "scene/newborn_face_shape.hpp"
#include "scene/pet_breeds.hpp"
#include "sim/made_wardrobe.hpp"
#include "sim/new_breed.hpp"
#include "content/downloads.hpp"

#include <algorithm>
#include <chrono>
#include <climits>
#include <ctime>
#include <format>
#include <future>
#include <set>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kEverydayOutfit = 1;
constexpr const char* kSewnOutfits = "SewnOutfits.package";

// The rig's node for each of `bones` by name, -1 for an empty name or one the rig doesn't have.
std::vector<int> boneNodes(const ts2::scene::Rig* rig, const std::vector<std::string>& bones) {
    std::vector<int> nodes;
    nodes.reserve(bones.size());
    for (const auto& bone : bones) {
        nodes.push_back(rig != nullptr && !bone.empty() ? rig->find(bone) : -1);
    }
    return nodes;
}

} // namespace

void LotLife::freeSimInstance(ts2::scene::Scene& scene, std::size_t index) {
    scene.instances[index] = ts2::scene::Instance{};
    changedInstances_.push_back(index);
    freeSimInstances_.push_back(index);
}

namespace {

constexpr std::size_t kAgePersonData = 0x3A, kBodyFlagsPersonData = 0x51, kLifeStatesPersonData = 0x54;

}

void LotLife::shapeBody(ts2::scene::Actor& actor, const ts2::sim::SimObject& sim) {
    if (sim.personData.size() > kLifeStatesPersonData) {
        ts2::scene::shapeActor(actor, ts2::scene::bodyShapes(sim.personData[kAgePersonData], sim.personData[kBodyFlagsPersonData]));
        actor.lifeStates = static_cast<std::uint16_t>(sim.personData[kLifeStatesPersonData]);
    }
}

void LotLife::shapeDrawnSim(std::int16_t id, ts2::scene::Scene& scene) const {
    const auto* sim = sim_->world().find(id);
    const auto actor = std::ranges::find(scene.actors, static_cast<std::uint32_t>(id), &ts2::scene::Actor::object);
    if (sim != nullptr && sim->isPerson() && actor != scene.actors.end()) {
        shapeBody(*actor, *sim);
    }
}

void LotLife::shapeNeighbor(ts2::scene::Actor& actor, std::int16_t neighbor) const {
    const auto& world = sim_->world();
    // A Sim on the lot has its own person data, which the neighbor's copy takes at the save.
    if (const auto* sim = world.nextAfter(0, [&](const ts2::sim::SimObject& o) { return o.isPerson() && world.neighborIdOf(o) == neighbor; })) {
        shapeBody(actor, *sim);
        return;
    }
    ts2::scene::shapeActor(actor, ts2::scene::bodyShapes(world.neighborPersonValue(neighbor, kAgePersonData),
                                                         world.neighborPersonValue(neighbor, kBodyFlagsPersonData)));
    actor.lifeStates = static_cast<std::uint16_t>(world.neighborPersonValue(neighbor, kLifeStatesPersonData));
}

void LotLife::keepSimParts(std::int16_t id, const ts2::scene::Actor& actor, bool drawnNow) {
    const auto created = drawnNow ? createdSims_.try_emplace(id).first : createdSims_.find(id);
    if (!drawnNow && created != createdSims_.end()) {
        created->second.clear();
    }
    for (const auto& s : actor.skinned) {
        changedInstances_.push_back(s.instance);
        if (created != createdSims_.end()) {
            created->second.push_back(s.instance);
        }
    }
}

SimLoader::MadePet LotLife::madePetWith(std::int16_t neighbor, const ts2::sim::SavedNeighbor& saved, ts2::sim::PetLook look) const {
    constexpr std::size_t kTemplateGuid1 = 0x46, kTemplateGuid2 = 0x47;
    constexpr std::uint32_t kFirstFileNumber = 0x6F000000;
    SimLoader::MadePet pet;
    pet.name = std::format("made pet {:08X}.package", saved.guid);
    pet.parts.look = std::move(look);
    pet.parts.group = kFirstFileNumber + static_cast<std::uint32_t>(neighbor);
    pet.parts.materialCounter = saved.guid;
    if (const auto* type = sim_->code().objectType(saved.guid)) {
        pet.templateGuid = static_cast<std::uint32_t>(type->definition.field(kTemplateGuid1)) |
                           static_cast<std::uint32_t>(type->definition.field(kTemplateGuid2)) << 16;
    }
    return pet;
}

bool LotLife::setMadePetLook(std::int16_t neighbor, const ts2::sim::PetLook& look) {
    const auto* saved = sim_->world().neighbor(neighbor);
    if (saved == nullptr || !ts2::sim::isMadePet(*saved) || sim_->characterFile(neighbor)) {
        return false;
    }
    try {
        const auto genes = ts2::sim::petGenes(assets_, look);
        madePets_[saved->guid] = std::make_shared<const SimLoader::MadePet>(madePetWith(neighbor, *saved, look));
        sim_->world().changePetGenes(neighbor, genes);
        return true;
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("pet {}: its look can't be made: {}", neighbor, ex.what()));
        return false;
    }
}

void LotLife::forgetLook(std::int16_t neighbor) {
    changedFiles_.erase(neighbor);
    agedData_.erase(neighbor);
    outfitData_.erase(neighbor);
    looksChanged_.erase(neighbor);
    madeLooks_.erase(neighbor);
}

void LotLife::remakePet(const ts2::scene::Scene& scene, std::int16_t id, const ts2::sim::PetLook& look) {
    const auto* sim = sim_->world().find(id);
    const bool drawn = std::ranges::find(scene.actors, static_cast<std::uint32_t>(id), &ts2::scene::Actor::object) != scene.actors.end();
    if (sim != nullptr && sim->isPerson() && changePetLook(sim_->world().neighborIdOf(*sim), look) && drawn) {
        remakingPets_.insert(id);
    } else {
        remadeSims_.push_back(id);
    }
}

std::shared_ptr<const SimLoader::MadePet> LotLife::madePet(std::int16_t neighbor) {
    const auto* saved = neighbor > 0 ? sim_->world().neighbor(neighbor) : nullptr;
    if (saved == nullptr || !ts2::sim::isMadePet(*saved) || sim_->characterFile(neighbor)) {
        return nullptr;
    }
    const auto [kept, isNew] = madePets_.try_emplace(saved->guid);
    if (!isNew) {
        return kept->second;
    }
    try {
        kept->second = std::make_shared<const SimLoader::MadePet>(
            madePetWith(neighbor, *saved, ts2::sim::madePetLook(*sim_, assets_, petBreeds_, *saved)));
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("neighbor {}: a made pet's look can't be drawn: {}", neighbor, ex.what()));
    }
    return kept->second;
}

bool LotLife::registerBreed(std::int16_t pet, const std::string& name, const std::string& creator) {
    try {
        std::optional<ts2::scene::pet::Breed> breed;
        const auto* changed = changedCharacter(pet);
        if (const auto file = sim_->characterFile(pet); file || changed != nullptr) {
            auto package = changed != nullptr ? ts2::dbpf::Package(std::span<const std::uint8_t>(*changed)) : ts2::dbpf::Package(*file);
            breed = ts2::sim::breedOf(package);
            // A pet that grew up since the save has another skeleton and age data than its file.
            if (const auto aged = agedData_.find(pet); breed && aged != agedData_.end() && aged->second.skeleton) {
                breed->skeleton = *aged->second.skeleton;
            }
        } else if (const auto made = madePet(pet)) {
            breed = ts2::scene::pet::Breed{made->parts.look.ageData, made->parts.look.skeleton};
        }
        if (!breed) {
            ts2::diag::warning(std::format("neighbor {}: no pet's look to register as a breed", pet));
            return false;
        }
        ts2::sim::registerBreed(petBreeds_, *breed, name, creator);
        return true;
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("neighbor {}: its breed can't be registered: {}", pet, ex.what()));
        return false;
    }
}

std::optional<ts2::scenegraph::Link> LotLife::sewClothes(const ts2::sim::SewnClothes& clothes) {
    try {
        const auto& catalog = outfitCatalog_.get();
        const auto patterns = ts2::scene::namedCollectionParts(catalogBins_.get(), catalog, ts2::sim::kSewingPatterns);
        const auto pattern = std::ranges::find_if(patterns, [&](const auto* p) { return (p->age & clothes.age) != 0 && (p->gender & clothes.gender) != 0; });
        if (pattern == patterns.end()) {
            throw std::runtime_error("no pattern fits this age and gender");
        }
        const ts2::scenegraph::Link key = (*pattern)->key;
        const auto properties = assets_.skinResource(key);
        const auto links = assets_.skinResource({ts2::reflist::kType, key.group, key.instance, key.instanceHigh});
        auto read = properties ? ts2::propset::readBinary(*properties) : std::nullopt;
        if (!read || !links) {
            throw std::runtime_error("the pattern can't be read");
        }
        const auto outfit = ts2::sim::sewnOutfit({std::move(*read), ts2::reflist::parse(*links)}, clothes);
        const auto file = downloads_ / kSewnOutfits;
        const auto sewn = ts2::sim::storeSewnOutfit(file, key, clothes, outfit,
                                                    [&](const ts2::scenegraph::Link& k) { return ts2::scene::findPart(catalog, k) != nullptr; });
        ts2::content::addWrittenDownload(file);
        assets_.takeSewnPackage(file);
        if (simLoader_) {
            simLoader_->takeSewnPackage(file);
        }
        ts2::scene::OutfitCatalog withSewn = catalog;
        auto part = ts2::scene::catalogPart(sewn, ts2::propset::parse(ts2::propset::writeBinary(outfit.properties)));
        part.downloaded = true;
        ts2::scene::addPart(withSewn, std::move(part));
        std::promise<ts2::scene::OutfitCatalog> ready;
        ready.set_value(std::move(withSewn));
        olderCatalogs_.push_back(std::exchange(outfitCatalog_, ready.get_future().share()));
        return sewn;
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("custom clothing: the outfit can't be sewn: ") + ex.what());
        return std::nullopt;
    }
}

void LotLife::loadMadePet(std::int16_t neighbor) {
    if (const auto pet = simLoader_ ? madePet(neighbor) : nullptr) {
        simLoader_->load(neighbor, pet->name, lotFrame_, pet);
    }
}

void LotLife::loadSimsInBackground(const std::filesystem::path& install, const std::filesystem::path& petBreeds) {
    petBreeds_ = petBreeds;
    installedBreeds_ = std::async(std::launch::async, [user = petBreeds.parent_path()] {
        try {
            ts2::scene::pet::findInstalledBreeds(user);
        } catch (const std::exception& e) {
            ts2::diag::warning(std::string("installed breeds can't be looked for: ") + e.what());
        }
    });
    simLoader_ = std::make_unique<SimLoader>(install);
    sim_->world().setCharacterLoad([this](std::int16_t neighbor) -> std::optional<bool> {
        const auto file = sim_->characterFile(neighbor);
        if (!file) {
            loadMadePet(neighbor);
            return std::nullopt;
        }
        // A Sim made from the loaded character since it was last asked for takes it.
        auto& world = sim_->world();
        std::erase_if(claimingSims_, [&](std::int16_t id) {
            const auto* o = world.find(id);
            return o == nullptr || o->removed || !o->isPerson();
        });
        world.nextAfter(0, [&](const ts2::sim::SimObject& o) {
            if (o.isPerson() && !o.removed && world.neighborIdOf(o) == neighbor && claimingSims_.insert(o.id).second) {
                simLoader_->claim(neighbor);
            }
            return false;
        });
        return simLoader_->load(neighbor, *file, lotFrame_);
    });
}

bool LotLife::simLoading(const ts2::sim::SimObject& sim) const {
    const std::int16_t neighbor = simLoader_ ? sim_->world().neighborIdOf(sim) : std::int16_t{0};
    return neighbor != 0 && simLoader_->loading(neighbor);
}

bool LotLife::addLoadedSim(ts2::scene::Scene& scene, const ts2::sim::SimObject& sim, SimLoader::Built built) {
    for (const auto& problem : built.problems) {
        ts2::diag::warnOnce(std::format("Sim {}: {}", sim.id, problem));
    }
    if (!built.drawn) {
        return false;
    }
    const auto mapped = [](const std::map<int, int>& map, int index) {
        const auto it = map.find(index);
        return it != map.end() ? it->second : -1;
    };
    for (auto& [index, image] : built.images) {
        loadedImages_[index] = static_cast<int>(scene.images.size());
        scene.images.push_back(std::move(image));
    }
    for (auto& [index, cube] : built.envCubes) {
        loadedCubes_[index] = static_cast<int>(scene.envCubes.size());
        scene.envCubes.push_back(std::move(cube));
    }
    for (auto& [index, material] : built.materials) {
        material.eachImage([&](int& i) { i = mapped(loadedImages_, i); });
        material.envCube = mapped(loadedCubes_, material.envCube);
        loadedMaterials_[index] = static_cast<int>(scene.materials.size());
        scene.materials.push_back(std::move(material));
    }
    for (auto& [index, mesh] : built.meshes) {
        for (auto& p : mesh.primitives) {
            p.material = p.material >= 0 ? mapped(loadedMaterials_, p.material) : p.material;
        }
        loadedMeshes_[index] = static_cast<int>(scene.meshes.size());
        scene.meshes.push_back(std::move(mesh));
    }
    // Into the scene's instances, taking the places removed Sims left first.
    std::vector<std::size_t> placed;
    for (auto& instance : built.instances) {
        instance.mesh = mapped(loadedMeshes_, instance.mesh);
        instance.level = scene.groundLevel + sim.level - 1;
        if (!freeSimInstances_.empty() && freeSimInstances_.back() < scene.instances.size()) {
            placed.push_back(freeSimInstances_.back());
            freeSimInstances_.pop_back();
            scene.instances[placed.back()] = std::move(instance);
        } else {
            placed.push_back(scene.instances.size());
            scene.instances.push_back(std::move(instance));
        }
    }
    ts2::scene::Actor actor = std::move(built.actor);
    for (auto& s : actor.skinned) {
        s.instance = placed.at(s.instance);
    }
    for (auto& h : actor.held) {
        h.instance = placed.at(h.instance);
    }
    actor.object = static_cast<std::uint32_t>(sim.id);
    actor.simType = sim.definition.guid();
    actor.lotFrame = lotFrame_;
    actor.floorHeight = scene.floorHeight;
    actor.slotNodes = boneNodes(actor.rig.get(), built.slotBones);
    actor.targetNodes = boneNodes(actor.rig.get(), built.targetBones);
    shapeBody(actor, sim);
    keepSimParts(sim.id, actor, true);
    scene.actors.push_back(std::move(actor));
    return true;
}

// The looks drawn for aging Sims' outfits and for Sims Make New Character makes come from the game's
// own generator, seeded once a run from the time since the run started, as the game seeds it.
namespace {
ts2::scene::OutfitRandom& lookRandom() {
    static ts2::scene::OutfitRandom random(static_cast<std::uint32_t>(std::clock()));
    return random;
}
} // namespace

// The look of a Sim Make New Character made, drawn once for its neighbor and kept, as the game
// writes it into the Sim's new character file. Its clothes come from the outfit object's age data
// of the Sim's age and gender (or of none), one of them drawn by a generator seeded from the clock
// when there are several.
const ts2::scene::MadeLook* LotLife::madeLook(std::int16_t neighbor, const ts2::sim::SavedNeighbor::MadeAs& as) {
    if (const auto it = madeLooks_.find(neighbor); it != madeLooks_.end()) {
        return &it->second;
    }
    std::vector<ts2::scene::AgeData> outfits;
    if (as.outfit != 0) {
        std::vector<ts2::scene::AgeData> fitting;
        for (auto& data : outfitAgeData(as.outfit)) {
            const std::uint32_t age = ts2::propset::number(data.properties, "age");
            const std::uint32_t gender = ts2::propset::number(data.properties, "gender");
            if ((age == 0 || (age & static_cast<std::uint32_t>(as.age))) && (gender == 0 || (gender & static_cast<std::uint32_t>(as.gender)))) {
                fitting.push_back(std::move(data));
            }
        }
        if (fitting.size() > 1) {
            ts2::scene::OutfitRandom draw(static_cast<std::uint32_t>(std::clock()));
            outfits.push_back(std::move(fitting[draw.below(static_cast<std::uint32_t>(fitting.size()))]));
        } else {
            outfits = std::move(fitting);
        }
    }
    const ts2::scene::NewCharacter who{static_cast<std::uint32_t>(as.age), static_cast<std::uint32_t>(as.gender), as.skin};
    return &madeLooks_.emplace(neighbor, ts2::scene::makeLook(who, outfits, outfitCatalog_.get(), lookRandom(), &hairFamilies_)).first->second;
}

// A Sim created during play (a visitor) is drawn in what its character file has it wear,
// standing idle as the lot's Sims start. It is placed with the others on the next update. A newborn
// has no character file yet: it wears what the game picks for its genes, and has no slots. A Sim the
// loader built is taken from it. A Sim Make New Character made wears the look drawn for it.
bool LotLife::addCreatedSim(ts2::scene::Scene& scene, const ts2::sim::SimObject& sim) {
    constexpr std::int16_t kBabyLifeStage = 1;
    const std::int16_t neighbor = sim_->world().neighborIdOf(sim);
    const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
    if (!scene.floorHeight) {
        return false;
    }
    // A Sim the loader couldn't build is built here, in case its trouble was the loader's own. So is
    // one whose age data changed since its file was read (see checkNeighborOutfits).
    const auto changed = file ? agedData_.find(neighbor) : agedData_.end();
    const auto pet = madePet(neighbor);
    const auto loaded = pet ? std::optional(pet->name) : sim_->characterFile(neighbor);
    if (auto built = simLoader_ && loaded ? simLoader_->take(neighbor, *loaded) : std::nullopt) {
        if (built->drawn && changed == agedData_.end()) {
            return addLoadedSim(scene, sim, std::move(*built));
        }
        for (const auto& problem : pet ? built->problems : std::vector<std::string>{}) {
            ts2::diag::warnOnce(std::format("Sim {}, a made pet: {}", sim.id, problem));
        }
        simLoader_->giveBack(std::move(*built));
    }
    std::optional<ts2::scene::Assets::CharacterInUse> inUse;
    bool fromObject = false;
    ts2::scene::SimLook look;
    std::optional<ts2::scene::Actor> prepared;
    if (file) {
        inUse.emplace(assets_, *file);
        look = changed != agedData_.end() ? ts2::scene::simLook(assets_, changed->second) : ts2::scene::simLook(assets_, *file);
        wearPickedFace(neighbor, look);
    } else if (const auto* made = neighbor != 0 ? sim_->world().neighbor(neighbor) : nullptr;
               made != nullptr && !ts2::sim::isPet(*made) && sim.personData[ts2::sim::kLifeStagePersonData] == kBabyLifeStage) {
        // A newborn has no character file yet: it wears what the game picks for its skin gene.
        const auto skin = made->genes.find(ts2::sim::kSkinGene);
        if (skin == made->genes.end() || skin->second.dominant.empty()) {
            return false;
        }
        ts2::scene::Newborn baby;
        baby.gender = sim.personData[ts2::sim::kGenderPersonData] == 1 ? 1 : 2;
        baby.skinTone = skin->second.dominant;
        const auto gene = [&](std::uint32_t number) {
            const auto it = made->genes.find(number);
            return it != made->genes.end() ? it->second.dominant : std::string();
        };
        const auto hair = made->genes.find(ts2::sim::kHairGene);
        const auto hairGene = hair != made->genes.end() ? hair->second : ts2::sim::Gene{};
        baby.hairTone = ts2::scene::newbornHairTone(babyCatalog_.get(), hairGene.dominant, hairGene.recessive, baby.gender, made->guid);
        baby.eyeColour = gene(ts2::sim::kEyeGene);
        baby.browDraw = made->browDraw;
        const auto shape = [&](std::int16_t parent) -> std::optional<ts2::faceshape::FaceShape> {
            if (parent != 0 && sim_->characterFile(parent)) {
                return savedFaceShape(parent, ts2::scene::SavedShape::Born);
            }
            // A Sim with no character file (an NPC such as the alien) keeps its face shape with its object.
            const auto* saved = sim_->world().neighbor(parent);
            const auto* type = saved != nullptr ? sim_->code().objectType(saved->guid) : nullptr;
            const auto bytes = type != nullptr ? sim_->code().characterResource(ts2::faceshape::kType, type->group) : std::nullopt;
            try {
                return bytes ? std::optional(ts2::faceshape::parse(*bytes)) : std::nullopt;
            } catch (const std::exception& ex) {
                ts2::diag::warnOnce(std::string("newborn face: a parent's face shape can't be read: ") + ex.what());
                return std::nullopt;
            }
        };
        // The blend depends only on the parents and the picks, so babies alike share one face mesh
        // and a neighbor id given again later can't bring back an earlier baby's face.
        std::string key = std::format("newborn face {} {}", made->parentA, made->parentB);
        for (const auto& [region, fromA] : made->facePicks) {
            key += std::format(" {}={}", region, fromA ? 'a' : 'b');
        }
        baby.face = std::make_shared<const ts2::scene::MeshEdit>(ts2::scene::newbornFaceEdit(
            assets_, newbornFaces_, std::move(key), shape(made->parentA), shape(made->parentB), made->facePicks, baby.gender, baby.skinTone));
        look = ts2::scene::newbornLook(assets_, babyCatalog_.get(), baby);
    } else if (isMadeHuman(neighbor)) {
        // A human made from a template during play: its look drawn as Make New Character draws it.
        if (preparedSim_ && preparedSim_->neighbor == neighbor && preparedSim_->actor.rig) {
            look = std::move(preparedSim_->parts);
            prepared = std::move(preparedSim_->actor);
            prepared->animation = animations_.bound(prepared->rig, ts2::scene::standingIdle(assets_, look.age, look.species));
            preparedSim_.reset();
        } else {
            look = ts2::scene::madeSimLook(assets_, outfitCatalog_.get(), *madeLook(neighbor, *sim_->world().neighbor(neighbor)->madeAs), kEverydayOutfit);
        }
    } else {
        // A neighbor's character is the object type with its GUID, so an NPC without a character
        // file (the Grim Reaper) wears the age data its object's group holds.
        inUse.emplace(assets_, sim.group);
        fromObject = true;
        if (const auto data = ts2::scene::characterGroupAgeData(assets_, sim.group)) {
            look = ts2::scene::simLook(assets_, *data);
        }
    }
    for (const auto& problem : look.problems) {
        ts2::diag::warnOnce(std::format("Sim {}: {}", sim.id, problem));
    }
    if (look.parts.empty()) {
        return false;
    }
    ts2::scene::Actor actor = prepared ? std::move(*prepared)
                                       : objectMaterials_.sim(look, std::to_string(sim.id), lotFrame_, scene.groundLevel + sim.level - 1,
                                                              ts2::scene::standingIdle(assets_, look.age, look.species), scene,
                                                              freeSimInstances_);
    actor.object = static_cast<std::uint32_t>(sim.id);
    actor.simType = sim.definition.guid();
    actor.basePose = ts2::scene::standingPose(assets_, look.age, look.species);
    actor.lotFrame = lotFrame_;
    actor.floorHeight = scene.floorHeight;
    const auto slotNodes = [&](bool targeting) {
        return boneNodes(actor.rig.get(), fromObject ? ts2::scene::npcSlotBones(assets_, sim.definition.guid(), targeting) : slotBonesOf(sim, targeting));
    };
    actor.slotNodes = slotNodes(false);
    actor.targetNodes = slotNodes(true);
    shapeBody(actor, sim);
    keepSimParts(sim.id, actor, true);
    scene.actors.push_back(std::move(actor));
    return true;
}

// Checks a neighbor's outfits as Create New Object Instance makes its Sim. Changed age data is kept
// for the Sim's body and outfit changes and reaches the character file when the lot is saved, its
// old resource list kept as the game keeps it.
void LotLife::checkNeighborOutfits(std::int16_t neighbor) {
    constexpr std::uint32_t kMaternityOutfits = 0x6DD1D04B;  // Outfit_Maternity
    const auto file = lookFile(neighbor);
    const auto guid = sim_->world().neighborGuid(neighbor);
    if (!file || !guid) {
        return;
    }
    try {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
        const auto aged = agedData_.find(neighbor);
        const auto old = aged != agedData_.end() ? std::optional(aged->second) : ts2::scene::characterAgeData(assets_, *file);
        if (!old) {
            return;
        }
        ts2::scene::AgeData checked = *old;
        const auto maternityOutfits = outfitAgeData(kMaternityOutfits);
        const std::uint32_t age = ts2::propset::number(checked.properties, "age");
        const std::uint32_t gender = ts2::propset::number(checked.properties, "gender");
        const auto* maternity = ts2::scene::pickOutfit(maternityOutfits, age, gender, *guid);
        ts2::scene::checkNeighborOutfits(checked, outfitCatalog_.get(), lookRandom(), maternity, &hairFamilies_,
                                         [this](const auto& list) { return ts2::scene::listFound(assets_, list); });
        if (checked.properties == old->properties && checked.lists == old->lists) {
            return;
        }
        agedData_[neighbor] = std::move(checked);
        looksChanged_.insert(neighbor);
        outfitData_.erase(neighbor);
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("neighbor {}: its outfits can't be checked: {}", neighbor, ex.what()));
    }
}

// Builds the age data of `sim` for a new age as Age runs, and keeps it for the new body and the
// Sim's later outfit changes. Gives the keys of its part lists that hold a part.
std::optional<std::set<std::uint32_t>> LotLife::buildAgeData(const ts2::sim::SimObject& sim, std::uint32_t age) {
    const std::int16_t neighbor = sim_->world().neighborIdOf(sim);
    auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
    const bool noFile = !file || (madePet(neighbor) && changedCharacter(neighbor) == nullptr);
    if (noFile && neighbor != 0 && makeFileToGrow(neighbor)) {
        file = lookFile(neighbor);
    }
    if (!file) {
        ts2::diag::warnOnce("Age: a Sim without a character file keeps its body");
        return std::nullopt;
    }
    try {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
        const auto aged = agedData_.find(neighbor);
        const auto old = aged != agedData_.end() ? std::optional(aged->second) : ts2::scene::characterAgeData(assets_, *file);
        if (!old) {
            return std::nullopt;
        }
        auto own = ownParts(neighbor, *file);
        const auto hasAge = [&] { return std::ranges::any_of(own, [&](const auto& part) { return part.age == age; }); };
        NewParts added = NewParts::None;
        if (!hasAge()) {
            try {
                added = addPartsOfAge(neighbor, age, *old);
            } catch (const std::exception& ex) {
                ts2::diag::warning(std::format("Age: Sim {} gets no parts of its new age: {}", sim.id, ex.what()));
            }
        }
        if (added != NewParts::None) {
            own = ownParts(neighbor, *file);
        }
        constexpr std::uint32_t kHuman = 1;
        const bool pet = ts2::propset::number(old->properties, "species") > kHuman;
        std::optional<ts2::scene::AgeData> made;
        if (pet && added == NewParts::Rebuilt) {
            const auto grown = lookFile(neighbor).value_or(*file);
            const ts2::scene::Assets::CharacterInUse grownInUse(assets_, grown);
            made = ts2::scene::characterAgeData(assets_, grown);
        } else {
            made = ts2::scene::ageUp(*old, age, own, outfitCatalog_.get(), lookRandom());
        }
        if (made && !pet && added == NewParts::Rebuilt) {
            // The game lists a rebuilt face in all outfits but these, and empties two it doesn't use.
            constexpr std::uint32_t kFacePart = 2, kNoFace = 0xC80, kUnused = 0x6;
            std::erase_if(made->lists, [](const auto& list) {
                const std::uint32_t category = list.first >> 16;
                return (category & kUnused) != 0 || ((list.first & 0xFFFF) == kFacePart && (category & kNoFace) != 0);
            });
        }
        if (!made) {
            ts2::diag::warnOnce(std::format("Age: Sim {} keeps its body, as its file has no parts to grow up with", sim.id));
            return std::nullopt;
        }
        if (!hasAge()) {
            ts2::diag::warnOnce(std::format("Age: Sim {} keeps its old face, as its file has none of its new age and none could be built", sim.id));
        }
        std::set<std::uint32_t> filled;
        for (const auto& [key, parts] : made->lists) {
            if (!parts.empty()) {
                filled.insert(key);
            }
        }
        agedData_[neighbor] = std::move(*made);
        // The new age data reaches the character file when the lot is saved, as the game's does.
        looksChanged_.insert(neighbor);
        // The working copy is dropped, as Age drops it, and made again from the new age data.
        outfitData_.erase(neighbor);
        return filled;
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("Sim {}: its new age can't be built: {}", sim.id, ex.what()));
        return std::nullopt;
    }
}

std::vector<ts2::scene::AgeData> LotLife::outfitAgeData(std::uint32_t guid, std::optional<std::uint32_t> only) {
    constexpr std::uint32_t kAgeData = 0xAC598EAC;
    std::vector<ts2::scene::AgeData> outfits;
    const auto* type = sim_->code().objectType(guid);
    if (type == nullptr) {
        return outfits;
    }
    // Each age data's parts are named by the reference list of the same instance.
    std::map<std::uint32_t, std::vector<std::uint8_t>> references;
    for (auto& [instance, bytes] : sim_->code().groupResources(ts2::reflist::kType, type->group)) {
        references[instance] = std::move(bytes);
    }
    for (const auto& [instance, bytes] : sim_->code().groupResources(kAgeData, type->group)) {
        if (only && instance != *only) {
            continue;
        }
        try {
            const auto refs = references.find(instance);
            outfits.push_back(ts2::scene::readAgeData(ts2::propset::parse(bytes), refs != references.end()
                                                                                     ? ts2::reflist::parse(refs->second)
                                                                                     : std::vector<ts2::scenegraph::Link>{}));
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::format("an outfit of 0x{:08X} can't be read: {}", guid, ex.what()));
        }
    }
    return outfits;
}

// Change Outfit's work on a Sim's working copy of its age data. The copy is made from the Sim's own
// age data at the Sim's first outfit change (the game makes it as the Sim loads) or when asked anew.
// A Sim made since the lot loaded has no character file yet, and its made look's age data is its own.
// A source's age data is listed in instance order, though the game lists it package by package in
// each package's own order (PR-63).
std::optional<ts2::sim::World::BuiltOutfit> LotLife::buildOutfit(const ts2::sim::SimObject& sim,
                                                                 const ts2::sim::World::OutfitBuildRequest& request) {
    const std::int16_t neighbor = sim_->world().neighborIdOf(sim);
    const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
    const auto made = !file ? madeLooks_.find(neighbor) : madeLooks_.end();
    const bool isMade = made != madeLooks_.end();
    const bool fromObject = !file && !isMade && looksFromObject(sim);
    if (!file && !isMade && !fromObject) {
        return std::nullopt;
    }
    try {
        auto working = outfitData_.find(neighbor);
        if (isMade && (working == outfitData_.end() || request.renew)) {
            working = outfitData_.insert_or_assign(neighbor, ts2::scene::workingCopy(made->second.data)).first;
        } else if (working == outfitData_.end() || request.renew) {
            std::optional<ts2::scene::Assets::CharacterInUse> inUse;
            if (fromObject) {
                inUse.emplace(assets_, sim.group);
            } else {
                inUse.emplace(assets_, *file);
            }
            const auto aged = agedData_.find(neighbor);
            auto own = aged != agedData_.end() ? std::optional(aged->second)
                       : fromObject            ? ts2::scene::characterGroupAgeData(assets_, sim.group)
                                               : ts2::scene::characterAgeData(assets_, *file);
            if (!own) {
                return std::nullopt;
            }
            working = outfitData_.insert_or_assign(neighbor, ts2::scene::workingCopy(std::move(*own))).first;
        }
        ts2::scene::AgeData& data = working->second;
        ts2::sim::World::BuiltOutfit built;
        if (request.sourceGuid != 0 && (request.sourceGuid & 0x7FFF) == request.sourceGuid) {
            // A small number is one of the lot's work outfits. It is worn when it suits the Sim.
            const auto& outfits = sim_->world().lotOutfits();
            if (const auto numbered = outfits.find(request.sourceGuid); numbered != outfits.end()) {
                const ts2::scene::AgeData outfit = ts2::scene::readAgeData(numbered->second.properties, numbered->second.references);
                const auto suits = [&](const char* property) {
                    const std::uint32_t madeFor = ts2::propset::number(outfit.properties, property);
                    return madeFor == 0 || (madeFor & ts2::propset::number(data.properties, property)) != 0;
                };
                if (suits("age") && suits("gender")) {
                    for (const auto& problem : ts2::scene::putOn(data, outfit, outfitCatalog_.get())) {
                        ts2::diag::warnOnce(std::format("a work outfit: {}", problem));
                    }
                    built.sourceFound = true;
                }
            }
        } else if (request.sourceGuid != 0) {
            // The Sim's own type gives its age data as last saved, with the outfits planned or changed
            // since it loaded, as the game stores a Sim's changed age data back among its resources.
            const bool own = request.sourceGuid == sim.definition.guid();
            const auto aged = own ? agedData_.find(neighbor) : agedData_.end();
            std::vector<ts2::scene::AgeData> outfits;
            if (aged != agedData_.end()) {
                outfits.push_back(aged->second);
            } else if (own && isMade) {
                outfits.push_back(made->second.data);
            } else {
                outfits = outfitAgeData(request.sourceGuid);
            }
            const std::uint32_t age = ts2::propset::number(data.properties, "age");
            const std::uint32_t gender = ts2::propset::number(data.properties, "gender");
            if (const auto* outfit = ts2::scene::pickOutfit(outfits, age, gender, sim.definition.guid())) {
                for (const auto& problem : ts2::scene::putOn(data, *outfit, outfitCatalog_.get())) {
                    ts2::diag::warnOnce(std::format("Change Outfit: {}", problem));
                }
                built.sourceFound = true;
            }
        }
        if (request.commit && isMade) {
            made->second.data = data;
        } else if (request.commit) {
            agedData_[neighbor] = data;
        }
        for (const auto& [key, parts] : data.lists) {
            if (!parts.empty()) {
                built.lists.insert(key);
            }
        }
        return built;
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("Sim {}: its outfit can't be built: {}", sim.id, ex.what()));
        return std::nullopt;
    }
}

void LotLife::dressFromSource(std::int16_t id) {
    constexpr std::size_t kCurrentOutfit = 0x08, kWorkOutfit = 0x69, kSourceGuidLow = 0x77, kSourceGuidHigh = 0x78;
    auto* sim = sim_->world().find(id);
    if (sim == nullptr || !sim->isPerson() || sim->personData.size() <= kSourceGuidHigh) {
        return;
    }
    std::uint32_t guid = static_cast<std::uint16_t>(sim->personData[kSourceGuidLow]) |
                         static_cast<std::uint32_t>(static_cast<std::uint16_t>(sim->personData[kSourceGuidHigh])) << 16;
    if (guid == 0) {
        guid = static_cast<std::uint32_t>(std::int32_t{sim->personData[kWorkOutfit]});
    }
    if (guid == 0) {
        // A Sim saved in another outfit of its own, as one in the bath or shower is, wears it again.
        const ts2::sim::SimObject::OutfitChange saved{sim->personData[kCurrentOutfit], std::nullopt};
        if (saved.categoryFlag() != kEverydayOutfit) {
            sim->outfitChange = saved;
        }
        return;
    }
    if (const auto built = buildOutfit(*sim, {guid, false, false}); built && built->sourceFound) {
        sim->outfitChange = ts2::sim::SimObject::OutfitChange{sim->personData[kCurrentOutfit], guid};
    }
}

// A drawn Sim gets a body built on another skeleton. Its animations start anew.
void LotLife::wearNewBody(ts2::scene::Scene& scene, ts2::scene::Actor& actor, ts2::scene::Actor built, const ts2::scene::SimLook& look,
                          const std::vector<std::string>& slotBones, const std::vector<std::string>& targetBones) {
    for (const auto& s : actor.skinned) {
        freeSimInstance(scene, s.instance);
    }
    // What the Sim holds stays at the same bone of the new skeleton.
    for (auto& h : actor.held) {
        const auto& nodes = actor.rig->nodes;
        h.node = h.node >= 0 && static_cast<std::size_t>(h.node) < nodes.size() ? built.rig->find(nodes[static_cast<std::size_t>(h.node)].name) : -1;
    }
    actor.age = built.age;
    actor.gender = built.gender;
    actor.species = built.species;
    actor.shoe = built.shoe;
    actor.rig = built.rig;
    if (const auto* sim = sim_->world().find(static_cast<std::int16_t>(actor.object)); sim != nullptr && sim->isPerson()) {
        shapeBody(actor, *sim);
    }
    stretchedFrom_.erase(static_cast<std::int16_t>(actor.object));
    actor.animation = built.animation;
    actor.clips.clear();
    actor.savedJoints.clear();
    actor.skinned = std::move(built.skinned);
    actor.basePose = ts2::scene::standingPose(assets_, look.age, look.species);
    actor.slotNodes = boneNodes(actor.rig.get(), slotBones);
    actor.targetNodes = boneNodes(actor.rig.get(), targetBones);
    keepSimParts(static_cast<std::int16_t>(actor.object), actor, false);
    ownAnimations_.erase(actor.object);
}

void LotLife::setMadeLook(std::int16_t neighbor, ts2::scene::MadeLook look) {
    madeLooks_.insert_or_assign(neighbor, std::move(look));
}

void LotLife::setMadeCategory(std::int16_t neighbor, std::optional<std::uint32_t> category) {
    if (category) {
        madeCategories_.insert_or_assign(neighbor, *category);
    } else {
        madeCategories_.erase(neighbor);
    }
}

void LotLife::prepareMadeSim(ts2::scene::Scene& scene, ts2::scene::MadeLook look) {
    if (preparedSim_) {
        for (const auto& s : preparedSim_->actor.skinned) {
            freeSimInstance(scene, s.instance);
        }
    }
    ObjectMaterials::OutfitJob job;
    job.id = ++outfitsAsked_;
    job.name = std::format("made {}", job.id);
    job.at = lotFrame_;
    job.level = scene.groundLevel;
    job.look = [&assets = assets_, look, catalog = outfitCatalog_] {
        return ts2::scene::madeSimLook(assets, catalog.get(), look, kEverydayOutfit);
    };
    preparedSim_ = PreparedSim{job.id, std::move(look), 0, false, {}, {}};
    objectMaterials_.dressLater(std::move(job));
}

void LotLife::givePreparedSim(std::int16_t neighbor) {
    if (preparedSim_) {
        preparedSim_->neighbor = neighbor;
        setMadeLook(neighbor, preparedSim_->look);
    }
}

// A prepared body the worker has built. One replaced since is let go.
bool LotLife::keepPreparedSim(ts2::scene::Scene& scene, ObjectMaterials::DressedSim& dressed) {
    if (dressed.sim != 0) {
        return false;
    }
    if (!preparedSim_ || preparedSim_->job != dressed.id) {
        for (const auto& s : dressed.actor.skinned) {
            freeSimInstance(scene, s.instance);
        }
        return true;
    }
    if (!dressed.error.empty()) {
        ts2::diag::warning("a Sim's body can't be prepared: " + dressed.error);
    }
    preparedSim_->built = true;
    preparedSim_->parts = std::move(dressed.look);
    preparedSim_->actor = std::move(dressed.actor);
    return true;
}

void LotLife::remakeSim(const ts2::scene::Scene& scene, std::int16_t id) {
    const auto* sim = sim_->world().find(id);
    const auto actor = std::ranges::find(scene.actors, static_cast<std::uint32_t>(id), &ts2::scene::Actor::object);
    if (sim == nullptr || !sim->isPerson() || actor == scene.actors.end()) {
        remadeSims_.push_back(id);
        return;
    }
    dressMadeSim(scene, *actor, *sim);
}

void LotLife::dressMadeSim(const ts2::scene::Scene& scene, const ts2::scene::Actor& actor, const ts2::sim::SimObject& sim) {
    constexpr std::size_t kCurrentOutfit = 0x08;
    const auto made = madeLooks_.find(sim_->world().neighborIdOf(sim));
    if (made == madeLooks_.end()) {
        remadeSims_.push_back(sim.id);
        return;
    }
    ObjectMaterials::OutfitJob job;
    job.sim = sim.id;
    job.id = ++outfitsAsked_;
    job.name = std::to_string(sim.id);
    job.at = actor.place;
    job.level = scene.groundLevel + sim.level - 1;
    latestOutfit_[sim.id] = job.id;
    const auto shown = madeCategories_.find(made->first);
    const auto category = shown != madeCategories_.end()
                              ? shown->second
                              : ts2::sim::SimObject::OutfitChange{sim.personData[kCurrentOutfit], std::nullopt}.categoryFlag();
    // Its outfits as last changed, kept or not.
    ts2::scene::MadeLook look = made->second;
    if (const auto working = outfitData_.find(made->first); working != outfitData_.end()) {
        look.data = working->second;
    }
    job.look = [&assets = assets_, look = std::move(look), catalog = outfitCatalog_, category] {
        return ts2::scene::madeSimLook(assets, catalog.get(), look, category);
    };
    objectMaterials_.dressLater(std::move(job));
}

std::optional<std::int16_t> LotLife::takeRemadeSim() {
    if (remadeSims_.empty()) {
        return std::nullopt;
    }
    const std::int16_t sim = remadeSims_.front();
    remadeSims_.erase(remadeSims_.begin());
    return sim;
}

std::vector<std::string> LotLife::slotBonesOf(const ts2::sim::SimObject& sim, bool targeting) {
    constexpr std::size_t kTemplateGuid1 = 0x46, kTemplateGuid2 = 0x47;
    const std::int16_t neighbor = sim_->world().neighborIdOf(sim);
    if (const auto saved = neighbor != 0 ? sim_->characterFile(neighbor) : std::nullopt) {
        return ts2::scene::simSlotBones(assets_, *saved, targeting);
    }
    return ts2::scene::npcSlotBones(assets_,
                                    static_cast<std::uint32_t>(sim.definition.field(kTemplateGuid1)) |
                                        static_cast<std::uint32_t>(sim.definition.field(kTemplateGuid2)) << 16,
                                    targeting);
}

// A Sim that Age made older gets the new age's body at once, built from the age data Age made, on
// the new age's skeleton, wearing its current outfit. Its animations stop, as the game stops them.
void LotLife::buildNewAges(ts2::scene::Scene& scene) {
    constexpr std::size_t kCurrentOutfit = 0x08;
    auto& world = sim_->world();
    for (auto& actor : scene.actors) {
        auto* sim = actor.object != 0 && actor.object <= static_cast<std::uint32_t>(INT16_MAX)
                        ? world.find(static_cast<std::int16_t>(actor.object))
                        : nullptr;
        if (sim == nullptr || !sim->newAge) {
            continue;
        }
        sim->newAge.reset();
        const std::int16_t neighbor = world.neighborIdOf(*sim);
        const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
        const auto made = agedData_.find(neighbor);
        if (!file || !actor.rig || made == agedData_.end()) {
            continue;
        }
        try {
            const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
            const auto category = ts2::sim::SimObject::OutfitChange{sim->personData[kCurrentOutfit], std::nullopt}.categoryFlag();
            const ts2::scene::SimLook look = ts2::scene::simLook(assets_, made->second, category);
            for (const auto& problem : look.problems) {
                ts2::diag::warnOnce(std::format("Sim {}: {}", sim->id, problem));
            }
            if (look.parts.empty()) {
                continue;
            }
            ts2::scene::Actor built = objectMaterials_.sim(look, std::to_string(sim->id), actor.place, scene.groundLevel + sim->level - 1,
                                                           ts2::scene::standingIdle(assets_, look.age, look.species), scene, freeSimInstances_);
            if (!built.rig) {
                for (const auto& s : built.skinned) {
                    freeSimInstance(scene, s.instance);
                }
                continue;
            }
            sim->wornOutfit = sim->personData[kCurrentOutfit];
            wearNewBody(scene, actor, std::move(built), look, slotBonesOf(*sim, false), slotBonesOf(*sim, true));
            // Drops an outfit still being made for the old age.
            latestOutfit_.erase(sim->id);
            if (std::ranges::find(stalePortraits_, sim->id) == stalePortraits_.end()) {
                stalePortraits_.push_back(sim->id);
            }
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::format("Sim {} keeps its body: its new age can't be built: {}", sim->id, ex.what()));
        }
    }
}

bool LotLife::lookPending(const ts2::sim::SimObject& sim) const {
    return sim.outfitChange || !sim.lookToggles.empty() || !sim.skinChanges.empty() || redressing(sim.id);
}

std::optional<std::int16_t> LotLife::takeStalePortrait() {
    auto& world = sim_->world();
    for (const std::uint32_t guid : world.takeNewPictures()) {
        const auto* sim = world.nextAfter(0, [&](const ts2::sim::SimObject& o) { return o.isPerson() && o.definition.guid() == guid; });
        if (sim != nullptr && std::ranges::find(stalePortraits_, sim->id) == stalePortraits_.end()) {
            stalePortraits_.push_back(sim->id);
        }
    }
    if (stalePortraits_.empty()) {
        return std::nullopt;
    }
    const std::int16_t sim = stalePortraits_.front();
    stalePortraits_.erase(stalePortraits_.begin());
    return sim;
}

// A Sim that Change Outfit dressed wears the new outfit once it is made. Only its parts change: its
// rig, clips and place stay, as the game keeps the skeleton and the animations playing. The outfit
// comes from the Sim's working copy of its age data, else its character file or, for a Sim whose
// look is in the game's object files, its object's age data. A Sim with none keeps what it wears.
// The outfit is made on the outfit worker, so the game's thread never waits for its textures and
// models. The Sim wears what it had until then, a few frames. A newer outfit for the same Sim
// replaces one not worn yet.
void LotLife::wearChangedOutfits(ts2::scene::Scene& scene) {
    auto& world = sim_->world();
    for (auto& actor : scene.actors) {
        auto* sim = actor.object != 0 && actor.object <= static_cast<std::uint32_t>(INT16_MAX)
                        ? world.find(static_cast<std::int16_t>(actor.object))
                        : nullptr;
        if (sim == nullptr || !sim->outfitChange) {
            continue;
        }
        const std::uint32_t category = sim->outfitChange->categoryFlag();
        sim->wornOutfit = sim->outfitChange->category;
        sim->outfitChange.reset();
        const std::int16_t neighbor = world.neighborIdOf(*sim);
        const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
        if (!file && actor.rig && madeLooks_.contains(neighbor)) {
            dressMadeSim(scene, actor, *sim);
            continue;
        }
        const bool fromObject = !file && looksFromObject(*sim);
        if ((!file && !fromObject) || !actor.rig) {
            ts2::diag::warnOnce("Change Outfit: a Sim without a character file keeps what it wears");
            continue;
        }
        ObjectMaterials::OutfitJob job;
        job.sim = sim->id;
        job.id = ++outfitsAsked_;
        job.name = std::to_string(sim->id);
        job.at = actor.place;
        job.level = scene.groundLevel + sim->level - 1;
        latestOutfit_[sim->id] = job.id;
        std::optional<ts2::scene::AgeData> data;
        if (const auto working = outfitData_.find(neighbor); working != outfitData_.end()) {
            data = working->second;
        } else if (const auto aged = agedData_.find(neighbor); aged != agedData_.end()) {
            data = aged->second;
        }
        std::optional<PickedFace> face;
        if (const auto picked = pickedFaces_.find(neighbor); picked != pickedFaces_.end()) {
            face = picked->second;
        }
        if (file) {
            job.characterFile = *file;
        } else {
            job.characterGroup = sim->group;
            if (!data) {
                const ts2::scene::Assets::CharacterInUse inUse(assets_, sim->group);
                data = ts2::scene::characterGroupAgeData(assets_, sim->group);
            }
            if (!data) {
                latestOutfit_.erase(sim->id);
                continue;
            }
        }
        job.look = [&assets = assets_, file = job.characterFile, category, data = std::move(data), face = std::move(face), catalog = outfitCatalog_] {
            ts2::scene::SimLook look = data ? ts2::scene::simLook(assets, *data, category) : ts2::scene::simLook(assets, file, category);
            if (face) {
                wearFaceOn(assets, catalog.get(), look, *face);
            }
            return look;
        };
        objectMaterials_.dressLater(std::move(job));
    }
    while (auto dressed = objectMaterials_.takeDressed(scene, freeSimInstances_)) {
        if (!keepPreparedSim(scene, *dressed)) {
            wearDressed(scene, *dressed);
        }
    }
}

void LotLife::stretchSkeleton(ts2::scene::Scene& scene, std::int16_t sim, float stretch) {
    const auto actor = std::ranges::find(scene.actors, static_cast<std::uint32_t>(sim), &ts2::scene::Actor::object);
    if (sim != 0 && actor != scene.actors.end() && actor->rig) {
        stretchedFrom_.try_emplace(sim, actor->rig->stretch);
        actor->rig = std::make_shared<ts2::scene::Rig>(ts2::scene::stretched(*actor->rig, stretch));
        ownAnimations_[actor->object].litLevel = -1;
    }
}

void LotLife::wearDressed(ts2::scene::Scene& scene, ObjectMaterials::DressedSim& dressed) {
    // A rig the stretchSkeleton cheat sized still wears the outfits made for its own size.
    const auto sized = stretchedFrom_.find(dressed.sim);
    const auto sameRig = [&](const ts2::scene::Rig& a, const ts2::scene::Rig& b) {
        return a.stretch == (sized != stretchedFrom_.end() ? sized->second : b.stretch) && std::ranges::equal(a.nodes, b.nodes, [](const auto& x, const auto& y) {
                   return x.name == y.name && x.parent == y.parent;
               });
    };
    const auto actor = std::find_if(scene.actors.begin(), scene.actors.end(),
                                    [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(dressed.sim); });
    const auto* sim = sim_->world().find(dressed.sim);
    const auto latest = latestOutfit_.find(dressed.sim);
    const bool current = latest != latestOutfit_.end() && latest->second == dressed.id;
    if (current) {
        latestOutfit_.erase(latest);
    }
    const auto made = sim != nullptr ? madeLooks_.find(sim_->world().neighborIdOf(*sim)) : madeLooks_.end();
    if (current && (made != madeLooks_.end() || remakingPets_.erase(dressed.sim) > 0)) {
        remadeSims_.push_back(dressed.sim);
    }
    if (!dressed.error.empty()) {
        ts2::diag::warning(std::format("Sim {} keeps what it wears: the outfit can't be read: {}", dressed.sim, dressed.error));
        return;
    }
    for (const auto& problem : dressed.look.problems) {
        ts2::diag::warnOnce(std::format("Sim {}: {}", dressed.sim, problem));
    }
    // An outfit the Sim no longer wears next, or one for a Sim gone, is not put on.
    if (!current || actor == scene.actors.end() || sim == nullptr || !actor->rig) {
        for (const auto& s : dressed.actor.skinned) {
            freeSimInstance(scene, s.instance);
        }
        return;
    }
    if (dressed.look.parts.empty()) {
        return;
    }
    // The parts were placed where the Sim stood when the outfit was asked for.
    for (const auto& s : dressed.actor.skinned) {
        scene.instances[s.instance].transform = actor->place;
        scene.instances[s.instance].level = scene.groundLevel + sim->level - 1;
    }
    // The parts' skin follows the new rig's nodes, so they fit only a rig made the same way.
    const bool fits = dressed.actor.rig && sameRig(*dressed.actor.rig, *actor->rig);
    if (!fits && made != madeLooks_.end() && dressed.actor.rig) {
        wearNewBody(scene, *actor, std::move(dressed.actor), dressed.look, slotBonesOf(*sim, false), slotBonesOf(*sim, true));
        return;
    }
    if (fits) {
        actor->age = dressed.actor.age;
        actor->gender = dressed.actor.gender;
        actor->species = dressed.actor.species;
        actor->shoe = dressed.actor.shoe;
    }
    auto& gone = fits ? actor->skinned : dressed.actor.skinned;
    for (const auto& s : gone) {
        freeSimInstance(scene, s.instance);
    }
    if (!fits) {
        ts2::diag::warnOnce("Change Outfit: an outfit on another skeleton isn't worn yet (PR-62)");
        return;
    }
    actor->skinned = std::move(dressed.actor.skinned);
    // The new parts set their joints on the skeleton as it is. Joints they don't name keep
    // what the outfit before gave them, as the game keeps its skeleton through a change.
    auto rig = std::make_shared<ts2::scene::Rig>(*actor->rig);
    ts2::scene::wearPartJoints(*rig, dressed.look);
    actor->rig = std::move(rig);
    shapeBody(*actor, *sim);
    keepSimParts(dressed.sim, *actor, false);
    // The new parts are lit where the Sim stands as it is posed next.
    ownAnimations_[actor->object].litLevel = -1;
}

// The Sim builder's hair search for the appearance editor (UI-63): the clothing bins' hairs for the
// Sim's age, gender and species in its everyday outfit and its own hair colour, hidden parts left out.
LotLife::AppearanceHairs LotLife::appearanceHairs(std::int16_t simId) {
    const ts2::sim::SimObject* sim = sim_->world().find(simId);
    const std::int16_t neighbor = sim != nullptr ? sim_->world().neighborIdOf(*sim) : 0;
    const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
    if (!file) {
        return {};
    }
    std::optional<ts2::scene::AgeData> data;
    try {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
        const auto aged = agedData_.find(neighbor);
        data = aged != agedData_.end() ? std::optional(aged->second) : ts2::scene::characterAgeData(assets_, *file);
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Change Appearance: a character file that can't be read offers no hairs: ") + ex.what());
        return {};
    }
    if (!data) {
        return {};
    }
    const auto& p = data->properties;
    AppearanceHairs out;
    out.neighbor = neighbor;
    out.age = ts2::propset::number(p, "age");
    out.gender = ts2::propset::number(p, "gender") == 1 ? 1 : 2;
    // The age data keeps species as a flag, 1 human, and an old file's 0 is human too.
    const std::uint32_t species = ts2::propset::number(p, "species");
    out.species = species != 0 ? species : 1;
    if (const auto it = p.find("haircolor"); it != p.end()) {
        out.tone = it->second;
    }
    if (const auto it = p.find("skincolor"); it != p.end()) {
        out.skin = it->second;
    }
    out.hairs = appearanceHairs(out, out.tone, false);
    out.slots = ts2::scene::hairSlots(*data);
    out.data = std::move(*data);
    out.characterFile = *file;
    constexpr std::size_t kFamily = 0x3D;
    const auto person = personData(simId);
    out.family = kFamily < person.size() ? static_cast<std::uint32_t>(static_cast<std::uint16_t>(person[kFamily])) : 0;
    return out;
}

std::string LotLife::hairTone(const ts2::scenegraph::Link& hair) {
    const auto* part = ts2::scene::findPart(outfitCatalog_.get(), hair);
    return part != nullptr ? part->hairTone : std::string();
}

bool LotLife::downloadedPart(const ts2::scenegraph::Link& part) {
    const auto* found = ts2::scene::findPart(outfitCatalog_.get(), part);
    return found != nullptr && found->downloaded;
}

namespace {

std::filesystem::path deletableFile(const ts2::scene::OutfitCatalog& catalog, const ts2::scene::CatalogPart& part) {
    if (part.download == 0 || part.download > catalog.downloads.size()) {
        return {};
    }
    const auto& file = catalog.downloads[part.download - 1];
    return file.filename() == kSewnOutfits ? std::filesystem::path{} : file;
}

std::filesystem::path deletableFamily(const ts2::scene::OutfitCatalog& catalog, const std::vector<ts2::scene::CatalogPart>& parts,
                                      const std::string& family) {
    for (const auto& p : parts) {
        if (p.family == family) {
            if (auto file = deletableFile(catalog, p); !file.empty()) {
                return file;
            }
        }
    }
    return {};
}

} // namespace

std::filesystem::path LotLife::deletablePackage(const ts2::scenegraph::Link& part) {
    const auto& catalog = outfitCatalog_.get();
    const auto* found = ts2::scene::findPart(catalog, part);
    return found != nullptr ? deletableFile(catalog, *found) : std::filesystem::path{};
}

std::filesystem::path LotLife::deletableOverlay(const std::string& family) {
    return deletableFamily(outfitCatalog_.get(), outfitCatalog_.get().faceOverlays, family);
}

std::filesystem::path LotLife::deletableSkin(const std::string& family) {
    return deletableFamily(outfitCatalog_.get(), outfitCatalog_.get().skinTones, family);
}

std::vector<ts2::scene::CatalogPart> LotLife::dropDownload(const std::filesystem::path& package) {
    ts2::scene::OutfitCatalog without = outfitCatalog_.get();
    auto dropped = ts2::scene::dropDownload(without, package);
    if (dropped.empty()) {
        return dropped;
    }
    // Every list kept from the catalog points into it.
    clothing_.reset();
    cosmetics_.reset();
    collectionJewelry_.reset();
    cosmeticNames_.clear();
    cosmeticIcons_.clear();
    hairFamilies_.found.clear();
    olderCatalogs_.clear();
    std::promise<ts2::scene::OutfitCatalog> ready;
    ready.set_value(std::move(without));
    outfitCatalog_ = ready.get_future().share();
    return dropped;
}

std::optional<ts2::scenegraph::Link> LotLife::outfitHair(const AppearanceHairs& sim, const ts2::scenegraph::Link& hair, std::uint32_t category,
                                                         const std::string& tone, bool customTones) {
    return ts2::scene::outfitHair(outfitCatalog_.get(), sim.data, hair, category, tone, customTones);
}

// The Sim's own age data and, when it has one, the working copy Change Outfit dresses it from both
// take the hairs, as the game's OK writes the age data the Sim is dressed from.
void LotLife::wearAppearanceHairs(std::int16_t simId, const ts2::scene::HairSlots& slots, const std::string& tone) {
    constexpr std::size_t kCurrentOutfit = 0x08;
    ts2::sim::SimObject* sim = sim_->world().find(simId);
    const std::int16_t neighbor = sim != nullptr ? sim_->world().neighborIdOf(*sim) : 0;
    const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
    if (!file) {
        return;
    }
    try {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
        auto aged = agedData_.find(neighbor);
        if (aged == agedData_.end()) {
            auto own = ts2::scene::characterAgeData(assets_, *file);
            if (!own) {
                return;
            }
            aged = agedData_.insert_or_assign(neighbor, std::move(*own)).first;
        }
        ts2::scene::wearHairs(aged->second, outfitCatalog_.get(), slots, tone, &hairFamilies_);
        looksChanged_.insert(neighbor);
        looksRebuilt_.insert(neighbor);
        if (const auto working = outfitData_.find(neighbor); working != outfitData_.end()) {
            ts2::scene::wearHairs(working->second, outfitCatalog_.get(), slots, tone, &hairFamilies_);
        }
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("Sim {} keeps its hair: its age data can't be read: {}", simId, ex.what()));
        return;
    }
    if (sim->personData.size() > kCurrentOutfit) {
        sim->outfitChange = ts2::sim::SimObject::OutfitChange{sim->personData[kCurrentOutfit], std::nullopt};
    }
}

ts2::scene::OutfitRack LotLife::outfitRack(const AppearanceHairs& sim, std::uint32_t category) {
    return ts2::scene::outfitRack(outfitCatalog_.get(), sim_->world().familyWardrobe(sim.family), sim.data, category);
}

std::uint32_t LotLife::pieceParts(const ts2::scenegraph::Link& piece) {
    const auto* part = ts2::scene::findPart(outfitCatalog_.get(), piece);
    return part != nullptr ? part->parts : 0;
}

ts2::scene::OutfitRack LotLife::shopRack(const AppearanceHairs& sim, std::uint32_t category, bool withWorn) {
    constexpr std::uint32_t kTop = 0x04, kBody = 0x08, kBottom = 0x10;
    const auto wears = [&](const ts2::scenegraph::Link& piece) {
        return std::ranges::any_of(std::array{kTop, kBody, kBottom}, [&](std::uint32_t part) {
            const auto list = sim.data.lists.find(category << 16 | part);
            return list != sim.data.lists.end() && !list->second.empty() && list->second.front() == piece;
        });
    };
    ts2::scene::OutfitRack rack;
    for (const auto& piece : clothingPieces(sim, kTop | kBody | kBottom, category)) {
        const std::uint32_t parts = pieceParts(piece);
        if (parts != 0 && (withWorn || !wears(piece))) {
            auto& tab = (parts & kTop) != 0 ? rack.tops : (parts & kBottom) != 0 ? rack.bottoms : rack.bodies;
            tab.push_back(piece);
        }
    }
    return rack;
}

LotLife::ShopClothes LotLife::shopClothes(std::uint32_t age, std::uint32_t gender, std::uint32_t species, std::uint32_t category) {
    constexpr std::uint32_t kTop = 0x04, kBody = 0x08, kBottom = 0x10, kStartingFlag = 0x04;
    AppearanceHairs sim;
    sim.age = age;
    sim.gender = gender;
    sim.species = species;
    ShopClothes clothes;
    for (const auto& piece : clothingPieces(sim, kTop | kBody | kBottom, category)) {
        const auto* part = ts2::scene::findPart(outfitCatalog_.get(), piece);
        if (part == nullptr) {
            continue;
        }
        auto* tab = part->parts == kTop ? &clothes.rack.tops : part->parts == kBottom ? &clothes.rack.bottoms : part->parts == kBody ? &clothes.rack.bodies : nullptr;
        if (tab != nullptr) {
            tab->push_back(piece);
            if ((part->flags & kStartingFlag) != 0) {
                clothes.starting.push_back(piece);
            }
        }
    }
    return clothes;
}

bool LotLife::cartMakesOutfits(std::uint32_t family, std::uint32_t category, const std::vector<ts2::scenegraph::Link>& cart) {
    return ts2::scene::cartMakesOutfits(outfitCatalog_.get(), sim_->world().familyWardrobe(family), cart, category);
}

std::optional<ts2::scenegraph::Link> LotLife::shopViewHair(const AppearanceHairs& sim, std::uint32_t age, std::uint32_t gender,
                                                           std::uint32_t category) {
    constexpr std::uint32_t kHair = 0x01;
    const auto worn = sim.data.lists.find(category << 16 | kHair);
    if (worn == sim.data.lists.end() || worn->second.empty()) {
        return std::nullopt;
    }
    ts2::scene::AgeData other = sim.data;
    other.properties["age"] = std::to_string(age);
    other.properties["gender"] = std::to_string(gender);
    return ts2::scene::outfitHair(outfitCatalog_.get(), other, worn->second.back(), category, sim.tone, false);
}

std::vector<LotLife::ShopJewelry> LotLife::shopJewelry(std::int16_t neighborhoodType) {
    constexpr std::int16_t kFarEast = 5, kMountains = 6, kTropics = 7;
    constexpr std::uint32_t kMeshOverlay = 0x0C1FE246, kJewelry = 8, kHuman = 1, kHidden = 1;
    const char* local = neighborhoodType == kFarEast     ? "EP6 - Far East"
                        : neighborhoodType == kMountains ? "EP6 - Mountain"
                        : neighborhoodType == kTropics   ? "EP6 - Tropical"
                                                         : nullptr;
    std::vector<ShopJewelry> jewelry;
    for (const char* collection : {"EP6 - Non Vacation", local}) {
        if (collection == nullptr) {
            continue;
        }
        for (const auto* o : ts2::scene::namedCollectionOverlays(catalogBins_.get(), outfitCatalog_.get(), collection)) {
            if (o->key.type == kMeshOverlay && o->subtype == kJewelry && (o->species & kHuman) != 0 && (o->flags & kHidden) == 0) {
                jewelry.push_back({o->key, o->age, o->gender, o->bin, o->family});
            }
        }
    }
    return jewelry;
}

std::vector<LotLife::ShopCollar> LotLife::shopCollars() {
    constexpr std::uint32_t kMeshOverlay = 0x0C1FE246, kCollar = 5, kPets = 0xE, kHidden = 1;
    std::vector<ShopCollar> collars;
    for (const auto& o : outfitCatalog_.get().faceOverlays) {
        if (o.key.type == kMeshOverlay && o.subtype == kCollar && (o.species & kPets) != 0 && (o.flags & kHidden) == 0) {
            collars.push_back({o.key, o.species, o.family});
        }
    }
    return collars;
}

std::vector<ts2::scenegraph::Link> LotLife::shopViewOutfit(const AppearanceHairs& buyer, std::uint32_t age, std::uint32_t gender,
                                                           std::uint32_t category) {
    constexpr std::uint32_t kTop = 0x04, kBody = 0x08, kBottom = 0x10, kHuman = 1, kStarting = 4, kLeftOut = 9;
    const bool own = age == buyer.age && gender == buyer.gender;
    const auto piece = [&](std::uint32_t part) -> std::optional<ts2::scenegraph::Link> {
        if (own) {
            const auto list = buyer.data.lists.find(category << 16 | part);
            return list != buyer.data.lists.end() && !list->second.empty() ? std::optional(list->second.front()) : std::nullopt;
        }
        ts2::scene::PartFilter wanted;
        wanted.parts = part;
        wanted.species = kHuman;
        wanted.age = age;
        wanted.gender = gender;
        wanted.category = category;
        wanted.requiredFlags = kStarting;
        wanted.excludedFlags = kLeftOut;
        const auto found = ts2::scene::filterParts(outfitCatalog_.get(), wanted, 1);
        return !found.empty() ? std::optional(found.front()->key) : std::nullopt;
    };
    if (const auto body = piece(kBody)) {
        return {*body};
    }
    const auto top = piece(kTop), bottom = piece(kBottom);
    return top && bottom ? std::vector{*top, *bottom} : std::vector<ts2::scenegraph::Link>{};
}

void LotLife::wearBoughtClothes(const ts2::scene::Scene& scene) {
    auto& world = sim_->world();
    for (const auto& actor : scene.actors) {
        auto* sim = actor.object != 0 && actor.object <= static_cast<std::uint32_t>(INT16_MAX)
                        ? world.find(static_cast<std::int16_t>(actor.object))
                        : nullptr;
        if (sim == nullptr || sim->boughtClothes.empty()) {
            continue;
        }
        const auto bought = std::exchange(sim->boughtClothes, {});
        changeAgeData(*sim, [&](ts2::scene::AgeData& data) {
            bool changed = false;
            for (const auto& clothes : bought) {
                changed |= ts2::scene::wearBoughtClothes(data.lists, clothes.category, clothes.pieces, outfitCatalog_.get());
            }
            return changed;
        });
    }
}

bool LotLife::wearPlannedOutfit(std::int16_t simId, std::uint32_t category,
                                const std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>& planned) {
    const ts2::sim::SimObject* sim = sim_->world().find(simId);
    return sim != nullptr &&
           changeAgeData(*sim, [&](ts2::scene::AgeData& data) { return ts2::scene::wearPlannedOutfit(data, category, planned); });
}

void LotLife::wearTryOnOutfit(std::int16_t simId, std::uint32_t category, const std::vector<ts2::scenegraph::Link>& pieces) {
    constexpr std::uint32_t kTryOn = 0x400, kTop = 0x04, kBottom = 0x10;
    ts2::scene::OutfitPick pick;
    for (const auto& piece : pieces) {
        const std::uint32_t parts = pieceParts(piece);
        ((parts & kTop) != 0 ? pick.top : (parts & kBottom) != 0 ? pick.bottom : pick.body) = piece;
    }
    if (const ts2::sim::SimObject* sim = sim_->world().find(simId)) {
        changeAgeData(*sim, [&](ts2::scene::AgeData& data) {
            return ts2::scene::wearPlannedOutfit(data, kTryOn, ts2::scene::plannedOutfit(data, category, pick));
        });
    }
}

bool LotLife::changeAgeData(const ts2::sim::SimObject& sim, const std::function<bool(ts2::scene::AgeData&)>& change) {
    const std::int16_t neighbor = sim_->world().neighborIdOf(sim);
    const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
    if (!file) {
        return false;
    }
    try {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
        auto aged = agedData_.find(neighbor);
        if (aged == agedData_.end()) {
            auto own = ts2::scene::characterAgeData(assets_, *file);
            if (!own) {
                return false;
            }
            aged = agedData_.insert_or_assign(neighbor, std::move(*own)).first;
        }
        if (!change(aged->second)) {
            return false;
        }
        looksChanged_.insert(neighbor);
        looksRebuilt_.insert(neighbor);
        if (const auto working = outfitData_.find(neighbor); working != outfitData_.end()) {
            change(working->second);
        }
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("Sim {} keeps its outfit: its age data can't be read: {}", sim.id, ex.what()));
        return false;
    }
    return true;
}

// The face is built anew over its skin, as the game builds it. A face whose material its model names
// gets that material as its own, so the new face is drawn over it.
void LotLife::wearFace(ts2::scene::SimLook& look, const PickedFace& face) {
    wearFaceOn(assets_, outfitCatalog_.get(), look, face);
}

void LotLife::wearFaceOn(ts2::scene::Assets& assets, const ts2::scene::OutfitCatalog& catalog, ts2::scene::SimLook& look,
                         const PickedFace& face) {
    constexpr std::uint32_t kFacePart = 2;
    if (face.material.empty()) {
        return;
    }
    const bool reshaped = face.shape && ts2::scene::wearFaceShape(assets, look, *face.shape, face.shapeName);
    const ts2::scene::FaceTones tones{look.skinTone, face.hairTone};
    look.faceOverlays = ts2::scene::faceOverlayTextures(assets, catalog, look.age, look.gender, look.species, face.families, tones);
    ts2::scene::wearMeshOverlays(assets, catalog, look, face.families, tones, face.jewelry, reshaped ? face.shape.get() : nullptr);
    for (auto& part : look.parts) {
        if (part.part == kFacePart && part.overrides.empty()) {
            part.overrides.push_back({face.material, "face"});
        }
    }
}

void LotLife::wearPickedFace(std::int16_t neighbor, ts2::scene::SimLook& look) {
    if (const auto picked = pickedFaces_.find(neighbor); picked != pickedFaces_.end()) {
        wearFace(look, picked->second);
    }
}

void LotLife::wearAppearanceJewelry(std::int16_t simId, const ts2::scene::JewelryLists& lists) {
    if (const ts2::sim::SimObject* sim = sim_->world().find(simId)) {
        changeAgeData(*sim, [&](ts2::scene::AgeData& data) { return ts2::scene::setJewelryLists(data, lists); });
    }
}

// The face material is the everyday face's, read from the Sim's age data.
void LotLife::wearAppearanceFace(std::int16_t simId, const std::vector<std::string>& families, const std::string& hairTone) {
    constexpr std::size_t kCurrentOutfit = 0x08;
    constexpr std::uint32_t kEverydayFace = 0x00010002;
    ts2::sim::SimObject* sim = sim_->world().find(simId);
    const std::int16_t neighbor = sim != nullptr ? sim_->world().neighborIdOf(*sim) : 0;
    const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
    if (!file) {
        return;
    }
    try {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
        const auto aged = agedData_.find(neighbor);
        const auto data = aged != agedData_.end() ? std::optional(aged->second) : ts2::scene::characterAgeData(assets_, *file);
        if (!data) {
            return;
        }
        const auto faces = data->lists.find(kEverydayFace);
        if (faces == data->lists.end() || faces->second.empty()) {
            return;
        }
        std::string material = ts2::scene::facePartMaterial(assets_, faces->second.front());
        if (material.empty()) {
            return;
        }
        // New makeup goes over the same surgery.
        auto& picked = pickedFaces_[neighbor];
        picked.material = std::move(material);
        picked.families = families;
        picked.hairTone = hairTone;
        picked.jewelry = ts2::scene::wornJewelry(outfitCatalog_.get(), ts2::scene::jewelryLists(*data));
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("Sim {} keeps its face: its age data can't be read: {}", simId, ex.what()));
        return;
    }
    if (sim->personData.size() > kCurrentOutfit) {
        sim->outfitChange = ts2::sim::SimObject::OutfitChange{sim->personData[kCurrentOutfit], std::nullopt};
    }
}

std::shared_ptr<const ts2::faceshape::FaceShape> LotLife::wornFaceShape(const AppearanceHairs& sim) {
    if (const auto picked = pickedFaces_.find(sim.neighbor); picked != pickedFaces_.end() && picked->second.shape) {
        return picked->second.shape;
    }
    auto shape = savedFaceShape(sim.neighbor, ts2::scene::SavedShape::Worn);
    return shape ? std::make_shared<const ts2::faceshape::FaceShape>(std::move(*shape)) : nullptr;
}

namespace {

std::string skinToneOf(const ts2::scene::AgeData& data) {
    const auto skin = data.properties.find("skincolor");
    return skin != data.properties.end() ? skin->second : std::string();
}

} // namespace

std::shared_ptr<const ts2::faceshape::FaceShape> LotLife::reshapedFace(const AppearanceHairs& sim, const ts2::faceshape::FaceShape& start,
                                                                       const std::vector<ts2::scene::FaceStep>& steps) {
    auto face = ts2::scene::editedFaceShape(assets_, outfitCatalog_.get(), start, steps, skinToneOf(sim.data));
    return face ? std::make_shared<const ts2::faceshape::FaceShape>(std::move(*face)) : nullptr;
}

bool LotLife::wearReshapedFace(std::int16_t simId, std::shared_ptr<const ts2::faceshape::FaceShape> shape, bool everyAge) {
    const auto* sim = sim_->world().find(simId);
    const AppearanceHairs current = appearanceHairs(simId);
    if (sim == nullptr || !shape || current.characterFile.empty()) {
        return false;
    }
    const auto families = appearanceWornOverlays(current);
    const auto tone = wornFaceTone(current);
    if (!changeAgeData(*sim, [](ts2::scene::AgeData&) { return true; })) {
        return false;
    }
    wearAppearanceFace(simId, families, tone);
    const auto picked = pickedFaces_.find(current.neighbor);
    if (picked == pickedFaces_.end()) {
        return false;
    }
    picked->second.shape = std::move(shape);
    picked->second.shapeName = "surgery" + std::to_string(++shapesNamed_);
    picked->second.everyAge = picked->second.everyAge || everyAge;
    return true;
}

bool LotLife::failSurgery(const ts2::sim::SimObject& sim) {
    const AppearanceHairs who = appearanceHairs(sim.id);
    const auto faces = ts2::scene::collectionTemplates(catalogBins_.get(), "plasticsurgery_fail", who.age, who.gender);
    if (faces.empty()) {
        return false;
    }
    const auto shape = ts2::scene::templateFaceShape(faces[lookRandom().below(static_cast<std::uint32_t>(faces.size()))]);
    if (!shape || !wearReshapedFace(sim.id, shape, true)) {
        return false;
    }
    stalePortraits_.push_back(sim.id);
    return true;
}

void LotLife::toggleVampireParts(const std::function<void(const std::function<void(ts2::scene::AgeData&)>&)>& editLists,
                                 const ts2::scene::SpecialOutfitSim& who, bool on) {
    constexpr std::uint32_t kSkinCategory = 0x800;
    const auto& catalog = outfitCatalog_.get();
    const std::string family = ts2::scene::catalogGuid(std::string(ts2::scene::kVampireFamily));
    if (!on) {
        editLists([&](ts2::scene::AgeData& data) {
            for (auto& [key, list] : data.lists) {
                std::erase_if(list, [&](const ts2::scenegraph::Link& l) {
                    const auto* part = ts2::scene::findPart(catalog, l);
                    return part != nullptr && ts2::scene::catalogGuid(part->family) == family;
                });
            }
        });
        return;
    }
    for (const auto* part : ts2::scene::creatureParts(catalog, ts2::scene::kVampireFamily, who)) {
        editLists([&](ts2::scene::AgeData& data) { data.lists[kSkinCategory << 16 | (part->parts & 0xFFFF)].push_back(part->key); });
    }
}

void LotLife::wearLookToggles(ts2::scene::Scene& scene) {
    constexpr std::size_t kCurrentOutfit = 0x08;
    constexpr std::uint32_t kCollectionType = 0x6C4F359D, kCollectionGroup = 0x4F184AA9, kPartProperties = 0xEBCF3E27;
    constexpr std::uint32_t kCategoryBits = 0x1FFF;  // the outfit categories the game files a part under
    const auto ready = [](const auto& future) { return future.wait_for(std::chrono::seconds(0)) == std::future_status::ready; };
    auto& world = sim_->world();
    for (const auto& actor : scene.actors) {
        auto* sim = actor.object != 0 && actor.object <= static_cast<std::uint32_t>(INT16_MAX)
                        ? world.find(static_cast<std::int16_t>(actor.object))
                        : nullptr;
        if (sim == nullptr || sim->lookToggles.empty()) {
            continue;
        }
        if (!ready(catalogBins_) || !ready(outfitCatalog_)) {
            return;
        }
        const auto toggles = std::move(sim->lookToggles);
        sim->lookToggles.clear();
        const std::int16_t neighbor = world.neighborIdOf(*sim);
        const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
        if (!file) {
            ts2::diag::warnOnce("a special outfit look isn't put on a Sim without a character file");
            continue;
        }
        std::vector<std::string> families;
        std::string faceTone;
        bool faceChanged = false;
        try {
            const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
            auto aged = agedData_.find(neighbor);
            if (aged == agedData_.end()) {
                auto own = ts2::scene::characterAgeData(assets_, *file);
                if (!own) {
                    continue;
                }
                aged = agedData_.insert_or_assign(neighbor, std::move(*own)).first;
            }
            AppearanceHairs current;
            current.neighbor = neighbor;
            current.data = aged->second;
            current.characterFile = *file;
            families = appearanceWornOverlays(current);
            faceTone = wornFaceTone(current);
            const auto& p = aged->second.properties;
            const auto text = [&](const char* name) {
                const auto it = p.find(name);
                return it != p.end() ? it->second : std::string();
            };
            ts2::scene::SpecialOutfitSim who;
            who.age = ts2::propset::number(p, "age");
            who.gender = ts2::propset::number(p, "gender");
            who.species = ts2::propset::number(p, "species") != 0 ? ts2::propset::number(p, "species") : 1;
            who.allowedParts = ts2::propset::number(p, "allowedparts");
            who.skinTone = text("skincolor");
            who.hairTone = text("haircolor");
            const auto working = outfitData_.find(neighbor);
            const auto editLists = [&](const auto& edit) {
                edit(aged->second);
                if (working != outfitData_.end()) {
                    edit(working->second);
                }
            };
            for (const auto& toggle : toggles) {
                if (toggle.vampire) {
                    toggleVampireParts(editLists, who, toggle.on);
                    continue;
                }
                const ts2::scenegraph::Link collection{kCollectionType, kCollectionGroup, toggle.collection, 0};
                for (const auto* part : ts2::scene::specialOutfitParts(catalogBins_.get(), outfitCatalog_.get(), collection, who)) {
                    if (part->key.type != kPartProperties) {
                        const std::string family = ts2::scene::catalogGuid(part->family);
                        const auto worn = std::find(families.begin(), families.end(), family);
                        if (toggle.on && worn == families.end()) {
                            families.push_back(family);
                            faceChanged = true;
                        } else if (!toggle.on && worn != families.end()) {
                            std::erase(families, family);
                            faceChanged = true;
                        }
                        continue;
                    }
                    for (std::uint32_t rest = part->category & kCategoryBits; rest != 0; rest &= rest - 1) {
                        const std::uint32_t key = (rest & (~rest + 1)) << 16 | (part->parts & 0xFFFF);
                        const auto edit = [&](ts2::scene::AgeData& data) {
                            auto& list = data.lists[key];
                            if (toggle.on) {
                                list.push_back(part->key);
                            } else if (const auto it = std::find_if(list.begin(), list.end(), [&](const ts2::scenegraph::Link& l) {
                                           return l.type == part->key.type && l.group == part->key.group && l.instance == part->key.instance &&
                                                  l.instanceHigh == part->key.instanceHigh;
                                       });
                                       it != list.end()) {
                                list.erase(it);
                            }
                        };
                        editLists(edit);
                    }
                }
            }
            looksChanged_.insert(neighbor);
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::format("Sim {} keeps its look: its age data can't be read: {}", sim->id, ex.what()));
            continue;
        }
        if (faceChanged) {
            wearAppearanceFace(sim->id, families, faceTone);
        }
        if (sim->personData.size() > kCurrentOutfit) {
            sim->outfitChange = ts2::sim::SimObject::OutfitChange{sim->personData[kCurrentOutfit], std::nullopt};
        }
    }
}

void LotLife::wearHairOverrides(ts2::scene::Scene& scene) {
    constexpr std::size_t kCurrentOutfit = 0x08;
    constexpr std::uint32_t kHairPart = 1, kAllCategories = 0xFFFF, kCategoryCount = 13;
    const auto overrideKey = [](std::uint32_t bit) { return (1u << bit) << 16 | kHairPart << 8; };  // age data's key
    auto& world = sim_->world();
    for (const auto& actor : scene.actors) {
        auto* sim = actor.object != 0 && actor.object <= static_cast<std::uint32_t>(INT16_MAX)
                        ? world.find(static_cast<std::int16_t>(actor.object))
                        : nullptr;
        if (sim == nullptr || sim->hairOverrides.empty()) {
            continue;
        }
        if (outfitCatalog_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return;
        }
        const auto overrides = std::move(sim->hairOverrides);
        sim->hairOverrides.clear();
        const std::int16_t neighbor = world.neighborIdOf(*sim);
        const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
        if (!file) {
            continue;  // only a character file has the age data an override needs
        }
        try {
            const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
            auto aged = agedData_.find(neighbor);
            if (aged == agedData_.end()) {
                auto own = ts2::scene::characterAgeData(assets_, *file);
                if (!own) {
                    continue;
                }
                aged = agedData_.insert_or_assign(neighbor, std::move(*own)).first;
            }
            const auto& p = aged->second.properties;
            const auto tone = [&](const char* name) -> std::optional<std::string> {
                const auto it = p.find(name);
                return it != p.end() && !it->second.empty() ? std::optional<std::string>(it->second) : std::nullopt;
            };
            ts2::scene::PartQuery query;
            query.age = ts2::propset::number(p, "age");
            query.gender = ts2::propset::number(p, "gender");
            query.species = ts2::propset::number(p, "species");
            query.part = kHairPart;
            query.category = kAllCategories;
            query.skinTone = tone("skincolor");
            query.hairTone = tone("haircolor");
            const auto hairs = ts2::scene::findParts(outfitCatalog_.get(), query);
            const auto working = outfitData_.find(neighbor);
            for (const auto& guid : overrides) {
                std::map<std::uint32_t, ts2::scenegraph::Link> chosen;  // by category bit, the last hair wins
                if (guid) {
                    if (hairs.empty()) {
                        continue;
                    }
                    const std::string family = ts2::scene::catalogGuid(*guid);
                    for (const auto* hair : hairs) {
                        if (ts2::scene::catalogGuid(hair->family) != family) {
                            continue;
                        }
                        for (std::uint32_t bit = 0; bit < kCategoryCount; ++bit) {
                            if ((hair->category >> bit & 1) != 0) {
                                chosen[bit] = hair->key;
                            }
                        }
                    }
                }
                const auto edit = [&](ts2::scene::AgeData& data) {
                    if (!guid) {
                        for (std::uint32_t bit = 0; bit < kCategoryCount; ++bit) {
                            data.lists.erase(overrideKey(bit));
                        }
                    }
                    for (const auto& [bit, key] : chosen) {
                        data.lists[overrideKey(bit)] = {key};
                    }
                };
                edit(aged->second);
                if (working != outfitData_.end()) {
                    edit(working->second);
                }
            }
            looksChanged_.insert(neighbor);
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::format("Sim {} keeps its hair: its age data can't be read: {}", sim->id, ex.what()));
            continue;
        }
        if (sim->personData.size() > kCurrentOutfit) {
            sim->outfitChange = ts2::sim::SimObject::OutfitChange{sim->personData[kCurrentOutfit], std::nullopt};
        }
    }
}

void LotLife::wearFaceOverrides(ts2::scene::Scene& scene) {
    constexpr std::size_t kSpecies = 0xBA;  // person data, 0 for a human
    auto& world = sim_->world();
    for (const auto& actor : scene.actors) {
        auto* sim = actor.object != 0 && actor.object <= static_cast<std::uint32_t>(INT16_MAX)
                        ? world.find(static_cast<std::int16_t>(actor.object))
                        : nullptr;
        if (sim == nullptr || sim->faceOverrides.empty()) {
            continue;
        }
        if (outfitCatalog_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return;
        }
        const auto overrides = std::move(sim->faceOverrides);
        sim->faceOverrides.clear();
        const std::int16_t neighbor = world.neighborIdOf(*sim);
        const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
        if (!file || sim->personData.size() <= kSpecies || sim->personData[kSpecies] != 0) {
            continue;  // only a human's face takes overlays, and only a character file has one
        }
        std::vector<std::string> families;
        std::string faceTone;
        AppearanceHairs current;
        try {
            const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
            auto aged = agedData_.find(neighbor);
            if (aged == agedData_.end()) {
                auto own = ts2::scene::characterAgeData(assets_, *file);
                if (!own) {
                    continue;
                }
                aged = agedData_.insert_or_assign(neighbor, std::move(*own)).first;
            }
            const auto& p = aged->second.properties;
            current.neighbor = neighbor;
            current.data = aged->second;
            current.characterFile = *file;
            current.age = ts2::propset::number(p, "age");
            current.gender = ts2::propset::number(p, "gender");
            families = appearanceWornOverlays(current);
            faceTone = wornFaceTone(current);
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::format("Sim {} keeps its face: its age data can't be read: {}", sim->id, ex.what()));
            continue;
        }
        const auto overlayOf = [&](const std::string& family) -> const ts2::scene::CatalogPart* {
            for (const auto& o : outfitCatalog_.get().faceOverlays) {
                if (o.family == family && (o.age & current.age) && (o.gender & current.gender) && (o.species & current.species)) {
                    return &o;
                }
            }
            return nullptr;
        };
        bool changed = false;
        for (const auto& asked : overrides) {
            const std::string family = ts2::scene::catalogGuid(asked.family);
            const auto worn = std::find(families.begin(), families.end(), family);
            if (asked.on == (worn != families.end())) {
                continue;
            }
            changed = true;
            if (!asked.on) {
                families.erase(worn);
                continue;
            }
            const auto* added = overlayOf(family);
            const auto replaced = added == nullptr ? families.end() : std::find_if(families.begin(), families.end(), [&](const std::string& f) {
                const auto* old = overlayOf(f);
                return old != nullptr && old->bin == added->bin && old->priority <= added->priority;
            });
            if (replaced != families.end()) {
                *replaced = family;
            } else {
                families.push_back(family);
            }
        }
        if (changed) {
            looksChanged_.insert(neighbor);
            wearAppearanceFace(sim->id, families, faceTone);
        }
    }
}

void LotLife::wearSkinChanges(ts2::scene::Scene& scene) {
    auto& world = sim_->world();
    for (const auto& actor : scene.actors) {
        auto* sim = actor.object != 0 && actor.object <= static_cast<std::uint32_t>(INT16_MAX)
                        ? world.find(static_cast<std::int16_t>(actor.object))
                        : nullptr;
        if (sim == nullptr || sim->skinChanges.empty()) {
            continue;
        }
        if (outfitCatalog_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return;
        }
        const auto skins = std::move(sim->skinChanges);
        sim->skinChanges.clear();
        const std::int16_t neighbor = world.neighborIdOf(*sim);
        const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
        if (!file) {
            continue;
        }
        std::vector<std::string> families;
        std::string faceTone;
        bool changed = false;
        try {
            const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
            auto aged = agedData_.find(neighbor);
            if (aged == agedData_.end()) {
                auto own = ts2::scene::characterAgeData(assets_, *file);
                if (!own) {
                    continue;
                }
                aged = agedData_.insert_or_assign(neighbor, std::move(*own)).first;
            }
            AppearanceHairs current;
            current.neighbor = neighbor;
            current.data = aged->second;
            current.characterFile = *file;
            families = appearanceWornOverlays(current);
            faceTone = wornFaceTone(current);
            const auto working = outfitData_.find(neighbor);
            for (const auto& skin : skins) {
                const auto worn = aged->second.properties.find("skincolor");
                if (worn != aged->second.properties.end() && ts2::scene::catalogGuid(worn->second) == ts2::scene::catalogGuid(skin)) {
                    continue;
                }
                const auto edit = [&](ts2::scene::AgeData& data) {
                    data.properties["skincolor"] = skin;
                    ts2::scene::defaultSkinOutfits(data, outfitCatalog_.get());
                };
                edit(aged->second);
                if (working != outfitData_.end()) {
                    edit(working->second);
                }
                changed = true;
            }
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::format("Sim {} keeps its skin: its age data can't be read: {}", sim->id, ex.what()));
            continue;
        }
        if (changed) {
            looksChanged_.insert(neighbor);
            looksRebuilt_.insert(neighbor);
            wearAppearanceFace(sim->id, families, faceTone);
        }
    }
}

std::vector<ts2::scenegraph::Link> LotLife::appearanceHairs(const AppearanceHairs& sim, const std::string& tone, bool custom,
                                                            std::uint32_t category) {
    constexpr std::uint32_t kHairPart = 1;
    ts2::scene::BuilderQuery query;
    query.age = sim.age;
    query.gender = sim.gender;
    query.species = sim.species;
    query.parts = kHairPart;
    query.category = category;
    query.leftOutFlags = sim.leftOutFlags;
    if (!custom && !tone.empty()) {
        query.hairTone = tone;
    }
    std::vector<ts2::scenegraph::Link> hairs;
    for (const auto* part : ts2::scene::builderParts(clothing(), query)) {
        if (!custom || ts2::scene::isCustomHair(outfitCatalog_.get().hairTones, part->hairTone, sim.age)) {
            hairs.push_back(part->key);
        }
    }
    return hairs;
}

namespace {

std::vector<ts2::scene::SimTemplate> withoutDeleted(std::vector<ts2::scene::SimTemplate> sims) {
    std::erase_if(sims, [](const auto& sim) { return sim.downloaded && ts2::content::downloadDeleted(sim.package); });
    return sims;
}

} // namespace

std::vector<ts2::scene::SimTemplate> LotLife::simBinTemplates(std::uint32_t age, std::uint32_t gender) {
    return withoutDeleted(ts2::scene::simBinTemplates(catalogBins_.get(), age, gender));
}

std::vector<ts2::scene::SimTemplate> LotLife::collectionTemplates(const ts2::scene::BuyCollection& collection, std::uint32_t age, std::uint32_t gender,
                                                                  const std::string* skinTone) {
    return withoutDeleted(ts2::scene::collectionTemplates(catalogBins_.get(), collection, age, gender, skinTone));
}

std::optional<ts2::scene::PictureView> LotLife::wholeSimPictureView(std::uint32_t age) {
    return ts2::scene::casPictureView(assets_, ts2::scene::pictureAge(age), "entireSim_cropH");
}

std::vector<ts2::scene::SimTemplate> LotLife::headBinTemplates(std::uint32_t age, std::uint32_t gender, const std::string& skinTone) {
    return withoutDeleted(ts2::scene::headBinTemplates(catalogBins_.get(), age, gender, skinTone));
}

namespace {

// A part's sliders are those of the bins' name list named "modifiers_" and the part's number.
std::string_view sliderList(const ts2::scene::CatalogBins& bins, int part) {
    const std::string prefix = "modifiers_" + std::to_string(part);
    const auto list = std::find_if(bins.nameLists.begin(), bins.nameLists.end(), [&](const auto& l) { return l.first.starts_with(prefix); });
    return list != bins.nameLists.end() ? std::string_view(list->first) : std::string_view();
}

} // namespace

std::vector<const ts2::scene::FaceSlider*> LotLife::faceSliders(int part, std::uint32_t age, std::uint32_t gender) {
    const auto ready = [](const auto& future) { return future.wait_for(std::chrono::seconds(0)) == std::future_status::ready; };
    if (!ready(catalogBins_) || !ready(outfitCatalog_)) {
        return {};
    }
    const auto& bins = catalogBins_.get();
    const auto list = sliderList(bins, part);
    return !list.empty() ? ts2::scene::partSliders(bins, outfitCatalog_.get(), list, age, gender) : std::vector<const ts2::scene::FaceSlider*>{};
}

std::array<std::string, 2> LotLife::faceSliderTips(int part, const ts2::scene::FaceSlider& slider) {
    if (catalogBins_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return {};
    }
    const auto& bins = catalogBins_.get();
    return ts2::scene::partSliderTips(bins, sliderList(bins, part), slider);
}

std::vector<const ts2::scene::CatalogPart*> LotLife::facePresets(const std::string& list, std::uint32_t age, std::uint32_t gender) {
    const auto ready = [](const auto& future) { return future.wait_for(std::chrono::seconds(0)) == std::future_status::ready; };
    if (!ready(catalogBins_) || !ready(outfitCatalog_)) {
        return {};
    }
    return ts2::scene::partPresets(catalogBins_.get(), outfitCatalog_.get(), list, age, gender);
}

std::optional<ts2::scene::Actor> LotLife::addPresetPictureSim(ts2::scene::Scene& scene, std::uint32_t age, std::uint32_t gender,
                                                              const std::string& family) {
    try {
        ts2::scene::SimLook look = ts2::scene::presetPictureLook(assets_, outfitCatalog_.get(), age, gender, family);
        for (const auto& problem : look.problems) {
            ts2::diag::warnOnce("Create a Sim: a face preset picture's Sim: " + problem);
        }
        if (look.parts.empty()) {
            return std::nullopt;
        }
        return objectMaterials_.pictureSim(look, "picture", ts2::scene::Transform{}, scene.groundLevel,
                                    ts2::scene::picturePose(ts2::scene::pictureAge(age)), scene, freeSimInstances_);
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Create a Sim: a face preset picture can't be drawn: ") + ex.what());
        return std::nullopt;
    }
}

// Which camera the game uses for each region's preset pictures is not known yet. These are the CAS
// cameras named after the regions.
std::optional<ts2::scene::PictureView> LotLife::presetPictureView(std::uint32_t age, const std::string& region) {
    const char* camera = region == "brow"    ? "face_brow_square"
                         : region == "eyes"  ? "face_eyes_cropV"
                         : region == "nose"  ? "face_nose_cropH"
                         : region == "mouth" ? "face_lips_cropV"
                         : region == "jaw"   ? "face_chin_cropV"
                                             : "face_fullFace_cropH";
    return ts2::scene::casPictureView(assets_, ts2::scene::pictureAge(age), camera);
}

std::shared_ptr<const ts2::faceshape::FaceShape> LotLife::editedFace(const ts2::scene::EditedSim& sim,
                                                                           const std::vector<ts2::scene::FaceStep>& steps) {
    const auto start = faceStart(sim);
    auto face = start ? ts2::scene::editedFaceShape(assets_, outfitCatalog_.get(), *start, steps, sim.skin()) : std::nullopt;
    return face ? std::make_shared<const ts2::faceshape::FaceShape>(std::move(*face)) : nullptr;
}

std::shared_ptr<const ts2::faceshape::FaceShape> LotLife::childFace(const ts2::scene::EditedSim& father, const ts2::scene::EditedSim& mother,
                                                                    const std::vector<std::pair<std::string, bool>>& picks, const std::string& skin,
                                                                    bool seamLimits) {
    const auto faceOf = [&](const ts2::scene::EditedSim& sim) {
        auto face = sim.look(outfitCatalog_.get()).faceShape;
        return face ? face : faceStart(sim);
    };
    const auto a = faceOf(father);
    const auto b = faceOf(mother);
    auto face = a && b ? ts2::scene::newbornFaceShape(assets_, *a, *b, picks, skin, seamLimits) : std::nullopt;
    return face ? std::make_shared<const ts2::faceshape::FaceShape>(std::move(*face)) : nullptr;
}

std::shared_ptr<const ts2::faceshape::FaceShape> LotLife::faceStart(const ts2::scene::EditedSim& sim) {
    if (sim.startFace()) {
        return sim.startFace();
    }
    auto wanted = std::make_pair(sim.faceTemplate(), sim.skin());
    if (!faceStart_ || faceStartFor_ != wanted) {
        auto made = ts2::scene::madeFaceShape(assets_, outfitCatalog_.get().faceTemplates, sim.faceTemplate(), sim.skin());
        faceStart_ = made ? std::make_shared<const ts2::faceshape::FaceShape>(std::move(*made)) : nullptr;
        faceStartFor_ = std::move(wanted);
    }
    return faceStart_;
}

namespace {

std::optional<std::uint8_t> shapeAgeOf(std::uint32_t ageFlag) {
    // Face shape ages by age flag: toddler, child, teen, adult, elder, baby, then a young adult's adult.
    static constexpr std::array<std::uint32_t, 7> kAgeFlags{0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40};
    const auto flag = std::find(kAgeFlags.begin(), kAgeFlags.end(), ageFlag);
    if (flag == kAgeFlags.end()) {
        return std::nullopt;
    }
    const auto index = flag - kAgeFlags.begin();
    return static_cast<std::uint8_t>(index == 6 ? 3 : index);
}

} // namespace

std::optional<ts2::scene::NewbornFaceVertices> LotLife::editedFaceVertices(const ts2::scene::EditedSim& sim,
                                                                           const std::vector<ts2::scene::FaceStep>& steps, bool far) {
    const auto age = shapeAgeOf(sim.age());
    const auto start = faceStart(sim);
    if (!age || !start) {
        return std::nullopt;
    }
    return ts2::scene::editedFaceVertices(assets_, outfitCatalog_.get(), *start, steps, sim.skin(), *age, sim.gender() == 1 ? 1 : 0, far);
}

std::optional<ts2::scene::NewbornFaceVertices> LotLife::reshapedFaceVertices(const AppearanceHairs& sim, const ts2::faceshape::FaceShape& start,
                                                                             const std::vector<ts2::scene::FaceStep>& steps, bool far) {
    const auto age = shapeAgeOf(sim.age);
    return age ? ts2::scene::editedFaceVertices(assets_, outfitCatalog_.get(), start, steps, skinToneOf(sim.data), *age, sim.gender == 1 ? 1 : 0, far)
               : std::nullopt;
}

const std::vector<const ts2::scene::CatalogPart*>& LotLife::clothing() {
    if (!clothing_) {
        clothing_ = ts2::scene::binnedParts(catalogBins_.get(), outfitCatalog_.get(), ts2::scene::kClothingKind);
    }
    return *clothing_;
}

namespace {

std::vector<ts2::scenegraph::Link> fittingPieces(const std::vector<const ts2::scene::CatalogPart*>& clothing, const LotLife::AppearanceHairs& sim,
                                                 std::uint32_t part, std::uint32_t category) {
    ts2::scene::BuilderQuery query;
    query.age = sim.age;
    query.gender = sim.gender;
    query.species = sim.species;
    query.parts = part;
    query.category = category;
    query.leftOutFlags = sim.leftOutFlags;
    std::vector<ts2::scenegraph::Link> pieces;
    for (const auto* found : ts2::scene::builderParts(clothing, query)) {
        pieces.push_back(found->key);
    }
    return pieces;
}

} // namespace

std::vector<ts2::scenegraph::Link> LotLife::clothingPieces(const AppearanceHairs& sim, std::uint32_t part, std::uint32_t category) {
    return fittingPieces(clothing(), sim, part, category);
}

std::vector<ts2::scenegraph::Link> LotLife::clothingPieces(const ts2::scene::BuyCollection& collection, const AppearanceHairs& sim, std::uint32_t part,
                                                           std::uint32_t category) {
    return fittingPieces(ts2::scene::collectionClothes(outfitCatalog_.get(), collection), sim, part, category);
}

const std::vector<const ts2::scene::CatalogPart*>& LotLife::cosmetics() {
    if (!cosmetics_) {
        cosmetics_.emplace();
        for (const auto& e : ts2::scene::binnedEntries(catalogBins_.get(), outfitCatalog_.get(), ts2::scene::kCosmeticsKind)) {
            cosmetics_->push_back(e.part);
            if (e.icon) {
                cosmeticIcons_.emplace(e.part, *e.icon);
            }
            if (!e.name.empty()) {
                cosmeticNames_.emplace(e.part, e.name);
            }
        }
    }
    return *cosmetics_;
}

// The game's tab check: a face overlay tab is offered when the Sim builder's overlay search finds an
// overlay of one of its subtypes, and of one of its bins when it names any. The search asks for the
// Sim's skin and facial hair tones. Jewelry is offered only when the family owns a piece that fits the Sim.
std::array<bool, 8> LotLife::appearanceTabs(const AppearanceHairs& sim) {
    ts2::scene::OverlayQuery query;
    query.age = sim.age;
    query.gender = sim.gender;
    query.species = sim.species;
    query.skinTone = sim.skin;
    query.hairTone = facialHairTone(sim);
    const auto overlays = ts2::scene::builderOverlays(cosmetics(), query);
    struct Kinds {
        std::vector<std::uint32_t> subtypes, bins;
    };
    // Subtypes 0 facial hair, 1 eyebrows, 2 lipstick, 4 costume makeup, 5 glasses, 6 blush and 7 eye
    // makeup. Stubble is facial hair of bin 1 and beards of bin 2.
    const std::array<Kinds, 8> tabs = {{{}, {}, {{2, 6, 7}, {}}, {{5}, {}}, {{4}, {}}, {{1}, {}}, {{0}, {1}}, {{0}, {2}}}};
    std::array<bool, 8> offered{};
    offered[0] = true;
    // Jewelry: a jewelry bin's mesh overlay the family's wardrobe owns, from the same search with no
    // skin or hair colour asked.
    constexpr std::uint32_t kFirstJewelryBin = 0x32, kLastJewelryBin = 0x40, kMeshOverlay = 0x0C1FE246;
    ts2::scene::OverlayQuery anyTone = query;
    anyTone.skinTone.reset();
    anyTone.hairTone.reset();
    const auto& world = sim_->world();
    for (const auto* o : ts2::scene::builderOverlays(cosmetics(), anyTone)) {
        if (o->key.type == kMeshOverlay && o->bin >= kFirstJewelryBin && o->bin <= kLastJewelryBin && world.familyWardrobeHas(sim.family, o->key)) {
            offered[1] = true;
            break;
        }
    }
    for (std::size_t i = 2; i < tabs.size(); ++i) {
        const auto& [subtypes, bins] = tabs[i];
        offered[i] = std::any_of(overlays.begin(), overlays.end(), [&](const ts2::scene::CatalogPart* o) {
            return std::find(subtypes.begin(), subtypes.end(), o->subtype) != subtypes.end() &&
                   (bins.empty() || std::find(bins.begin(), bins.end(), o->bin) != bins.end());
        });
    }
    return offered;
}

std::vector<LotLife::AppearanceOverlay> LotLife::appearanceOverlays(const AppearanceHairs& sim, const std::string& hairTone,
                                                                  const std::vector<std::uint32_t>& subtypes,
                                                                  const std::vector<std::uint32_t>& bins) {
    constexpr std::uint32_t kMeshOverlay = 0x0C1FE246;
    ts2::scene::OverlayQuery query;
    query.age = sim.age;
    query.gender = sim.gender;
    query.species = sim.species;
    query.skinTone = sim.skin;
    if (ts2::scene::catalogGuid(hairTone).find_first_not_of('0') != std::string::npos) {
        query.hairTone = hairTone;
    }
    std::vector<AppearanceOverlay> out;
    std::set<std::string> seen;
    for (const auto* o : ts2::scene::builderOverlays(cosmetics(), query)) {
        const bool kind = std::find(subtypes.begin(), subtypes.end(), o->subtype) != subtypes.end() &&
                          (bins.empty() || std::find(bins.begin(), bins.end(), o->bin) != bins.end());
        if (kind && seen.insert(o->family).second) {
            const auto icon = cosmeticIcons_.find(o);
            out.push_back({o->family, ts2::scene::markedProduct(*o), icon != cosmeticIcons_.end() ? std::optional(icon->second) : std::nullopt, o->subtype, o->bin,
                           o->key.type == kMeshOverlay, o->download != 0});
        }
    }
    return out;
}

std::vector<LotLife::AppearanceJewelry> LotLife::fittingJewelry(const std::vector<const ts2::scene::CatalogPart*>& from,
                                                               const AppearanceHairs& sim, const std::vector<std::uint32_t>& bins,
                                                               std::uint32_t category, bool owned) const {
    constexpr std::uint32_t kMeshOverlay = 0x0C1FE246, kJewelry = 8;
    ts2::scene::OverlayQuery query;
    query.age = sim.age;
    query.gender = sim.gender;
    query.species = sim.species;
    const auto& world = sim_->world();
    std::vector<AppearanceJewelry> out;
    std::set<std::string> seen;
    for (const auto* o : ts2::scene::builderOverlays(from, query)) {
        if (o->key.type == kMeshOverlay && o->subtype == kJewelry && (o->category == 0 || (o->category & category) != 0) &&
            std::find(bins.begin(), bins.end(), o->bin) != bins.end() && (!owned || world.familyWardrobeHas(sim.family, o->key)) &&
            seen.insert(o->family).second) {
            out.push_back({{o->family, ts2::scene::markedProduct(*o), std::nullopt, o->subtype, o->bin, true, o->downloaded}, o->key});
        }
    }
    return out;
}

std::vector<LotLife::AppearanceJewelry> LotLife::appearanceJewelry(const AppearanceHairs& sim, const std::vector<std::uint32_t>& bins,
                                                                  std::uint32_t category) {
    return fittingJewelry(cosmetics(), sim, bins, category, true);
}

std::vector<LotLife::AppearanceJewelry> LotLife::madeSimJewelry(const AppearanceHairs& sim, const std::vector<std::uint32_t>& bins,
                                                               std::uint32_t category) {
    if (!collectionJewelry_) {
        collectionJewelry_ = ts2::scene::namedCollectionOverlays(catalogBins_.get(), outfitCatalog_.get(), "EP6 - Non Vacation");
    }
    return fittingJewelry(*collectionJewelry_, sim, bins, category, false);
}

std::set<std::uint32_t> LotLife::jewelryBins(const AppearanceHairs& sim) {
    constexpr std::uint32_t kMeshOverlay = 0x0C1FE246, kJewelry = 8;
    ts2::scene::OverlayQuery query;
    query.age = sim.age;
    query.gender = sim.gender;
    query.species = sim.species;
    std::set<std::uint32_t> bins;
    for (const auto* o : ts2::scene::builderOverlays(cosmetics(), query)) {
        if (o->key.type == kMeshOverlay && o->subtype == kJewelry) {
            bins.insert(o->bin);
        }
    }
    return bins;
}

std::string LotLife::overlayFamily(const ts2::scenegraph::Link& overlay) {
    const auto* part = ts2::scene::findPart(outfitCatalog_.get(), overlay);
    return part != nullptr ? part->family : std::string();
}

void LotLife::wearJewelry(ts2::scene::JewelryLists& lists, std::uint32_t outfits, std::uint32_t bin,
                          const std::optional<ts2::scenegraph::Link>& piece) {
    ts2::scene::wearJewelry(lists, outfitCatalog_.get(), outfits, bin, piece);
}

// The Sim's everyday face is the last part of its everyday face list.
// A face picked since the lot was saved is the one the Sim wears, its character file not having it yet.
std::vector<std::string> LotLife::appearanceWornOverlays(const AppearanceHairs& sim) {
    if (const auto picked = pickedFaces_.find(sim.neighbor); picked != pickedFaces_.end()) {
        return picked->second.families;
    }
    constexpr std::uint32_t kEverydayFace = 0x00010002;
    const auto list = sim.data.lists.find(kEverydayFace);
    if (list == sim.data.lists.end() || list->second.empty() || sim.characterFile.empty()) {
        return {};
    }
    std::vector<std::string> worn;
    try {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, sim.characterFile);
        for (const auto& family : ts2::scene::faceOverlayFamilies(assets_, list->second.front())) {
            worn.push_back(ts2::scene::catalogGuid(family));
        }
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Change Appearance: a character file that can't be read shows no makeup worn: ") + ex.what());
    }
    return ts2::scene::withoutJewelry(outfitCatalog_.get(), std::move(worn));
}

std::optional<std::uint32_t> LotLife::overlayBin(const AppearanceHairs& sim, const std::string& family) {
    const std::string guid = ts2::scene::catalogGuid(family);
    for (const auto& o : outfitCatalog_.get().faceOverlays) {
        if (o.family == guid && (o.age & sim.age) && (o.gender & sim.gender) && (o.species & sim.species)) {
            return o.bin;
        }
    }
    return std::nullopt;
}

std::string LotLife::facialHairTone(const AppearanceHairs& sim) const {
    return ts2::scene::facialHairTone(outfitCatalog_.get().hairTones, sim.tone, sim.age);
}

// The hair tone of the face picked since the lot was saved, else its character file's, else the
// one the Sim's hair colour gives.
std::string LotLife::wornFaceTone(const AppearanceHairs& sim) {
    if (const auto picked = pickedFaces_.find(sim.neighbor); picked != pickedFaces_.end()) {
        return picked->second.hairTone;
    }
    constexpr std::uint32_t kEverydayFace = 0x00010002;
    if (const auto list = sim.data.lists.find(kEverydayFace); list != sim.data.lists.end() && !list->second.empty() && !sim.characterFile.empty()) {
        try {
            const ts2::scene::Assets::CharacterInUse inUse(assets_, sim.characterFile);
            if (std::string tone = ts2::scene::faceHairTone(assets_, list->second.front()); !tone.empty()) {
                return tone;
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("a character file that can't be read gives its face no hair tone: ") + ex.what());
        }
    }
    const auto& p = sim.data.properties;
    const auto hair = p.find("haircolor");
    return ts2::scene::facialHairTone(outfitCatalog_.get().hairTones, hair != p.end() ? hair->second : std::string(),
                                      ts2::propset::number(p, "age"));
}

std::optional<ts2::scene::Actor> LotLife::addOverlayPictureSim(ts2::scene::Scene& scene, std::uint32_t age, std::uint32_t gender,
                                                               const std::string& family, const std::string& hairTone) {
    try {
        ts2::scene::SimLook look = ts2::scene::facePictureLook(assets_, outfitCatalog_.get(), age, gender);
        for (const auto& problem : look.problems) {
            ts2::diag::warnOnce("Change Appearance: an overlay picture's Sim: " + problem);
        }
        if (look.parts.empty()) {
            return std::nullopt;
        }
        look.faceOverlays = ts2::scene::faceOverlayTextures(assets_, outfitCatalog_.get(), look.age, look.gender, look.species, {family}, {{}, hairTone});
        ts2::scene::wearMeshOverlays(assets_, outfitCatalog_.get(), look, {family}, {{}, hairTone});
        return objectMaterials_.pictureSim(look, "picture", ts2::scene::Transform{}, scene.groundLevel,
                                    ts2::scene::picturePose(ts2::scene::pictureAge(age)), scene, freeSimInstances_);
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Change Appearance: an overlay picture can't be drawn: ") + ex.what());
        return std::nullopt;
    }
}

namespace {

// The first gender and species a collar's record is for.
struct CollarWearer {
    std::uint32_t gender = 0, species = 0;
};

CollarWearer collarWearer(const ts2::scene::CatalogPart& collar) {
    constexpr std::uint32_t kFemale = 1, kMale = 2, kLargeDog = 2, kSmallDog = 4, kCat = 8;
    return {(collar.gender & kFemale) != 0 ? kFemale : kMale,
            (collar.species & kLargeDog) != 0   ? kLargeDog
            : (collar.species & kSmallDog) != 0 ? kSmallDog
                                                : kCat};
}

} // namespace

std::optional<LotLife::CollarPicturePet> LotLife::addCollarPicturePet(ts2::scene::Scene& scene, const ts2::scenegraph::Link& collar) {
    const auto* part = ts2::scene::findPart(outfitCatalog_.get(), collar);
    if (part == nullptr) {
        return std::nullopt;
    }
    const auto [gender, species] = collarWearer(*part);
    const auto view = ts2::scene::petPictureView(assets_, species, "face");
    if (!view) {
        return std::nullopt;
    }
    try {
        const std::filesystem::path file = std::format("collar picture {} {}.package", species, part->family);
        if (collarPicturePets_.insert(file).second) {
            ts2::sim::PetLookParts parts;
            parts.look = ts2::sim::collarPictureLook(assets_, gender, species, ts2::scene::dashedGuid(part->family));
            parts.materialCounter = ts2::hash::crc32(file.string());  // so no two of these pets share a material's name
            assets_.addCharacterPackage(file, ts2::dbpf::writeImage(ts2::sim::petLookPackage(assets_, parts)));
        }
        const ts2::scene::Assets::CharacterInUse inUse(assets_, file);
        const ts2::scene::SimLook look = ts2::scene::simLook(assets_, file);
        for (const auto& problem : look.problems) {
            ts2::diag::warnOnce("Buy Collar: a collar picture's pet: " + problem);
        }
        if (look.parts.empty()) {
            return std::nullopt;
        }
        const std::string pose = ts2::scene::petPicturePose(species);
        return CollarPicturePet{objectMaterials_.pictureSim(look, "picture", ts2::scene::Transform{}, scene.groundLevel, pose, scene, freeSimInstances_),
                                *view, pose};
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Buy Collar: a collar's picture can't be drawn: ") + ex.what());
        return std::nullopt;
    }
}

std::string LotLife::petOverlayPictureName(const ts2::scenegraph::Link& overlay) {
    constexpr std::uint32_t kAdult = 8;
    const auto* part = ts2::scene::findPart(outfitCatalog_.get(), overlay);
    if (part == nullptr) {
        return {};
    }
    const auto [gender, species] = collarWearer(*part);
    return ts2::scene::overlayPictureName(outfitCatalog_.get(), kAdult, gender, part->family, part->hairTone, species);
}

std::optional<ts2::scene::Actor> LotLife::addHeadPictureSim(ts2::scene::Scene& scene, std::uint32_t age, const ts2::scene::MadeLook& made) {
    try {
        const ts2::scene::SimLook look = ts2::scene::madeSimLook(assets_, outfitCatalog_.get(), made, kEverydayOutfit);
        for (const auto& problem : look.problems) {
            ts2::diag::warnOnce("Create a Sim: a head picture's Sim: " + problem);
        }
        if (look.parts.empty()) {
            return std::nullopt;
        }
        return objectMaterials_.pictureSim(look, "picture", ts2::scene::Transform{}, scene.groundLevel,
                                    ts2::scene::picturePose(ts2::scene::pictureAge(age)), scene, freeSimInstances_);
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Create a Sim: a head picture can't be drawn: ") + ex.what());
        return std::nullopt;
    }
}

std::optional<ts2::scene::Actor> LotLife::addHairPictureSim(ts2::scene::Scene& scene, std::uint32_t age, std::uint32_t gender,
                                                            const ts2::scenegraph::Link& hair) {
    try {
        const ts2::scene::SimLook look = ts2::scene::hairPictureLook(assets_, outfitCatalog_.get(), age, gender, hair);
        for (const auto& problem : look.problems) {
            ts2::diag::warnOnce("Change Appearance: a hair picture's Sim: " + problem);
        }
        if (look.parts.empty()) {
            return std::nullopt;
        }
        return objectMaterials_.pictureSim(look, "picture", ts2::scene::Transform{}, scene.groundLevel,
                                    ts2::scene::picturePose(ts2::scene::pictureAge(age)), scene, freeSimInstances_);
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Change Appearance: a hair picture can't be drawn: ") + ex.what());
        return std::nullopt;
    }
}

ts2::sim::OutfitLook LotLife::lookToSave(std::int16_t neighbor, const ts2::scene::AgeData& data) const {
    ts2::sim::OutfitLook look;
    look.properties = data.properties;
    look.keepsResourceList = !looksRebuilt_.contains(neighbor);
    if (const auto& s = data.skeleton) {
        look.skeleton = ts2::dbpf::ResourceKey{s->type, s->group, s->instance, s->instanceHigh};
    }
    for (const auto& [key, parts] : data.lists) {
        auto& keys = look.lists[key];
        for (const auto& p : parts) {
            keys.push_back({p.type, p.group, p.instance, p.instanceHigh});
        }
    }
    return look;
}

std::vector<LotLife::ChangedLook> LotLife::changedLooks() {
    std::vector<ChangedLook> out;
    for (const std::int16_t neighbor : looksChanged_) {
        const auto file = sim_->characterFile(neighbor);
        const auto aged = agedData_.find(neighbor);
        if (!file || aged == agedData_.end()) {
            continue;
        }
        out.push_back(changedLook(neighbor, aged->second, *file));
    }
    return out;
}

LotLife::ChangedLook LotLife::changedLook(std::int16_t neighbor, const ts2::scene::AgeData& data, const std::filesystem::path& file) {
    ChangedLook changed;
    changed.neighbor = neighbor;
    changed.file = file;
    changed.look = lookToSave(neighbor, data);
    if (const auto picked = pickedFaces_.find(neighbor); picked != pickedFaces_.end()) {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, lookFile(neighbor).value_or(file));
        if (picked->second.shape) {
            changed.reshaped = reshapedParts(data, picked->second);
        } else {
            changed.face = savedFace(data, picked->second);
        }
        const std::size_t meshOverlays = changed.reshaped ? changed.reshaped->meshOverlays.size()
                                         : changed.face   ? changed.face->meshOverlays.size()
                                                          : 0;
        if (const auto* saved = sim_->world().neighbor(neighbor)) {
            changed.guid = saved->guid;
        }
        constexpr std::uint32_t kFacePart = 2, kPartProperties = 0xEBCF3E27, kOwnGroup = 0xFFFFFFFF;
        const ts2::dbpf::ResourceKey ownFace{kPartProperties, kOwnGroup, 1, 0};
        for (const auto& [key, keys] : changed.look.lists) {
            if ((changed.face || changed.reshaped) && (key & 0xFFFF) == kFacePart && !keys.empty() && keys.front().type == kPartProperties &&
                keys.front().group == kOwnGroup) {
                auto& listed = changed.faceLists[key];
                listed.assign(1, ownFace);
                for (std::size_t k = 0; k < meshOverlays; ++k) {
                    listed.push_back({kPartProperties, kOwnGroup, static_cast<std::uint32_t>(k + 2), 0});
                }
            }
        }
    }
    return changed;
}

std::vector<std::uint8_t> LotLife::withNewFace(std::span<const std::uint8_t> characterFile, const ChangedLook& changed,
                                               const std::set<std::uint64_t>& takenMaterials) {
    ts2::sim::OutfitLook withFace = changed.look;
    for (const auto& [key, keys] : changed.faceLists) {
        withFace.lists[key] = keys;
    }
    const auto dressed = ts2::sim::rewriteOutfitLook(characterFile, withFace);
    if (!changed.reshaped) {
        return ts2::sim::rebuildFace(dressed, *changed.face, changed.guid, takenMaterials);
    }
    ts2::sim::MadeLookParts parts = *changed.reshaped;
    parts.materialCounter = changed.guid;
    parts.takenMaterials = takenMaterials;
    return reshapedCharacterFile(dressed, parts);
}

// What plastic surgery's face is saved from: the shape, with the overlays the Sim wears sorted by kind.
ts2::sim::MadeLookParts LotLife::reshapedParts(const ts2::scene::AgeData& data, const PickedFace& picked) {
    constexpr std::uint32_t kEyebrows = 1, kEyes = 3, kTextureOverlay = 0x2C1FD8A1;
    const auto number = [&](const char* name) { return ts2::propset::number(data.properties, name); };
    const std::uint32_t age = number("age"), gender = number("gender"), species = number("species") != 0 ? number("species") : 1;
    const auto& catalog = outfitCatalog_.get();
    ts2::sim::MadeLookParts parts;
    parts.data = data;
    parts.faceShape = picked.shape;
    parts.faceHairTone = picked.hairTone;
    parts.laterAges = picked.everyAge;
    bool eyesListed = false;
    for (const auto& family : picked.families) {
        std::uint32_t kind = ~0u;
        for (const auto& o : catalog.faceOverlays) {
            if (o.key.type == kTextureOverlay && o.family == family && (o.age & age) && (o.gender & gender) && (o.species & species)) {
                kind = o.subtype;
                break;
            }
        }
        const std::string guid = ts2::sim::dashedGuid(family);
        if (kind == kEyes) {
            eyesListed = true;
        } else if (kind == kEyebrows && parts.browFamily.empty()) {
            parts.browFamily = guid;
            parts.browFirst = !eyesListed;
        } else {
            if (kind != ~0u) {
                parts.facialHairFamilies.push_back(guid);
            }
            parts.overlayOrder.push_back(guid);
        }
    }
    const ts2::scene::FaceTones tones{skinToneOf(data), picked.hairTone};
    for (const auto* overlay : ts2::scene::meshOverlayParts(catalog, age, gender, species, picked.families, tones)) {
        parts.meshOverlays.push_back({overlay->key, ts2::sim::dashedGuid(overlay->family), overlay->category});
    }
    // Jewelry is worn in the outfits that list it, whatever the catalog says of it.
    for (const auto& piece : picked.jewelry) {
        for (const auto* overlay : ts2::scene::meshOverlayParts(catalog, age, gender, species, {piece.family}, tones)) {
            parts.meshOverlays.push_back({overlay->key, ts2::sim::dashedGuid(piece.family), piece.outfits});
            parts.overlayOrder.push_back(ts2::sim::dashedGuid(piece.family));
        }
    }
    return parts;
}

// The face as the game's save writes it: the overlays found as the Sim view finds them, over the
// catalog skin face material of the Sim's age, gender and skin tone.
std::optional<ts2::sim::FaceOverlays> LotLife::savedFace(const ts2::scene::AgeData& data, const PickedFace& picked) {
    const auto number = [&](const char* name) {
        const auto it = data.properties.find(name);
        return it != data.properties.end() ? static_cast<std::uint32_t>(std::strtoul(it->second.c_str(), nullptr, 10)) : 0u;
    };
    const ts2::scene::FaceTones tones{skinToneOf(data), picked.hairTone};
    const auto base = ts2::scene::baseFaceMaterial(assets_, number("age"), number("gender"), tones.skin);
    if (!base) {
        ts2::diag::warning("save: a Sim's new face is left out: the catalog has no skin face for it");
        return std::nullopt;
    }
    ts2::sim::FaceOverlays face;
    try {
        face.baseMaterial = ts2::scenegraph::parseMaterial(*base).name;
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("save: a Sim's new face is left out: its skin face material can't be read: ") + ex.what());
        return std::nullopt;
    }
    if (face.baseMaterial.ends_with("_txmt")) {
        face.baseMaterial.resize(face.baseMaterial.size() - 5);
    }
    for (auto& layer : ts2::scene::faceOverlayLayers(assets_, outfitCatalog_.get(), number("age"), number("gender"), number("species"),
                                                     picked.families, tones)) {
        face.layers.push_back({std::move(layer.texture), std::move(layer.material)});
    }
    auto families = picked.families;
    std::map<std::string, std::uint32_t> jewelryOutfits;
    for (const auto& piece : picked.jewelry) {
        families.push_back(piece.family);
        jewelryOutfits.emplace(piece.family, piece.outfits);
    }
    for (const auto& family : families) {
        face.families.push_back(ts2::sim::dashedGuid(family));
    }
    if (!picked.hairTone.empty()) {
        face.hairTone = ts2::sim::dashedGuid(picked.hairTone);
    }
    std::string problem;
    auto fitted = ts2::scene::fittedFaceOverlays(assets_, outfitCatalog_.get(), data, families, picked.hairTone, problem);
    if (!fitted) {
        ts2::diag::warning("save: a Sim's new face is left out: " + problem);
        return std::nullopt;
    }
    for (auto& overlay : *fitted) {
        ts2::sim::FaceOverlays::MeshOverlay out;
        out.node = std::move(overlay.pieces.node);
        out.mesh = std::move(overlay.pieces.mesh);
        out.positions = std::move(overlay.positions);
        for (auto& subset : overlay.pieces.subsets) {
            out.subsets.emplace_back(std::move(subset.subset), std::move(subset.material));
        }
        // A piece of jewelry is worn in the outfits that list it, whatever the catalog says of it.
        const auto outfits = jewelryOutfits.find(overlay.part.family);
        out.category = outfits != jewelryOutfits.end() ? outfits->second : overlay.part.category;
        face.meshOverlays.push_back(std::move(out));
    }
    if (!face.meshOverlays.empty()) {
        // A toddler, child or baby has a skeleton of its own, every older age the adult's.
        const std::uint32_t age = number("age");
        int ageNumber = 3;
        for (const int n : {0, 1, 5}) {
            if (ts2::sim::baseFaceAgeFlag(n) == age) {
                ageNumber = n;
            }
        }
        constexpr std::uint32_t kModelType = 0xE519C933;
        const auto skeleton = assets_.byName(kModelType, ts2::sim::skeletonModelName(ageNumber));
        if (!skeleton) {
            ts2::diag::warning("save: a Sim's new face is left out: its skeleton model isn't in the catalog");
            return std::nullopt;
        }
        face.skeleton = *skeleton;
    }
    return face;
}

// The game dresses a copy of the Sim in its try-on outfit (0x400): the outfit open in the editor
// with the hair picked, its glasses on whatever the outfit, and only that outfit's jewelry.
std::optional<ts2::scene::Actor> LotLife::addSimViewSim(ts2::scene::Scene& scene, const AppearanceHairs& sim,
                                                        const ts2::scene::AppearanceLook& picked) {
    constexpr std::uint32_t kTryOn = 0x400;
    try {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, sim.characterFile);
        ts2::scene::AgeData data = sim.data;
        ts2::scene::wearHairs(data, outfitCatalog_.get(), picked.hairs, picked.hairTone);
        std::erase_if(data.lists, [](const auto& list) { return (list.first >> 16) == kTryOn; });
        for (const std::uint32_t part : {0x01u, 0x04u, 0x08u, 0x10u}) {
            if (const auto worn = data.lists.find(picked.outfit << 16 | part); worn != data.lists.end()) {
                data.lists[kTryOn << 16 | part] = worn->second;
            }
        }
        ts2::scene::JewelryLists jewelry;
        if (const auto worn = picked.jewelry.find(picked.outfit); worn != picked.jewelry.end()) {
            jewelry[kTryOn] = worn->second;
            data.lists[kTryOn << 16 | 0x20] = worn->second;
        }
        ts2::scene::SimLook look = ts2::scene::simLook(assets_, data, kTryOn);
        for (const auto& problem : look.problems) {
            ts2::diag::warnOnce("Change Appearance: the Sim view's Sim: " + problem);
        }
        constexpr std::uint32_t kEverydayFace = 0x00010002;
        if (const auto faces = data.lists.find(kEverydayFace); faces != data.lists.end() && !faces->second.empty()) {
            wearFace(look, {ts2::scene::facePartMaterial(assets_, faces->second.front()), picked.faceFamilies, picked.faceTone,
                            ts2::scene::wornJewelry(outfitCatalog_.get(), jewelry), picked.faceShape,
                            "view" + std::to_string(++shapesNamed_)});
        }
        if (look.parts.empty()) {
            return std::nullopt;
        }
        auto actor = objectMaterials_.pictureSim(look, "view", ts2::scene::Transform{}, scene.groundLevel, ts2::scene::simViewPose(look.age), scene,
                                          freeSimInstances_);
        shapeNeighbor(actor, sim.neighbor);
        return actor;
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Change Appearance: the Sim view's Sim can't be built: ") + ex.what());
        return std::nullopt;
    }
}

std::optional<ts2::scene::Actor> LotLife::addPieHeadSim(ts2::scene::Scene& scene, std::int16_t simId, ts2::scene::PoseJoints& wornJoints) {
    // Pets' heads have two parts more.
    constexpr std::uint32_t kPeople = ts2::scene::kHairPart | ts2::scene::kFacePart, kPets = kPeople | 0x280;
    constexpr int kSpecies = 0xBA;
    const auto* sim = sim_->world().find(simId);
    auto made = sim != nullptr ? copyDrawnSim(scene, simId, sim->personData[kSpecies] > 0 ? kPets : kPeople, {}) : std::nullopt;
    const auto drawn = std::find_if(scene.actors.begin(), scene.actors.end(),
                                    [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(simId); });
    if (!made || drawn == scene.actors.end()) {
        return made;
    }
    // What lies in a worn object, and not in the Sim's own slot, stays out.
    constexpr std::size_t kContainer = 2;
    for (const auto& h : drawn->held) {
        if (h.instance >= scene.instances.size() || scene.instances[h.instance].hidden || !ts2::scene::wornOnHead(*made->rig, h.node)) {
            continue;
        }
        const auto* object = sim_->world().find(static_cast<std::int16_t>(scene.instances[h.instance].object));
        if (object == nullptr || object->data[kContainer] != simId) {
            continue;
        }
        const std::size_t copied = copyForPicture(scene, h.instance, {});
        made->held.push_back({copied, h.node, h.offset, h.joints});
        if (pose_ == nullptr || !h.joints.empty()) {
            continue;
        }
        const auto posed = std::find_if(pose_->joints.begin(), pose_->joints.end(), [&](const auto& j) { return j.first == h.instance; });
        if (posed != pose_->joints.end()) {
            wornJoints.emplace_back(copied, posed->second);
        }
    }
    return made;
}

std::size_t LotLife::copyForPicture(ts2::scene::Scene& scene, std::size_t from, const ts2::scene::Transform& place) {
    ts2::scene::Instance instance = scene.instances[from];
    instance.name = "picture";
    instance.transform = place;
    instance.object = 0;
    instance.hidden = true;
    if (!freeSimInstances_.empty() && freeSimInstances_.back() < scene.instances.size()) {
        const std::size_t at = freeSimInstances_.back();
        freeSimInstances_.pop_back();
        scene.instances[at] = std::move(instance);
        return at;
    }
    scene.instances.push_back(std::move(instance));
    return scene.instances.size() - 1;
}

std::optional<ts2::scene::Actor> LotLife::addPhotoSim(ts2::scene::Scene& scene, std::int16_t simId, const ts2::scene::Transform& place) {
    constexpr std::uint32_t kPeopleParts = 0x3F;
    return copyDrawnSim(scene, simId, kPeopleParts, place);
}

std::optional<ts2::scene::Actor> LotLife::copyDrawnSim(ts2::scene::Scene& scene, std::int16_t simId, std::uint32_t parts,
                                                       const ts2::scene::Transform& place) {
    const auto found = std::find_if(scene.actors.begin(), scene.actors.end(),
                                    [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(simId); });
    const auto* sim = sim_->world().find(simId);
    if (simId <= 0 || sim == nullptr || found == scene.actors.end() || !found->rig) {
        return std::nullopt;
    }
    ts2::scene::Actor made;
    made.rig = found->rig;
    made.age = found->age;
    made.gender = found->gender;
    made.species = found->species;
    made.lifeStates = found->lifeStates;
    made.place = place;
    made.heldMorphs = found->heldMorphs;
    for (const auto& s : found->skinned) {
        if ((s.part & parts) != 0 && s.instance < scene.instances.size()) {
            made.skinned.push_back({copyForPicture(scene, s.instance, place), s.nodes, s.part});
        }
    }
    return made.skinned.empty() ? std::nullopt : std::optional(std::move(made));
}

// The view shows the outfit in the game's scratch outfit category 0x400, which the Sim never wears.
std::optional<ts2::scene::Actor> LotLife::addPlanOutfitSim(ts2::scene::Scene& scene, const AppearanceHairs& sim,
                                                           const std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>& planned) {
    constexpr std::uint32_t kScratch = 0x400;
    try {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, sim.characterFile);
        ts2::scene::AgeData data = sim.data;
        std::erase_if(data.lists, [](const auto& list) { return (list.first >> 16) == kScratch; });
        for (const auto& [part, keys] : planned) {
            data.lists[kScratch << 16 | part] = keys;
        }
        ts2::scene::SimLook look = ts2::scene::simLook(assets_, data, kScratch);
        for (const auto& problem : look.problems) {
            ts2::diag::warnOnce("Plan Outfit: the Sim view's Sim: " + problem);
        }
        wearPickedFace(sim.neighbor, look);
        if (look.parts.empty()) {
            return std::nullopt;
        }
        auto actor = objectMaterials_.pictureSim(look, "view", ts2::scene::Transform{}, scene.groundLevel, ts2::scene::simViewPose(look.age), scene,
                                          freeSimInstances_);
        shapeNeighbor(actor, sim.neighbor);
        return actor;
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Plan Outfit: the Sim view's Sim can't be built: ") + ex.what());
        return std::nullopt;
    }
}

std::optional<ts2::scene::Actor> LotLife::addClothingPictureSim(ts2::scene::Scene& scene, std::uint32_t age, std::uint32_t gender,
                                                                const ts2::scenegraph::Link& piece) {
    try {
        const ts2::scene::SimLook look = ts2::scene::clothingPictureLook(assets_, outfitCatalog_.get(), age, gender, piece);
        for (const auto& problem : look.problems) {
            ts2::diag::warnOnce("Plan Outfit: a clothing picture's Sim: " + problem);
        }
        if (look.parts.empty()) {
            return std::nullopt;
        }
        const auto pictureAge = ts2::scene::pictureAge(age);
        return objectMaterials_.pictureSim(look, "picture", ts2::scene::Transform{}, scene.groundLevel,
                                    ts2::scene::clothingPicturePose(pictureAge, pieceParts(piece)), scene, freeSimInstances_);
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Plan Outfit: a clothing picture can't be drawn: ") + ex.what());
        return std::nullopt;
    }
}

std::optional<ts2::scene::Actor> LotLife::addShopViewSim(ts2::scene::Scene& scene, std::uint32_t age, std::uint32_t gender,
                                                         const std::vector<ts2::scenegraph::Link>& pieces,
                                                         const std::optional<ts2::scenegraph::Link>& hair, const std::vector<std::string>& families) {
    try {
        ts2::scene::SimLook look = ts2::scene::shopViewLook(assets_, outfitCatalog_.get(), age, gender, pieces, hair);
        ts2::scene::wearMeshOverlays(assets_, outfitCatalog_.get(), look, families, {});
        for (const auto& problem : look.problems) {
            ts2::diag::warnOnce("A shop window: the figure trying clothes or jewelry on: " + problem);
        }
        if (look.parts.empty()) {
            return std::nullopt;
        }
        return objectMaterials_.pictureSim(look, "view", ts2::scene::Transform{}, scene.groundLevel, ts2::scene::simViewPose(look.age), scene,
                                    freeSimInstances_);
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("A shop window: the figure trying clothes or jewelry on can't be built: ") + ex.what());
        return std::nullopt;
    }
}

std::optional<ts2::scene::PictureView> LotLife::clothingPictureView(std::uint32_t age, const ts2::scenegraph::Link& piece) {
    return ts2::scene::casPictureView(assets_, ts2::scene::pictureAge(age), ts2::scene::clothingPictureShot(pieceParts(piece)));
}

std::string LotLife::clothingPictureName(std::uint32_t age, std::uint32_t gender, const ts2::scenegraph::Link& piece) {
    const auto* part = ts2::scene::findPart(outfitCatalog_.get(), piece);
    return part != nullptr ? ts2::scene::clothingPictureName(age, gender, *part) : std::string();
}

std::optional<std::pair<std::uint32_t, std::uint32_t>> LotLife::shopPictureSim(const ts2::scenegraph::Link& piece) {
    constexpr std::uint32_t kFemale = 1, kMale = 2;
    const auto* part = ts2::scene::findPart(outfitCatalog_.get(), piece);
    if (part != nullptr) {
        for (const std::uint32_t age : {0x01U, 0x02U, 0x04U, 0x40U, 0x08U, 0x10U}) {
            if ((part->age & age) != 0) {
                return std::pair{age, (part->gender & kFemale) != 0 ? kFemale : kMale};
            }
        }
    }
    return std::nullopt;
}

std::uint32_t LotLife::pieceProduct(const ts2::scenegraph::Link& piece) {
    constexpr std::uint32_t kNoPack = 0xFFFF;
    const auto* part = ts2::scene::findPart(outfitCatalog_.get(), piece);
    return part != nullptr ? part->product : kNoPack;
}

std::uint32_t LotLife::pieceMark(const ts2::scenegraph::Link& piece) {
    constexpr std::uint32_t kNoPack = 0xFFFF;
    const auto* part = ts2::scene::findPart(outfitCatalog_.get(), piece);
    return part != nullptr ? ts2::scene::markedProduct(*part) : kNoPack;
}

std::optional<ts2::scene::Actor> LotLife::addEverydaySim(ts2::scene::Scene& scene, std::int16_t simId, bool fromData) {
    constexpr std::uint32_t kEveryday = 0x01;
    constexpr std::size_t kCurrentOutfit = 0x08, kSourceGuidLow = 0x77, kSourceGuidHigh = 0x78;
    const auto* sim = sim_->world().find(simId);
    if (sim == nullptr || !sim->isPerson() || sim->personData.size() <= kSourceGuidHigh) {
        return std::nullopt;
    }
    const bool everyday = ts2::sim::SimObject::OutfitChange{sim->personData[kCurrentOutfit], std::nullopt}.categoryFlag() == kEveryday &&
                          sim->personData[kSourceGuidLow] == 0 && sim->personData[kSourceGuidHigh] == 0;
    const std::int16_t neighbor = sim_->world().neighborIdOf(*sim);
    const auto file = neighbor != 0 ? lookFile(neighbor) : std::nullopt;
    // Only a Sim with a character file changes outfits, so any other wears its everyday one.
    if ((everyday && !fromData) || !file) {
        return std::nullopt;
    }
    try {
        const ts2::scene::Assets::CharacterInUse inUse(assets_, *file);
        const auto working = outfitData_.find(neighbor);
        const auto aged = agedData_.find(neighbor);
        ts2::scene::SimLook look = working != outfitData_.end() ? ts2::scene::simLook(assets_, working->second, kEveryday)
                                   : aged != agedData_.end()    ? ts2::scene::simLook(assets_, aged->second, kEveryday)
                                                                : ts2::scene::simLook(assets_, *file, kEveryday);
        wearPickedFace(neighbor, look);
        if (look.parts.empty()) {
            return std::nullopt;
        }
        auto actor = objectMaterials_.pictureSim(look, "portrait", ts2::scene::Transform{}, scene.groundLevel,
                                          ts2::scene::standingIdle(assets_, look.age, look.species), scene, freeSimInstances_);
        shapeBody(actor, *sim);
        return actor;
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("portraits: a Sim's everyday outfit can't be built: ") + ex.what());
        return std::nullopt;
    }
}

bool LotLife::isMadeHuman(std::int16_t neighbor) const {
    const auto* saved = neighbor != 0 ? sim_->world().neighbor(neighbor) : nullptr;
    return saved != nullptr && saved->madeAs && !ts2::sim::isPet(*saved) && !sim_->characterFile(neighbor);
}

std::vector<ts2::scenegraph::Link> LotLife::neighborOutfits(std::int16_t neighbor) {
    constexpr std::uint32_t kOwnAgeData = 1;
    const auto* saved = sim_->world().neighbor(neighbor);
    // What a newborn brings is not known yet.
    if (saved == nullptr || (!sim_->characterFile(neighbor) && saved->parentA != 0 && !saved->madeAs)) {
        return {};
    }
    std::vector<ts2::scene::AgeData> looks;
    try {
        if (isMadeHuman(neighbor)) {
            looks.push_back(madeLook(neighbor, *saved->madeAs)->data);
        } else if (const auto pet = madePet(neighbor)) {
            looks.push_back(ts2::scene::readAgeData(ts2::propset::parse(ts2::propset::writeBinary(pet->parts.look.ageData)), {}));
        } else {
            looks = outfitAgeData(saved->guid, kOwnAgeData);
        }
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("neighbor {} brings no clothes along: {}", neighbor, ex.what()));
    }
    std::vector<const ts2::scene::AgeData*> each;
    for (const auto& look : looks) {
        each.push_back(&look);
    }
    return ts2::sim::broughtOutfits(each, outfitCatalog_.get());
}

bool LotLife::looksFromObject(const ts2::sim::SimObject& sim) const {
    constexpr std::int16_t kBabyLifeStage = 1;
    const std::int16_t neighbor = sim_->world().neighborIdOf(sim);
    const auto* saved = neighbor != 0 ? sim_->world().neighbor(neighbor) : nullptr;
    return saved != nullptr && !saved->madeAs && !ts2::sim::isPet(*saved) && !lookFile(neighbor) && sim.group != 0 &&
           sim.personData[ts2::sim::kLifeStagePersonData] != kBabyLifeStage;
}

std::optional<ts2::scene::Actor> LotLife::addFamilyPictureSim(ts2::scene::Scene& scene, std::int16_t neighbor, const ts2::scene::Transform& place) {
    constexpr std::uint32_t kEveryday = 0x01;
    const auto file = lookFile(neighbor);
    const bool made = isMadeHuman(neighbor);
    if (!file && !made) {
        return std::nullopt;
    }
    try {
        std::optional<ts2::scene::Assets::CharacterInUse> inUse;
        if (file) {
            inUse.emplace(assets_, *file);
        }
        const auto working = outfitData_.find(neighbor);
        const auto aged = agedData_.find(neighbor);
        ts2::scene::SimLook look = working != outfitData_.end() ? ts2::scene::simLook(assets_, working->second, kEveryday)
                                   : aged != agedData_.end()    ? ts2::scene::simLook(assets_, aged->second, kEveryday)
                                   : made ? ts2::scene::madeSimLook(assets_, outfitCatalog_.get(), *madeLook(neighbor, *sim_->world().neighbor(neighbor)->madeAs), kEverydayOutfit)
                                          : ts2::scene::simLook(assets_, *file, kEveryday);
        wearPickedFace(neighbor, look);
        if (look.parts.empty()) {
            return std::nullopt;
        }
        auto actor = objectMaterials_.pictureSim(look, "familyPicture", place, scene.groundLevel, ts2::scene::standingIdle(assets_, look.age, look.species),
                                          scene, freeSimInstances_);
        shapeNeighbor(actor, neighbor);
        return actor;
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("family picture: a Sim can't be built: ") + ex.what());
        return std::nullopt;
    }
}

std::optional<ts2::sim::FamilyPicture> LotLife::familyPicture() const {
    const auto& world = sim_->world();
    const auto family = world.lotNumber() ? world.familyAtHomeOn(*world.lotNumber()) : std::nullopt;
    if (!family) {
        return std::nullopt;
    }
    constexpr std::size_t kSpecies = 0xBA;
    std::vector<ts2::sim::FamilyPictureSim> members;
    for (const std::uint32_t guid : world.familyMemberGuids(*family)) {
        const std::int16_t id = world.neighborIdWithGuid(guid);
        if (id == 0) {
            continue;
        }
        // A Sim on the lot has its own person data, which the neighbor's copy takes at the save.
        const auto* onLot = world.nextAfter(0, [&](const ts2::sim::SimObject& o) { return o.isPerson() && world.neighborIdOf(o) == id; });
        const auto value = [&](std::size_t i) -> std::int16_t {
            if (onLot != nullptr) {
                return i < onLot->personData.size() ? onLot->personData[i] : 0;
            }
            return world.neighborPersonValue(id, i);
        };
        members.push_back({id, guid, value(kSpecies), value(ts2::sim::kLifeStagePersonData), value(ts2::sim::kGenderPersonData)});
    }
    if (members.empty()) {
        return std::nullopt;
    }
    ts2::sim::FamilyPictureFacts facts;
    facts.ties = [&](std::int16_t id, ts2::famt::TieType type) { return world.familyTies(id, type); };
    facts.relationship = [&](std::int16_t from, std::int16_t to) -> std::optional<std::vector<std::int32_t>> {
        const auto* values = world.neighborRelationshipValues(from, to);
        return values != nullptr ? std::optional(*values) : std::nullopt;
    };
    return ts2::sim::arrangeFamilyPicture(members, facts);
}

std::optional<ts2::scene::PictureView> LotLife::hairPictureView(std::uint32_t age) {
    return ts2::scene::hairPictureView(assets_, ts2::scene::pictureAge(age));
}

std::optional<ts2::scene::PictureView> LotLife::overlayPictureView(std::uint32_t age, const std::string& shot) {
    return ts2::scene::casPictureView(assets_, ts2::scene::pictureAge(age), shot);
}

std::string LotLife::overlayPictureName(std::uint32_t age, std::uint32_t gender, const std::string& family, const std::string& hairTone) {
    return ts2::scene::overlayPictureName(outfitCatalog_.get(), age, gender, family, hairTone);
}

std::optional<ts2::scene::FamilyPictureStage> LotLife::familyPictureStage(const std::string& camera) {
    return ts2::scene::familyPictureStage(assets_, camera);
}

void LotLife::removePictureSim(ts2::scene::Scene& scene, const ts2::scene::Actor& actor) {
    for (const auto& s : actor.skinned) {
        freeSimInstance(scene, s.instance);
    }
    for (const auto& h : actor.held) {
        freeSimInstance(scene, h.instance);
    }
}

} // namespace app
