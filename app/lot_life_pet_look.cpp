#include "lot_life.hpp"

#include "diag/log.hpp"
#include "formats/hash.hpp"
#include "formats/str.hpp"
#include "scene/catalog_bins.hpp"
#include "scene/jewelry.hpp"
#include "scene/newborn_face.hpp"
#include "scene/outfit_properties.hpp"
#include "sim/character_file.hpp"
#include "sim/hood_save.hpp"
#include "sim/pet_file.hpp"
#include "sim/pet_look_edit.hpp"
#include "sim/young_adult_file.hpp"

#include <algorithm>
#include <atomic>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kFirstFileNumber = 0x6F000000;

std::vector<std::uint8_t> readCharacter(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A name for a character package kept in memory. The package index lasts as long as the game runs and
// keeps the first package under a name, so no two may share one, on any lot.
std::filesystem::path packageName(std::string_view what) {
    static std::atomic<std::uint64_t> made{0};
    return std::format("{} {}.package", what, ++made);
}

} // namespace

std::optional<std::filesystem::path> LotLife::lookFile(std::int16_t neighbor) const {
    if (const auto changed = changedFiles_.find(neighbor); changed != changedFiles_.end()) {
        return changed->second.name;
    }
    return sim_->characterFile(neighbor);
}

void LotLife::noteMaterials(std::span<const std::uint8_t> characterFile) {
    madeMaterials_.merge(ts2::sim::packageMaterials(ts2::dbpf::Package(characterFile)));
}

std::set<std::uint64_t> LotLife::materialsToSkip(const std::filesystem::path& folder) {
    const auto [kept, isNew] = savedMaterials_.try_emplace(folder);
    if (isNew) {
        kept->second = ts2::sim::characterMaterials(folder);
    }
    auto taken = kept->second;
    taken.insert(madeMaterials_.begin(), madeMaterials_.end());
    return taken;
}

// The saved file is read under a name of its own, since the meshes built from the file before the save
// are remembered by its name and can be named the same as the new ones.
void LotLife::characterSaved(std::int16_t neighbor, const std::vector<std::uint8_t>& written) {
    pickedFaces_.erase(neighbor);
    changedFiles_.erase(neighbor);
    savedMaterials_.clear();
    try {
        ChangedFile saved{packageName("saved character"), {}};
        assets_.addCharacterPackage(saved.name, written);
        const ts2::scene::Assets::CharacterInUse inUse(assets_, saved.name);
        auto data = ts2::scene::characterAgeData(assets_, saved.name);
        if (!data) {
            throw std::runtime_error("it has no age data");
        }
        constexpr std::uint32_t kFacePart = 2;
        if (const auto working = outfitData_.find(neighbor); working != outfitData_.end()) {
            for (const auto& [key, parts] : data->lists) {
                if ((key & 0xFFFF) == kFacePart) {
                    working->second.lists[key] = parts;
                }
            }
        }
        agedData_.insert_or_assign(neighbor, std::move(*data));
        changedFiles_.insert_or_assign(neighbor, std::move(saved));
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("neighbor {}: the saved character file can't be read again: {}", neighbor, ex.what()));
    }
}

const std::vector<std::uint8_t>* LotLife::changedCharacter(std::int16_t neighbor) const {
    const auto changed = changedFiles_.find(neighbor);
    return changed != changedFiles_.end() && !changed->second.bytes.empty() ? &changed->second.bytes : nullptr;
}

std::optional<ts2::faceshape::FaceShape> LotLife::savedFaceShape(std::int16_t neighbor, ts2::scene::SavedShape which) const {
    if (const auto* changed = changedCharacter(neighbor)) {
        return ts2::scene::faceShapeOf(std::span<const std::uint8_t>(*changed), which);
    }
    const auto file = sim_->characterFile(neighbor);
    return file ? ts2::scene::faceShapeOf(*file, which) : std::nullopt;
}

std::vector<ts2::scene::CatalogPart> LotLife::ownParts(std::int16_t neighbor, const std::filesystem::path& file) const {
    const auto* changed = changedCharacter(neighbor);
    return changed != nullptr ? ts2::scene::characterParts(*changed) : ts2::scene::characterParts(sim_->characterFile(neighbor).value_or(file));
}

std::optional<LotLife::PickedFace> LotLife::wornFace(std::int16_t neighbor, const ts2::scene::AgeData& data) {
    if (const auto picked = pickedFaces_.find(neighbor); picked != pickedFaces_.end()) {
        return picked->second;
    }
    constexpr std::uint32_t kEverydayFace = 0x00010002;  // an outfit and a part, leakcheck: ok
    const auto faces = data.lists.find(kEverydayFace);
    if (faces == data.lists.end() || faces->second.empty()) {
        return std::nullopt;
    }
    PickedFace face;
    face.material = ts2::scene::facePartMaterial(assets_, faces->second.front());
    if (face.material.empty()) {
        return std::nullopt;
    }
    const auto& catalog = outfitCatalog_.get();
    for (const auto& family : ts2::scene::faceOverlayFamilies(assets_, faces->second.front())) {
        face.families.push_back(ts2::scene::catalogGuid(family));
    }
    face.families = ts2::scene::withoutJewelry(catalog, std::move(face.families));
    face.jewelry = ts2::scene::wornJewelry(catalog, ts2::scene::jewelryLists(data));
    face.hairTone = ts2::scene::faceHairTone(assets_, faces->second.front());
    if (const auto hair = data.properties.find("haircolor"); face.hairTone.empty() && hair != data.properties.end()) {
        face.hairTone = hair->second;
    }
    return face;
}

bool LotLife::makeFileToGrow(std::int16_t neighbor) {
    const auto* saved = sim_->world().neighbor(neighbor);
    if (hoodFolder_.empty() || saved == nullptr) {
        return false;
    }
    const auto pet = madePet(neighbor);
    if (!pet && ts2::sim::isPet(*saved)) {
        return false;
    }
    const auto petLookOf = [&pet](std::int16_t) { return pet ? &pet->parts.look : nullptr; };
    const auto look = [this](std::int16_t id) {
        const auto* made = sim_->world().neighbor(id);
        return made != nullptr && made->madeAs ? madeLook(id, *made->madeAs) : nullptr;
    };
    auto made = ts2::sim::newCharacterFiles(*sim_, assets_, babyCatalog_.get(), hoodFolder_, &outfitCatalog_.get(), look, false, petLookOf, {}, neighbor);
    if (made.files.empty()) {
        ts2::diag::warning(std::format("Age: neighbor {} has no character file to grow up from: {}", neighbor, made.problem));
        return false;
    }
    ChangedFile file{packageName("new character"), std::move(made.files.front().bytes)};
    assets_.addCharacterPackage(file.name, file.bytes);
    noteMaterials(file.bytes);
    changedFiles_.insert_or_assign(neighbor, std::move(file));
    if (pet) {
        agedData_.erase(neighbor);
    }
    return true;
}

std::optional<std::vector<std::uint8_t>> LotLife::grownFile(std::int16_t neighbor) {
    const auto* bytes = changedCharacter(neighbor);
    const auto aged = agedData_.find(neighbor);
    if (bytes == nullptr || aged == agedData_.end()) {
        return std::nullopt;
    }
    const auto changed = changedLook(neighbor, aged->second, changedFiles_.at(neighbor).name);
    std::vector<std::uint8_t> out;
    if (changed.face || changed.reshaped) {
        try {
            out = withNewFace(*bytes, changed, materialsToSkip(hoodFolder_ / "Characters"));
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::format("save: neighbor {}'s new face is left out: {}", neighbor, ex.what()));
        }
    }
    if (out.empty()) {
        out = ts2::sim::rewriteOutfitLook(*bytes, changed.look);
    }
    const auto& world = sim_->world();
    const auto rename = [&](const std::set<std::int16_t>& renamed, const std::optional<std::string>& name, auto rewrite) {
        if (!name || !renamed.contains(neighbor)) {
            return;
        }
        try {
            out = rewrite(out, *name, ts2::str::textLanguage());
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::format("save: neighbor {}'s new name is left out: {}", neighbor, ex.what()));
        }
    };
    rename(world.renamedFirstNames(), world.neighborFirstName(neighbor), ts2::sim::rewriteFirstName);
    rename(world.renamedSurnames(), world.neighborSurname(neighbor), ts2::sim::rewriteSurname);
    return out;
}

LotLife::NewParts LotLife::addPartsOfAge(std::int16_t neighbor, std::uint32_t age, const ts2::scene::AgeData& old) {
    constexpr std::uint32_t kHuman = 1, kTeen = 4, kAdult = 8, kElder = 0x10, kBaby = 0x20, kYoungAdult = 0x40;
    const auto number = [&](const char* name) { return ts2::propset::number(old.properties, name); };
    const auto file = sim_->characterFile(neighbor);
    const auto* before = changedCharacter(neighbor);
    const auto* saved = sim_->world().neighbor(neighbor);
    if ((!file && before == nullptr) || saved == nullptr) {
        return NewParts::None;
    }
    const auto named = [&](auto& parts) {
        parts.group = kFirstFileNumber + static_cast<std::uint16_t>(neighbor);
        parts.materialCounter = saved->guid;
        parts.takenMaterials = materialsToSkip(file ? file->parent_path() : hoodFolder_ / "Characters");
    };
    const std::vector<std::uint8_t> bytes = before != nullptr ? *before : readCharacter(*file);
    ChangedFile changed;
    NewParts added = NewParts::Rebuilt;
    if (number("species") <= kHuman) {
        auto grown = age == kYoungAdult && number("age") == kTeen ? ts2::sim::withYoungAdultParts(bytes, number("gender")) : std::nullopt;
        if (grown) {
            changed.bytes = std::move(*grown);
            added = NewParts::Copied;
        } else {
            auto face = wornFace(neighbor, old);
            const bool reshaped = face && face->shape;
            if (face && !reshaped) {
                if (auto shape = savedFaceShape(neighbor, ts2::scene::SavedShape::Worn)) {
                    face->shape = std::make_shared<const ts2::faceshape::FaceShape>(std::move(*shape));
                }
            }
            if (!face || !face->shape) {
                return NewParts::None;
            }
            ts2::scene::AgeData data = old;
            data.properties["age"] = std::to_string(age);
            face->everyAge = true;
            ts2::sim::MadeLookParts parts = reshapedParts(data, *face);
            named(parts);
            changed.bytes = reshaped ? reshapedCharacterFile(bytes, parts) : ts2::sim::agedCharacterFile(assets_, outfitCatalog_.get(), bytes, parts);
            pickedFaces_.erase(neighbor);
            looksRebuilt_.insert(neighbor);
        }
    } else {
        ts2::sim::PetLookParts parts;
        auto look = petLook(neighbor);
        if (!look) {
            return NewParts::None;
        }
        const auto skeleton = ts2::hash::scenegraphKey(ts2::scene::skeletonOf(age, number("species")) + "_cres");
        look->skeleton = {look->skeleton.type, look->skeleton.group, skeleton.instance, skeleton.instanceHigh};
        const auto own = std::ranges::find(look->ageData, "age", &ts2::propset::Property::name);
        if (own == look->ageData.end()) {
            return NewParts::None;
        }
        own->word = age;
        look->stages = age == kElder ? std::set{kElder} : std::set{age == kBaby ? kBaby : kAdult, kAdult, kElder};
        parts.look = std::move(*look);
        named(parts);
        changed.bytes = ts2::sim::withPetLook(assets_, bytes, parts);
    }
    changed.name = packageName("changed character");
    assets_.addCharacterPackage(changed.name, changed.bytes);
    noteMaterials(changed.bytes);
    changedFiles_.insert_or_assign(neighbor, std::move(changed));
    return added;
}

std::optional<ts2::sim::PetLook> LotLife::petLook(std::int16_t neighbor) {
    try {
        const auto* changed = changedCharacter(neighbor);
        if (const auto file = sim_->characterFile(neighbor); file || changed != nullptr) {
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
        ChangedFile changed;
        changed.name = packageName("changed pet");
        const auto genes = ts2::sim::petGenes(assets_, look);
        const auto file = sim_->characterFile(neighbor);
        std::shared_ptr<const SimLoader::MadePet> newMade;
        if (file) {
            ts2::sim::PetLookParts parts;
            parts.look = look;
            parts.group = kFirstFileNumber + static_cast<std::uint16_t>(neighbor);
            parts.materialCounter = saved->guid;
            parts.takenMaterials = materialsToSkip(file->parent_path());
            const auto* before = changedCharacter(neighbor);
            changed.bytes = ts2::sim::withPetLook(assets_, before != nullptr ? *before : readCharacter(*file), parts);
            noteMaterials(changed.bytes);
            assets_.addCharacterPackage(changed.name, changed.bytes);
        } else if (const auto made = madePet(neighbor)) {
            SimLoader::MadePet pet = *made;
            pet.name = changed.name;
            pet.parts.look = look;
            pet.parts.takenMaterials.insert(madeMaterials_.begin(), madeMaterials_.end());
            const auto image = ts2::dbpf::writeImage(ts2::sim::petLookPackage(assets_, pet.parts));
            noteMaterials(image);
            assets_.addCharacterPackage(changed.name, image);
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
        changedFiles_.insert_or_assign(neighbor, std::move(changed));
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

std::vector<LotLife::PetOverlay> LotLife::petOverlays(const ts2::scene::pet::Wearer& pet, std::optional<std::uint32_t> household,
                                                      const std::vector<std::uint32_t>& subtypes, const std::vector<std::uint32_t>& bins) {
    constexpr std::uint32_t kCollar = 5;
    ts2::scene::OverlayQuery query;
    query.age = pet.age;
    query.gender = pet.gender;
    query.species = pet.species;
    std::vector<PetOverlay> out;
    for (const auto* o : ts2::scene::builderOverlays(cosmetics(), query)) {
        if (std::ranges::find(subtypes, o->subtype) == subtypes.end() || (!bins.empty() && std::ranges::find(bins, o->bin) == bins.end()) ||
            (household && o->subtype == kCollar && !sim_->world().familyWardrobeHas(*household, o->key))) {
            continue;
        }
        if (const auto listed = std::ranges::find_if(out, [&](const PetOverlay& l) { return l.part->family == o->family; }); listed != out.end()) {
            listed->parts |= o->parts;
            continue;
        }
        const auto icon = cosmeticIcons_.find(o);
        out.push_back({o, icon != cosmeticIcons_.end() ? std::optional(icon->second) : std::nullopt, o->parts});
    }
    return out;
}

std::vector<ts2::scene::pet::SliderChoice> LotLife::petSliders(std::uint32_t page, const ts2::scene::pet::Wearer& who, const ts2::sim::PetLook& look) {
    if (!petCatalogsRead()) {
        return {};
    }
    return ts2::scene::pet::sliderChoices(catalogBins_.get(), outfitCatalog_.get(), page, who, petParts(look));
}

std::uint32_t LotLife::petParts(const ts2::sim::PetLook& look) {
    constexpr std::uint32_t kFurCards = 0x20;
    const auto ageData = ts2::propset::parse(ts2::propset::writeBinary(look.ageData));
    return kFurCards | ts2::scene::pet::wornParts(ts2::scene::pet::bodyOptionBits(assets_, ageData), ts2::propset::number(ageData, "species"));
}

std::vector<const ts2::scene::pet::PetRecord*> LotLife::petBodyOptions(const ts2::scene::pet::Wearer& who, std::uint32_t option) {
    constexpr std::uint32_t kBodyOption = 0xD1954460;
    return petCatalogsRead() ? ts2::scene::pet::bodyOptionChoices(catalogBins_.get(), *ts2::scene::pet::petRecords(assets_, kBodyOption), option, who)
                             : std::vector<const ts2::scene::pet::PetRecord*>{};
}

std::vector<std::string> LotLife::petBaseShapes(const ts2::scene::pet::Wearer& who) {
    return petCatalogsRead() ? ts2::scene::pet::baseShapeChoices(catalogBins_.get(), outfitCatalog_.get(), who) : std::vector<std::string>{};
}

bool LotLife::petCatalogsRead() const {
    const auto ready = [](const auto& future) { return future.wait_for(std::chrono::seconds(0)) == std::future_status::ready; };
    return ready(catalogBins_) && ready(outfitCatalog_);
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

const ts2::scene::CatalogPart* LotLife::petOverlayOf(const std::string& family) {
    const auto found = std::ranges::find(cosmetics(), family, &ts2::scene::CatalogPart::family);
    return found != cosmetics().end() ? *found : nullptr;
}

std::optional<LotLife::CollarPicturePet> LotLife::addPetOptionSim(ts2::scene::Scene& scene, std::uint32_t species, const std::string& family,
                                                                     std::uint32_t option) {
    constexpr std::uint32_t kFemale = 1;
    try {
        auto look = ts2::sim::collarPictureLook(assets_, kFemale, species, {});
        ts2::sim::setCollars(look, {});
        ts2::sim::setBodyOption(look, option, ts2::scene::dashedGuid(family));
        return addPetLookSim(scene, look, option == 0 ? "ears" : "tail");
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Create a Pet: the picture of an ear or tail can't be drawn: ") + ex.what());
        return std::nullopt;
    }
}

std::optional<LotLife::CollarPicturePet> LotLife::addPetShapeSim(ts2::scene::Scene& scene, std::uint32_t species, const std::string& family,
                                                                    const std::string& region) {
    constexpr std::uint32_t kFemale = 1;
    try {
        auto look = ts2::sim::collarPictureLook(assets_, kFemale, species, {});
        ts2::sim::setCollars(look, {});
        ts2::sim::setPetSteps(look, std::vector<ts2::sim::PetStep>{{ts2::sim::PetStep::Kind::BaseShape, family, 1}});
        return addPetLookSim(scene, look, region == "body" ? "entiresim" : region == "brow" ? "cranium" : region);
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Create a Pet: a base shape's picture can't be drawn: ") + ex.what());
        return std::nullopt;
    }
}

std::optional<LotLife::CollarPicturePet> LotLife::addPetLookSim(ts2::scene::Scene& scene, const ts2::sim::PetLook& look,
                                                                   const std::string& shot) {
    const std::uint32_t species = ts2::propset::number(ts2::propset::parse(ts2::propset::writeBinary(look.ageData)), "species");
    const auto view = ts2::scene::petPictureView(assets_, species, shot);
    if (!view) {
        return std::nullopt;
    }
    try {
        const std::filesystem::path file = packageName("shown pet");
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
        const std::string pose = shot == "entiresim" || shot == "tail" ? ts2::scene::petStandPose(species) : ts2::scene::petPicturePose(species);
        return CollarPicturePet{objectMaterials_.pictureSim(worn, "picture", ts2::scene::Transform{}, scene.groundLevel, pose, scene, freeSimInstances_),
                                *view, pose};
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("Change Your Pet's Appearance: a pet can't be drawn: ") + ex.what());
        return std::nullopt;
    }
}

} // namespace app
