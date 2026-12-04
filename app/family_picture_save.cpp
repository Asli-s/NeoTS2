#include "game.hpp"

#include "content/neighborhood.hpp"
#include "content/save_writer.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/objd.hpp"
#include "formats/resource_types.hpp"
#include "object_materials.hpp"
#include "portraits.hpp"
#include "scene/animation_library.hpp"
#include "scene/cas_picture.hpp"
#include "scene/sims.hpp"
#include "sim/family_picture.hpp"
#include "formats/image.hpp"
#include "diag/log.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>

namespace {

// Family pictures: Thumbnails/<hood>_FamilyThumbnails.package, one per family by its id.
constexpr std::uint32_t kFamilyPictureType = 0x8C3CE95A;
constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;

// The empty family pictures package the game makes: version 1.2, index version 7.1, no resources,
// and 0x00010000 in the word at 0x40.
std::vector<std::uint8_t> emptyFamilyPicturePackage() {
    std::vector<std::uint8_t> file(96, 0);
    const auto put = [&](std::size_t at, std::uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            file[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
        }
    };
    put(0x00, 0x46504244);  // DBPF
    put(0x04, 1);
    put(0x08, 2);
    put(0x20, 7);
    put(0x3C, 1);
    put(0x40, 0x00010000);
    return file;
}

} // namespace

namespace app {

// What drawing a household's picture in the neighborhood view needs: the neighborhood's records,
// its character files by Sim GUID and the households tried so far.
struct Game::HoodPictures {
    std::filesystem::path folder;
    ts2::content::Neighborhood hood;
    std::map<std::uint32_t, std::filesystem::path> files;
    std::set<std::uint32_t> tried;
    std::shared_ptr<ts2::scene::Assets> assets;
    std::unique_ptr<ObjectMaterials> materials;
    std::unique_ptr<ts2::scene::AnimationLibrary> animations;
    std::vector<std::size_t> freeInstances;
};

void Game::makeFamilyPicturePackages() {
    if (!options_.lock) {
        return;
    }
    std::error_code error;
    const auto neighborhoods = options_.user / "Neighborhoods";
    std::vector<std::filesystem::path> missing;
    for (std::filesystem::directory_iterator it(neighborhoods, error), end; !error && it != end; it.increment(error)) {
        const auto folder = it->path();
        std::error_code itemError;
        if (!it->is_directory(itemError) || !std::filesystem::exists(ts2::content::neighborhoodPackage(folder), itemError)) {
            continue;
        }
        const auto path = folder / "Thumbnails" / (folder.filename().u8string() + u8"_FamilyThumbnails.package");
        if (!std::filesystem::exists(path, itemError) && !itemError) {
            missing.push_back(path);
        }
    }
    if (missing.empty()) {
        return;
    }
    try {
        ts2::content::SaveWriter writer(*options_.lock);
        for (const auto& path : missing) {
            std::filesystem::create_directories(path.parent_path());
            writer.add(path, emptyFamilyPicturePackage(), ts2::content::SaveTarget::Create);
        }
        writer.commit();
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("menu: the neighborhoods' family pictures packages can't be made: ") + ex.what());
    }
}

void Game::drawMissingFamilyPicture(std::uint32_t lot) {
    const auto* card = hoodUi_.card(lot);
    if (card == nullptr || card->family == 0 || card->picture.width > 0) {
        return;
    }
    const auto drawn = drawMissingFamilyPictures({card->family});
    if (!drawn.empty()) {
        hoodUi_.setCardPicture(lot, drawn.front().second);
    }
}

void Game::drawMissingBinPictures() {
    if (!hoodUi_.familyBinOpen()) {
        return;
    }
    const auto missing = hoodUi_.familiesWithoutPictures();
    if (missing.empty()) {
        return;
    }
    for (auto& [family, picture] : drawMissingFamilyPictures(missing)) {
        hoodUi_.setFamilyPicture(family, std::move(picture));
    }
}

std::vector<std::pair<std::uint32_t, ts2::tga::Pixels>> Game::drawMissingFamilyPictures(const std::vector<std::uint32_t>& families) {
    std::vector<std::pair<std::uint32_t, ts2::tga::Pixels>> shown;
    if (!options_.lock) {
        return shown;
    }
    if (!hoodPictures_ || hoodPictures_->folder != openFolder_) {
        hoodPictures_ = std::make_shared<HoodPictures>();
        hoodPictures_->folder = openFolder_;
    }
    HoodPictures& h = *hoodPictures_;
    std::vector<std::uint32_t> wanted;
    for (const std::uint32_t family : families) {
        if (h.tried.insert(family).second) {
            wanted.push_back(family);
        }
    }
    if (wanted.empty()) {
        return shown;
    }
    // The game makes each neighborhood's package at the main menu, so one that is missing is left so.
    const auto path = openFolder_ / "Thumbnails" / (openFolder_.filename().u8string() + u8"_FamilyThumbnails.package");
    std::vector<std::uint8_t> file;
    {
        std::ifstream in(path, std::ios::binary);
        file.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    if (file.empty()) {
        return shown;
    }
    std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> pictures;
    for (const std::uint32_t family : wanted) {
        const auto picture = drawHoodFamilyPicture(family);
        if (!picture) {
            continue;
        }
        std::vector<std::uint8_t> jpeg = ts2::image::encodeJpegWithAlpha(*picture);
        if (jpeg.empty()) {
            ts2::diag::warning("neighborhood: a household's family picture can't be encoded");
            continue;
        }
        pictures.emplace_back(family, std::move(jpeg));
    }
    if (pictures.empty()) {
        return shown;
    }
    // All of them go into the package in one write, as the game writes them.
    try {
        ts2::dbpf::PackageImage package = ts2::dbpf::readImage(file);
        for (const auto& [family, jpeg] : pictures) {
            const ts2::dbpf::ResourceKey key{kFamilyPictureType, kLocalGroup, family, 0};
            auto stored = ts2::dbpf::storeResource(key, jpeg);
            const auto same = std::find_if(package.resources.begin(), package.resources.end(), [&](const auto& r) { return r.key == key; });
            if (same != package.resources.end()) {
                *same = std::move(stored);
            } else {
                package.dataOrder.push_back(package.resources.size());
                package.resources.push_back(std::move(stored));
            }
        }
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(path, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
        writer.commit();
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("neighborhood: the households' family pictures can't be saved: ") + ex.what());
        return shown;
    }
    // They show decoded from the saved JPEG, as the package holds them.
    for (const auto& [family, jpeg] : pictures) {
        if (auto picture = ts2::image::decode(jpeg)) {
            shown.emplace_back(family, std::move(*picture));
        }
    }
    return shown;
}

std::optional<ts2::tga::Pixels> Game::drawHoodFamilyPicture(std::uint32_t family) {
    HoodPictures& h = *hoodPictures_;
    if (!h.assets) {
        try {
            h.hood = ts2::content::loadNeighborhood(ts2::content::neighborhoodPackage(h.folder));
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::string("neighborhood: the family pictures can't read the neighborhood: ") + ex.what());
            return std::nullopt;
        }
        for (const auto& file : ts2::content::characterFiles(h.folder)) {
            try {
                ts2::dbpf::Package package{file};
                for (const auto& e : package.entries()) {
                    if (e.key.type == ts2::types::kObjectDefinition) {
                        h.files.emplace(ts2::objd::parse(package.read(e)).guid(), file);
                        break;
                    }
                }
            } catch (const std::exception& ex) {
                ts2::diag::warnOnce(std::string("neighborhood: a character file that can't be read is left out of its family picture: ") + ex.what());
            }
        }
        h.assets = assets_.get();
        h.materials = std::make_unique<ObjectMaterials>(*h.assets);
        h.animations = std::make_unique<ts2::scene::AnimationLibrary>(*h.assets);
    }
    const auto found = h.hood.families.find(family);
    if (found == h.hood.families.end()) {
        return std::nullopt;
    }
    constexpr std::size_t kSpecies = 0xBA, kLifeStage = 0x3A, kGender = 0x41;
    std::vector<ts2::sim::FamilyPictureSim> members;
    std::map<std::int16_t, std::uint32_t> guidOf;
    for (const std::uint32_t guid : found->second.members) {
        const auto n = std::find_if(h.hood.neighbors.begin(), h.hood.neighbors.end(), [&](const auto& e) { return e.second.guid == guid; });
        if (n == h.hood.neighbors.end()) {
            continue;
        }
        const auto& data = n->second.personData;
        const auto value = [&](std::size_t i) -> std::int16_t { return i < data.size() ? data[i] : 0; };
        members.push_back({n->first, guid, value(kSpecies), value(kLifeStage), value(kGender)});
        guidOf[n->first] = guid;
    }
    if (members.empty()) {
        return std::nullopt;
    }
    ts2::sim::FamilyPictureFacts facts;
    facts.ties = [&](std::int16_t id, ts2::famt::TieType type) {
        std::vector<std::int16_t> out;
        if (const auto ties = h.hood.familyTies.find(id); ties != h.hood.familyTies.end()) {
            for (const auto& tie : ties->second) {
                if (tie.type == static_cast<std::uint32_t>(type)) {
                    out.push_back(tie.other);
                }
            }
        }
        return out;
    };
    facts.relationship = [&](std::int16_t from, std::int16_t to) -> std::optional<std::vector<std::int32_t>> {
        const auto r = h.hood.relationships.find({from, to});
        return r != h.hood.relationships.end() ? std::optional(r->second) : std::nullopt;
    };
    const auto arrangement = ts2::sim::arrangeFamilyPicture(members, facts);
    if (!arrangement.unknown.empty()) {
        ts2::diag::warning("neighborhood: a household's family picture is not drawn, as it needs a rule not known yet: " + arrangement.unknown);
        return std::nullopt;
    }
    const auto stage = ts2::scene::familyPictureStage(*h.assets, arrangement.camera);
    if (!stage) {
        ts2::diag::warning("neighborhood: the family picture's stage can't be read from the game's files");
        return std::nullopt;
    }
    constexpr std::uint32_t kEveryday = 0x01;
    constexpr std::string_view kAnimSuffix = "_anim";
    ts2::scene::Scene& scene = hood_.scene;
    std::vector<FamilyPictureActor> actors;
    for (const auto& place : arrangement.sims) {
        // A slot the stage doesn't have leaves its Sim out, as the game leaves it.
        const auto slot = stage->slots.find(place.slot);
        const auto file = h.files.find(guidOf[place.id]);
        if (slot == stage->slots.end() || file == h.files.end()) {
            continue;
        }
        try {
            const ts2::scene::Assets::CharacterInUse inUse(*h.assets, file->second);
            const ts2::scene::SimLook look = ts2::scene::simLook(*h.assets, file->second, kEveryday);
            if (look.parts.empty()) {
                continue;
            }
            auto actor = h.materials->sim(look, "familyPicture", slot->second, scene.groundLevel,
                                          ts2::scene::standingIdle(*h.assets, look.age, look.species), scene, h.freeInstances);
            std::string pose = place.animation;
            if (pose.ends_with(kAnimSuffix)) {
                pose.resize(pose.size() - kAnimSuffix.size());
            }
            actors.push_back({std::move(actor), std::move(pose)});
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("family picture: a Sim can't be built: ") + ex.what());
        }
    }
    const auto send = [&] {
        for (const auto& a : actors) {
            for (const auto& s : a.actor.skinned) {
                renderer_.setInstance(scene, s.instance);
            }
            for (const auto& held : a.actor.held) {
                renderer_.setInstance(scene, held.instance);
            }
        }
    };
    renderer_.addMaterials(scene);
    renderer_.addMeshes(scene);
    send();
    auto picture = app::drawFamilyPicture(scene, renderer_, *h.animations, actors, *stage);
    // The copies leave the neighborhood at once, so they are never drawn there.
    for (const auto& a : actors) {
        for (const auto& s : a.actor.skinned) {
            scene.instances[s.instance] = ts2::scene::Instance{};
            h.freeInstances.push_back(s.instance);
        }
        for (const auto& held : a.actor.held) {
            scene.instances[held.instance] = ts2::scene::Instance{};
            h.freeInstances.push_back(held.instance);
        }
    }
    send();
    renderer_.show(hoodShown());
    return picture;
}


std::optional<ts2::tga::Pixels> Game::drawFamilyPicture() {
    const auto arrangement = lotLife_->familyPicture();
    if (!arrangement) {
        return std::nullopt;
    }
    if (!arrangement->unknown.empty()) {
        ts2::diag::warning("save: the household's family picture is not drawn, as it needs a rule not known yet: " + arrangement->unknown);
        return std::nullopt;
    }
    const auto stage = lotLife_->familyPictureStage(arrangement->camera);
    if (!stage) {
        ts2::diag::warning("save: the family picture's stage can't be read from the game's files");
        return std::nullopt;
    }
    std::vector<FamilyPictureActor> actors;
    for (const auto& place : arrangement->sims) {
        // A slot the stage doesn't have leaves its Sim out, as the game leaves it.
        const auto slot = stage->slots.find(place.slot);
        if (slot == stage->slots.end()) {
            continue;
        }
        if (auto actor = lotLife_->addFamilyPictureSim(lot_, place.id, slot->second)) {
            constexpr std::string_view kAnimSuffix = "_anim";
            std::string pose = place.animation;
            if (pose.ends_with(kAnimSuffix)) {
                pose.resize(pose.size() - kAnimSuffix.size());
            }
            actors.push_back({std::move(*actor), std::move(pose)});
        }
    }
    const auto send = [&] {
        for (const auto& a : actors) {
            for (const auto& s : a.actor.skinned) {
                renderer_.setInstance(lot_, s.instance);
            }
            for (const auto& h : a.actor.held) {
                renderer_.setInstance(lot_, h.instance);
            }
        }
    };
    renderer_.addMaterials(lot_);
    renderer_.addMeshes(lot_);
    send();
    auto picture = app::drawFamilyPicture(lot_, renderer_, lotLife_->animations(), actors, *stage);
    // The copies leave the lot at once, so they are never drawn there.
    for (const auto& a : actors) {
        lotLife_->removePictureSim(lot_, a.actor);
    }
    send();
    renderer_.show(lotShown());
    return picture;
}

std::optional<std::pair<std::filesystem::path, std::vector<std::uint8_t>>> Game::familyPictureFile() {
    const auto family = lotLife_->simulation().world().lotHousehold();
    if (!family) {
        return std::nullopt;
    }
    // The game makes each neighborhood's package at the main menu, so one that is missing is left so.
    const auto path = openFolder_ / "Thumbnails" / (openFolder_.filename().u8string() + u8"_FamilyThumbnails.package");
    std::vector<std::uint8_t> file;
    {
        std::ifstream in(path, std::ios::binary);
        file.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    if (file.empty()) {
        ts2::diag::warning("save: the neighborhood has no family pictures package, so the household's picture is not written");
        return std::nullopt;
    }
    const auto picture = drawFamilyPicture();
    if (!picture) {
        return std::nullopt;
    }
    const std::vector<std::uint8_t> jpeg = ts2::image::encodeJpegWithAlpha(*picture);
    if (jpeg.empty()) {
        ts2::diag::warning("save: the household's family picture can't be encoded");
        return std::nullopt;
    }
    ts2::dbpf::PackageImage package = ts2::dbpf::readImage(file);
    const ts2::dbpf::ResourceKey key{kFamilyPictureType, kLocalGroup, *family, 0};
    auto stored = ts2::dbpf::storeResource(key, jpeg);
    const auto same = std::find_if(package.resources.begin(), package.resources.end(), [&](const auto& r) { return r.key == key; });
    if (same != package.resources.end()) {
        *same = std::move(stored);
    } else {
        package.dataOrder.push_back(package.resources.size());
        package.resources.push_back(std::move(stored));
    }
    return std::pair{path, ts2::dbpf::writeImage(package)};
}

} // namespace app
