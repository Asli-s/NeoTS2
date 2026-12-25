#include "lot_life.hpp"

#include "diag/log.hpp"
#include "formats/hash.hpp"
#include "scene/catalog_bins.hpp"
#include "sim/hood_save.hpp"
#include "sim/pet_file.hpp"
#include "sim/pet_look_edit.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace app {

namespace {

constexpr std::uint32_t kFirstFileNumber = 0x6F000000;

std::vector<std::uint8_t> readCharacter(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

std::optional<std::filesystem::path> LotLife::lookFile(std::int16_t neighbor) const {
    if (const auto changed = changedPets_.find(neighbor); changed != changedPets_.end()) {
        return changed->second.name;
    }
    return sim_->characterFile(neighbor);
}

void LotLife::petLookSaved(std::int16_t neighbor) {
    if (const auto changed = changedPets_.find(neighbor); changed != changedPets_.end()) {
        changed->second.bytes.clear();
    }
}

const std::vector<std::uint8_t>* LotLife::changedCharacter(std::int16_t neighbor) const {
    const auto changed = changedPets_.find(neighbor);
    return changed != changedPets_.end() && !changed->second.bytes.empty() ? &changed->second.bytes : nullptr;
}

std::optional<ts2::sim::PetLook> LotLife::petLook(std::int16_t neighbor) {
    try {
        if (const auto file = sim_->characterFile(neighbor)) {
            const auto* changed = changedCharacter(neighbor);
            auto package = changed != nullptr ? ts2::dbpf::Package(std::span<const std::uint8_t>(*changed)) : ts2::dbpf::Package(*file);
            auto look = ts2::sim::petLookOf(package);
            // A pet that grew up since the save has another age and skeleton than its file.
            if (const auto aged = agedData_.find(neighbor); look && aged != agedData_.end() && aged->second.skeleton) {
                look->skeleton = *aged->second.skeleton;
                const std::uint32_t age = ts2::propset::number(aged->second.properties, "age");
                if (const auto own = std::ranges::find(look->ageData, "age", &ts2::propset::Property::name); own != look->ageData.end() && age != 0) {
                    own->word = age;
                    look->stages.insert(age);
                }
            }
            return look;
        }
        if (const auto made = madePet(neighbor)) {
            return made->parts.look;
        }
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("neighbor {}: the pet's look can't be read: {}", neighbor, ex.what()));
    }
    return std::nullopt;
}

bool LotLife::changePetLook(std::int16_t neighbor, const ts2::sim::PetLook& look) {
    auto& world = sim_->world();
    const auto* saved = world.neighbor(neighbor);
    if (saved == nullptr) {
        return false;
    }
    try {
        // The package index keeps the first package under a name, so each change has its own.
        ChangedPet changed;
        changed.name = std::format("changed pet {} {}.package", neighbor, ++petLooksMade_);
        const auto genes = ts2::sim::petGenes(assets_, look);
        const auto file = sim_->characterFile(neighbor);
        std::shared_ptr<const SimLoader::MadePet> newMade;
        if (file) {
            ts2::sim::PetLookParts parts;
            parts.look = look;
            parts.group = kFirstFileNumber + static_cast<std::uint16_t>(neighbor);
            parts.materialCounter = saved->guid;
            parts.takenMaterials = ts2::sim::characterMaterials(file->parent_path());
            const auto* before = changedCharacter(neighbor);
            changed.bytes = ts2::sim::withPetLook(assets_, before != nullptr ? *before : readCharacter(*file), parts);
            assets_.addCharacterPackage(changed.name, changed.bytes);
        } else if (const auto made = madePet(neighbor)) {
            SimLoader::MadePet pet = *made;
            pet.name = changed.name;
            pet.parts.look = look;
            assets_.addCharacterPackage(changed.name, ts2::dbpf::writeImage(ts2::sim::petLookPackage(assets_, pet.parts)));
            newMade = std::make_shared<const SimLoader::MadePet>(std::move(pet));
        } else {
            throw std::runtime_error("it has no character file");
        }
        const ts2::scene::Assets::CharacterInUse inUse(assets_, changed.name);
        auto data = ts2::scene::characterAgeData(assets_, changed.name);
        if (!data) {
            throw std::runtime_error("its new look can't be read");
        }
        if (newMade) {
            madePets_[saved->guid] = std::move(newMade);
        }
        agedData_.insert_or_assign(neighbor, std::move(*data));
        outfitData_.erase(neighbor);
        if (file) {
            looksChanged_.insert(neighbor);
        }
        changedPets_.insert_or_assign(neighbor, std::move(changed));
        world.changePetGenes(neighbor, genes);
        constexpr std::uint16_t kSimOnLot = 0;
        constexpr std::size_t kCurrentOutfit = 0x08;
        if (auto* pet = world.find(world.neighborData(neighbor, kSimOnLot).value_or(0)); pet != nullptr && pet->personData.size() > kCurrentOutfit) {
            pet->outfitChange = ts2::sim::SimObject::OutfitChange{pet->personData[kCurrentOutfit], std::nullopt};
        }
        return true;
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("neighbor {}: the pet keeps its look: {}", neighbor, ex.what()));
        return false;
    }
}

std::vector<LotLife::PetOverlay> LotLife::petOverlays(const ts2::scene::pet::Wearer& pet, std::uint32_t household,
                                                      const std::vector<std::uint32_t>& subtypes, const std::vector<std::uint32_t>& bins) {
    constexpr std::uint32_t kCollar = 5;
    ts2::scene::OverlayQuery query;
    query.age = pet.age;
    query.gender = pet.gender;
    query.species = pet.species;
    std::vector<PetOverlay> out;
    for (const auto* o : ts2::scene::builderOverlays(cosmetics(), query)) {
        if (std::ranges::find(subtypes, o->subtype) == subtypes.end() || (!bins.empty() && std::ranges::find(bins, o->bin) == bins.end()) ||
            (o->subtype == kCollar && !sim_->world().familyWardrobeHas(household, o->key)) ||
            std::ranges::any_of(out, [&](const PetOverlay& listed) { return listed.part->family == o->family; })) {
            continue;
        }
        const auto icon = cosmeticIcons_.find(o);
        out.push_back({o, icon != cosmeticIcons_.end() ? std::optional(icon->second) : std::nullopt});
    }
    return out;
}

std::string LotLife::petOverlayName(const std::string& family) {
    for (const auto* o : cosmetics()) {
        if (o->family == family) {
            if (const auto name = cosmeticNames_.find(o); name != cosmeticNames_.end()) {
                return name->second;
            }
        }
    }
    return {};
}

std::optional<ts2::scenegraph::Link> LotLife::petOverlayPart(const std::string& family) {
    const auto found = std::ranges::find(cosmetics(), family, &ts2::scene::CatalogPart::family);
    return found != cosmetics().end() ? std::optional((*found)->key) : std::nullopt;
}

std::optional<LotLife::CollarPicturePet> LotLife::addPetLookSim(ts2::scene::Scene& scene, const ts2::sim::PetLook& look) {
    const std::uint32_t species = ts2::propset::number(ts2::propset::parse(ts2::propset::writeBinary(look.ageData)), "species");
    const auto view = ts2::scene::petPictureView(assets_, species, "entiresim");
    if (!view) {
        return std::nullopt;
    }
    try {
        const std::filesystem::path file = std::format("shown pet {}.package", ++petLooksMade_);
        ts2::sim::PetLookParts parts;
        parts.look = look;
        parts.materialCounter = ts2::hash::crc32(file.string());  // so no two of these pets share a material's name
        assets_.addCharacterPackage(file, ts2::dbpf::writeImage(ts2::sim::petLookPackage(assets_, parts)));
        const ts2::scene::Assets::CharacterInUse inUse(assets_, file);
        const ts2::scene::SimLook worn = ts2::scene::simLook(assets_, file);
        for (const auto& problem : worn.problems) {
            ts2::diag::warnOnce("Change Your Pet's Appearance: " + problem);
        }
        if (worn.parts.empty()) {
            return std::nullopt;
        }
        const std::string pose = ts2::scene::petStandPose(species);
        return CollarPicturePet{objectMaterials_.sim(worn, "picture", ts2::scene::Transform{}, scene.groundLevel, pose, scene, freeSimInstances_),
                                *view, pose};
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Change Your Pet's Appearance: a pet can't be drawn: ") + ex.what());
        return std::nullopt;
    }
}

} // namespace app
