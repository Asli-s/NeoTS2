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
#include <atomic>
#include <chrono>
#include <deque>
#include <fstream>
#include <future>
#include <iterator>
#include <random>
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

std::filesystem::path familyPicturesPackage(const std::filesystem::path& folder) {
    return folder / "Thumbnails" / (folder.filename().u8string() + u8"_FamilyThumbnails.package");
}

// The whole file, empty when it is missing or can't be read.
std::vector<std::uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// Puts a household's picture into the package, in place of the one it had.
void putFamilyPicture(ts2::dbpf::PackageImage& package, std::uint32_t family, const std::vector<std::uint8_t>& jpeg) {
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

// The pose an arrangement names, without its "_anim" ending.
std::string poseName(std::string animation) {
    constexpr std::string_view kAnimSuffix = "_anim";
    if (animation.ends_with(kAnimSuffix)) {
        animation.resize(animation.size() - kAnimSuffix.size());
    }
    return animation;
}

} // namespace

namespace app {

namespace {

// The neighborhood's records and its character files by Sim GUID, as a household's picture reads them.
struct HoodRecords {
    ts2::content::Neighborhood hood;
    std::map<std::uint32_t, std::filesystem::path> files;
};

std::optional<HoodRecords> loadHoodRecords(const std::filesystem::path& folder) {
    HoodRecords r;
    try {
        r.hood = ts2::content::loadNeighborhood(ts2::content::neighborhoodPackage(folder));
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("neighborhood: the family pictures can't read the neighborhood: ") + ex.what());
        return std::nullopt;
    }
    for (const auto& file : ts2::content::characterFiles(folder)) {
        try {
            ts2::dbpf::Package package{file};
            for (const auto& e : package.entries()) {
                if (e.key.type == ts2::types::kObjectDefinition) {
                    r.files.emplace(ts2::objd::parse(package.read(e)).guid(), file);
                    break;
                }
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("neighborhood: a character file that can't be read is left out of its family picture: ") + ex.what());
        }
    }
    return r;
}

// A household arranged for its picture, and the stage it stands on.
struct ArrangedHousehold {
    ts2::sim::FamilyPicture arrangement;
    std::map<std::int16_t, std::uint32_t> guidOf;  // by neighbor id
    ts2::scene::FamilyPictureStage stage;
};

// Nullopt, with the reason logged, when the household's picture can't be drawn.
std::optional<ArrangedHousehold> arrangeHousehold(const HoodRecords& h, ts2::scene::Assets& assets, std::uint32_t family) {
    const auto found = h.hood.families.find(family);
    if (found == h.hood.families.end()) {
        return std::nullopt;
    }
    constexpr std::size_t kSpecies = 0xBA, kLifeStage = 0x3A, kGender = 0x41;
    ArrangedHousehold out;
    std::vector<ts2::sim::FamilyPictureSim> members;
    for (const std::uint32_t guid : found->second.members) {
        const auto n = std::find_if(h.hood.neighbors.begin(), h.hood.neighbors.end(), [&](const auto& e) { return e.second.guid == guid; });
        if (n == h.hood.neighbors.end()) {
            continue;
        }
        const auto& data = n->second.personData;
        const auto value = [&](std::size_t i) -> std::int16_t { return i < data.size() ? data[i] : 0; };
        members.push_back({n->first, guid, value(kSpecies), value(kLifeStage), value(kGender)});
        out.guidOf[n->first] = guid;
    }
    if (members.empty()) {
        return std::nullopt;
    }
    ts2::sim::FamilyPictureFacts facts;
    facts.ties = [&](std::int16_t id, ts2::famt::TieType type) {
        std::vector<std::int16_t> ties;
        if (const auto it = h.hood.familyTies.find(id); it != h.hood.familyTies.end()) {
            for (const auto& tie : it->second) {
                if (tie.type == static_cast<std::uint32_t>(type)) {
                    ties.push_back(tie.other);
                }
            }
        }
        return ties;
    };
    facts.relationship = [&](std::int16_t from, std::int16_t to) -> std::optional<std::vector<std::int32_t>> {
        const auto r = h.hood.relationships.find({from, to});
        return r != h.hood.relationships.end() ? std::optional(r->second) : std::nullopt;
    };
    out.arrangement = ts2::sim::arrangeFamilyPicture(members, facts);
    if (!out.arrangement.unknown.empty()) {
        ts2::diag::warning("neighborhood: a household's family picture is not drawn, as it needs a rule not known yet: " + out.arrangement.unknown);
        return std::nullopt;
    }
    auto stage = ts2::scene::familyPictureStage(assets, out.arrangement.camera);
    if (!stage) {
        ts2::diag::warning("neighborhood: the family picture's stage can't be read from the game's files");
        return std::nullopt;
    }
    out.stage = std::move(*stage);
    return out;
}

// The household's Sims put into `scene` in their places and poses (see ObjectMaterials::sim for
// `reuse`). Stops early when `stop` is set.
std::vector<FamilyPictureActor> buildPictureSims(const HoodRecords& h, ts2::scene::Assets& assets, ObjectMaterials& materials,
                                                 const ArrangedHousehold& arranged, ts2::scene::Scene& scene, int groundLevel,
                                                 std::vector<std::size_t>& reuse, const std::atomic<bool>* stop) {
    constexpr std::uint32_t kEveryday = 0x01;
    std::vector<FamilyPictureActor> actors;
    for (const auto& place : arranged.arrangement.sims) {
        if (stop != nullptr && *stop) {
            break;
        }
        // A slot the stage doesn't have leaves its Sim out, as the game leaves it.
        const auto slot = arranged.stage.slots.find(place.slot);
        const auto guid = arranged.guidOf.find(place.id);
        const auto file = guid == arranged.guidOf.end() ? h.files.end() : h.files.find(guid->second);
        if (slot == arranged.stage.slots.end() || file == h.files.end()) {
            continue;
        }
        try {
            const ts2::scene::Assets::CharacterInUse inUse(assets, file->second);
            const ts2::scene::SimLook look = ts2::scene::simLook(assets, file->second, kEveryday);
            if (look.parts.empty()) {
                continue;
            }
            auto actor = materials.sim(look, "familyPicture", slot->second, groundLevel, ts2::scene::standingIdle(assets, look.age, look.species),
                                       scene, reuse);
            actors.push_back({std::move(actor), poseName(place.animation)});
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("family picture: a Sim can't be built: ") + ex.what());
        }
    }
    return actors;
}

// A household whose Sims a worker built for its picture.
struct PreparedHousehold {
    std::uint32_t family = 0;
    std::vector<ts2::scene::Instance> instances;  // the Sims' instances, named by the actors by place here
    std::vector<FamilyPictureActor> actors;
    ts2::scene::FamilyPictureStage stage;
};

// What the worker built: the Sims' meshes, materials and images, and each household's instances
// apart from them, so none is drawn in the neighborhood before its picture.
struct PreparedPictures {
    ts2::scene::Scene scene;
    std::vector<PreparedHousehold> households;
    std::vector<std::uint32_t> handled;  // the households built, and those that can't be drawn
};

// Builds the households' Sims with a copy of the game's packages of its own, as it runs beside the
// main thread. Null when it was stopped or couldn't open the packages.
std::shared_ptr<PreparedPictures> preparePictures(const std::filesystem::path& install, const std::filesystem::path& folder,
                                                  const std::vector<std::uint32_t>& families, int groundLevel,
                                                  const std::shared_ptr<std::atomic<bool>>& stop) {
    try {
        auto out = std::make_shared<PreparedPictures>();
        const auto records = loadHoodRecords(folder);
        if (!records || *stop) {
            return nullptr;
        }
        ts2::scene::Assets assets(install);
        ObjectMaterials materials(assets);
        std::vector<std::size_t> reuse;
        for (const std::uint32_t family : families) {
            if (*stop) {
                return nullptr;
            }
            const auto arranged = arrangeHousehold(*records, assets, family);
            if (!arranged) {
                out->handled.push_back(family);
                continue;
            }
            PreparedHousehold p;
            p.family = family;
            p.stage = arranged->stage;
            p.actors = buildPictureSims(*records, assets, materials, *arranged, out->scene, groundLevel, reuse, stop.get());
            const auto take = [&](std::size_t& instance) {
                p.instances.push_back(std::move(out->scene.instances[instance]));
                instance = p.instances.size() - 1;
            };
            for (auto& a : p.actors) {
                for (auto& skinned : a.actor.skinned) {
                    take(skinned.instance);
                }
                for (auto& held : a.actor.held) {
                    take(held.instance);
                }
            }
            out->scene.instances.clear();
            out->households.push_back(std::move(p));
            out->handled.push_back(family);
        }
        return *stop ? nullptr : out;
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::string("neighborhood: the family pictures can't be built ahead: ") + ex.what());
        return nullptr;
    }
}

// Draws the actors, whose instances are in `scene`, then takes their instances out again so they
// are never drawn there, their places left in `reuse`.
std::optional<ts2::tga::Pixels> drawAndRemove(ts2::scene::Scene& scene, ts2::render::IRenderer& renderer,
                                              ts2::scene::AnimationLibrary& animations, std::vector<FamilyPictureActor>& actors,
                                              const ts2::scene::FamilyPictureStage& stage, std::vector<std::size_t>& reuse) {
    const auto send = [&] {
        for (const auto& a : actors) {
            for (const auto& s : a.actor.skinned) {
                renderer.setInstance(scene, s.instance);
            }
            for (const auto& held : a.actor.held) {
                renderer.setInstance(scene, held.instance);
            }
        }
    };
    renderer.addMaterials(scene);
    renderer.addMeshes(scene);
    send();
    auto picture = app::drawFamilyPicture(scene, renderer, animations, actors, stage);
    for (const auto& a : actors) {
        for (const auto& s : a.actor.skinned) {
            scene.instances[s.instance] = ts2::scene::Instance{};
            reuse.push_back(s.instance);
        }
        for (const auto& held : a.actor.held) {
            scene.instances[held.instance] = ts2::scene::Instance{};
            reuse.push_back(held.instance);
        }
    }
    send();
    return picture;
}

// Puts a household the worker built into `scene` and draws it (see drawAndRemove).
std::optional<ts2::tga::Pixels> drawPrepared(ts2::scene::Scene& scene, ts2::render::IRenderer& renderer, ts2::scene::AnimationLibrary& animations,
                                             PreparedHousehold& prepared, std::vector<std::size_t>& reuse) {
    std::vector<std::size_t> placed;
    for (auto& instance : prepared.instances) {
        if (!reuse.empty() && reuse.back() < scene.instances.size()) {
            placed.push_back(reuse.back());
            reuse.pop_back();
            scene.instances[placed.back()] = std::move(instance);
        } else {
            placed.push_back(scene.instances.size());
            scene.instances.push_back(std::move(instance));
        }
    }
    for (auto& a : prepared.actors) {
        for (auto& s : a.actor.skinned) {
            s.instance = placed.at(s.instance);
        }
        for (auto& held : a.actor.held) {
            held.instance = placed.at(held.instance);
        }
    }
    return drawAndRemove(scene, renderer, animations, prepared.actors, prepared.stage, reuse);
}

} // namespace

// The households are shared out among a few threads, each with its own copy of the game's
// packages, as each takes about a second to open.
struct FamilyPictureWorker {
    std::vector<std::uint32_t> families;  // the households being built, until the results are taken
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);
    std::vector<std::future<std::shared_ptr<PreparedPictures>>> building;
    // They stop at their next Sim, and the futures wait for them.
    ~FamilyPictureWorker() { *stop = true; }

    bool done() const {
        return std::all_of(building.begin(), building.end(),
                           [](const auto& b) { return b.wait_for(std::chrono::seconds(0)) == std::future_status::ready; });
    }
};

std::shared_ptr<FamilyPictureWorker> startFamilyPictureWorker(const std::filesystem::path& install, const std::filesystem::path& folder,
                                                              std::vector<std::uint32_t> families) {
    if (families.empty()) {
        return nullptr;
    }
    // A neighborhood's scene has no lot storeys, so its Sims stand on level 0 (Scene::groundLevel).
    constexpr int kHoodGroundLevel = 0;
    // Each thread needs a few households to be worth its packages' opening time.
    constexpr std::size_t kMostThreads = 3, kHouseholdsPerThread = 4;
    const std::size_t threads = std::clamp<std::size_t>(families.size() / kHouseholdsPerThread, 1, kMostThreads);
    auto worker = std::make_shared<FamilyPictureWorker>();
    worker->families = std::move(families);
    for (std::size_t t = 0; t < threads; ++t) {
        std::vector<std::uint32_t> share;
        for (std::size_t i = t; i < worker->families.size(); i += threads) {
            share.push_back(worker->families[i]);
        }
        worker->building.push_back(std::async(std::launch::async, [install, folder, share = std::move(share), stop = worker->stop] {
            return preparePictures(install, folder, share, kHoodGroundLevel, stop);
        }));
    }
    return worker;
}

// What drawing a household's picture in the neighborhood view needs: the neighborhood's records,
// the households tried so far, and the worker building the households that had no picture when the
// neighborhood opened, with what it built and the pictures drawn from it but not saved yet.
struct Game::HoodPictures {
    std::filesystem::path folder;
    std::optional<HoodRecords> records;
    bool recordsRead = false;
    std::set<std::uint32_t> tried;
    std::set<std::uint32_t> triedPortraits;  // Sims by GUID
    std::shared_ptr<ts2::scene::Assets> assets;
    std::unique_ptr<ObjectMaterials> materials;
    std::unique_ptr<ts2::scene::AnimationLibrary> animations;
    std::vector<std::size_t> freeInstances;
    std::shared_ptr<FamilyPictureWorker> worker;
    std::deque<PreparedHousehold> ready;  // in the neighborhood's scene, still to draw
    std::map<std::uint32_t, ts2::tga::Pixels> drawn;
    // The neighborhood scene's images the workers' Sims brought, as first and count. Nothing else
    // uses them, so once every household is drawn they go.
    std::vector<std::pair<int, int>> preparedImages;

    void openTools(const std::shared_future<std::shared_ptr<ts2::scene::Assets>>& shared) {
        if (!assets) {
            assets = shared.get();
            materials = std::make_unique<ObjectMaterials>(*assets);
            animations = std::make_unique<ts2::scene::AnimationLibrary>(*assets);
        }
    }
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
        const auto path = familyPicturesPackage(folder);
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
    // The game makes each neighborhood's package at the main menu, so one that is missing is left so.
    const auto path = familyPicturesPackage(openFolder_);
    const std::vector<std::uint8_t> file = readFile(path);
    if (file.empty()) {
        return shown;
    }
    HoodPictures& h = *hoodPictures_;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> pictures;
    std::map<std::uint32_t, ts2::tga::Pixels> unsaved;  // as drawn, kept if the write fails
    for (const std::uint32_t family : families) {
        std::optional<ts2::tga::Pixels> picture;
        if (h.worker && std::find(h.worker->families.begin(), h.worker->families.end(), family) != h.worker->families.end()) {
            takePreparedPictures(true);
        }
        if (const auto drawn = h.drawn.find(family); drawn != h.drawn.end()) {
            picture = std::move(drawn->second);
            h.drawn.erase(drawn);
        } else if (const auto ready = std::find_if(h.ready.begin(), h.ready.end(), [&](const auto& p) { return p.family == family; });
                   ready != h.ready.end()) {
            PreparedHousehold prepared = std::move(*ready);
            h.ready.erase(ready);
            h.openTools(assets_);
            picture = drawPrepared(hood_.scene, renderer_, *h.animations, prepared, h.freeInstances);
            renderer_.show(hoodShown());
        } else if (h.tried.insert(family).second) {
            picture = drawHoodFamilyPicture(family);
        }
        if (!picture) {
            continue;
        }
        std::vector<std::uint8_t> jpeg = ts2::image::encodeJpegWithAlpha(*picture);
        if (jpeg.empty()) {
            ts2::diag::warning("neighborhood: a household's family picture can't be encoded");
            continue;
        }
        pictures.emplace_back(family, std::move(jpeg));
        unsaved[family] = std::move(*picture);
    }
    releasePreparedImages();
    if (pictures.empty()) {
        return shown;
    }
    // All of them go into the package in one write, as the game writes them.
    try {
        ts2::dbpf::PackageImage package = ts2::dbpf::readImage(file);
        for (const auto& [family, jpeg] : pictures) {
            putFamilyPicture(package, family, jpeg);
        }
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(path, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
        writer.commit();
    } catch (const std::exception& ex) {
        // They still show, and are kept for the next try (the game may hold the package open).
        ts2::diag::warning(std::string("neighborhood: the households' family pictures can't be saved: ") + ex.what());
        for (const auto& [family, jpeg] : pictures) {
            if (auto picture = ts2::image::decode(jpeg)) {
                shown.emplace_back(family, std::move(*picture));
            }
        }
        h.drawn.merge(unsaved);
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

void Game::drawMissingTenantPortraits(std::uint32_t lot) {
    const auto* card = hoodUi_.card(lot);
    if (card == nullptr) {
        return;
    }
    if (!hoodPictures_ || hoodPictures_->folder != openFolder_) {
        hoodPictures_ = std::make_shared<HoodPictures>();
        hoodPictures_->folder = openFolder_;
    }
    HoodPictures& h = *hoodPictures_;
    struct Missing {
        std::size_t household = 0, sim = 0;
        std::uint32_t guid = 0;
    };
    std::vector<Missing> missing;
    for (std::size_t i = 0; i < card->households.size(); ++i) {
        const auto& household = card->households[i];
        for (std::size_t k = 0; household && k < household->guids.size() && k < household->sims.size(); ++k) {
            if (household->sims[k].width == 0 && h.triedPortraits.insert(household->guids[k]).second) {
                missing.push_back({i, k, household->guids[k]});
            }
        }
    }
    if (missing.empty()) {
        return;
    }
    if (!h.recordsRead) {
        h.recordsRead = true;
        h.records = loadHoodRecords(h.folder);
    }
    if (!h.records) {
        return;
    }
    h.openTools(assets_);
    constexpr std::uint32_t kEveryday = 0x01;
    std::mt19937 poseRandom(std::random_device{}());
    for (const auto& m : missing) {
        const auto file = h.records->files.find(m.guid);
        if (file == h.records->files.end()) {
            continue;
        }
        std::optional<ts2::scene::Actor> actor;
        try {
            const ts2::scene::Assets::CharacterInUse inUse(*h.assets, file->second);
            const ts2::scene::SimLook look = ts2::scene::simLook(*h.assets, file->second, kEveryday);
            if (look.parts.empty()) {
                continue;
            }
            actor = h.materials->sim(look, "portrait", ts2::scene::Transform{}, hood_.scene.groundLevel,
                                     ts2::scene::standingIdle(*h.assets, look.age, look.species), hood_.scene, h.freeInstances);
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("neighborhood: a Sim's portrait can't be drawn: ") + ex.what());
            continue;
        }
        const auto send = [&] {
            for (const auto& s : actor->skinned) {
                renderer_.setInstance(hood_.scene, s.instance);
            }
            for (const auto& held : actor->held) {
                renderer_.setInstance(hood_.scene, held.instance);
            }
        };
        renderer_.addMaterials(hood_.scene);
        renderer_.addMeshes(hood_.scene);
        send();
        const auto portrait = app::drawPortrait(hood_.scene, renderer_, *h.animations, *actor, poseRandom);
        // The Sim leaves the scene at once, so it is never drawn in the neighborhood.
        for (const auto& s : actor->skinned) {
            hood_.scene.instances[s.instance] = ts2::scene::Instance{};
            h.freeInstances.push_back(s.instance);
        }
        for (const auto& held : actor->held) {
            hood_.scene.instances[held.instance] = ts2::scene::Instance{};
            h.freeInstances.push_back(held.instance);
        }
        send();
        if (portrait) {
            hoodUi_.setTenantPortrait(lot, m.household, m.sim, *portrait);
        }
    }
    renderer_.show(hoodShown());
}

std::optional<ts2::tga::Pixels> Game::drawHoodFamilyPicture(std::uint32_t family) {
    HoodPictures& h = *hoodPictures_;
    if (!h.recordsRead) {
        h.recordsRead = true;
        h.records = loadHoodRecords(h.folder);
    }
    if (!h.records) {
        return std::nullopt;
    }
    h.openTools(assets_);
    const auto arranged = arrangeHousehold(*h.records, *h.assets, family);
    if (!arranged) {
        return std::nullopt;
    }
    auto actors = buildPictureSims(*h.records, *h.assets, *h.materials, *arranged, hood_.scene, hood_.scene.groundLevel, h.freeInstances, nullptr);
    auto picture = drawAndRemove(hood_.scene, renderer_, *h.animations, actors, arranged->stage, h.freeInstances);
    renderer_.show(hoodShown());
    return picture;
}

void Game::keepUnsavedHoodPictures() {
    if (hoodPictures_ && !hoodPictures_->drawn.empty()) {
        unsavedHoodPictures_[hoodPictures_->folder].merge(hoodPictures_->drawn);
    }
}

std::set<std::uint32_t> Game::unsavedPictureFamilies(const std::filesystem::path& folder) const {
    std::set<std::uint32_t> families;
    if (const auto kept = unsavedHoodPictures_.find(folder); kept != unsavedHoodPictures_.end()) {
        for (const auto& [family, picture] : kept->second) {
            families.insert(family);
        }
    }
    if (hoodPictures_ && hoodPictures_->folder == folder) {
        for (const auto& [family, picture] : hoodPictures_->drawn) {
            families.insert(family);
        }
    }
    return families;
}

void Game::startFamilyPictures(std::shared_ptr<FamilyPictureWorker> worker) {
    hoodPictures_ = std::make_shared<HoodPictures>();
    hoodPictures_->folder = openFolder_;
    if (const auto kept = unsavedHoodPictures_.find(openFolder_); kept != unsavedHoodPictures_.end()) {
        for (const auto& [family, picture] : kept->second) {
            hoodPictures_->tried.insert(family);
        }
        hoodPictures_->drawn = std::move(kept->second);
        unsavedHoodPictures_.erase(kept);
    }
    if (worker) {
        // Each is drawn once from what the worker builds, and not again on the main thread.
        hoodPictures_->tried.insert(worker->families.begin(), worker->families.end());
        hoodPictures_->worker = std::move(worker);
    }
}

void Game::takePreparedPictures(bool wait) {
    HoodPictures& h = *hoodPictures_;
    if (!h.worker || (!wait && !h.worker->done())) {
        return;
    }
    const std::shared_ptr<FamilyPictureWorker> worker = std::move(h.worker);
    std::set<std::uint32_t> handled;
    for (auto& building : worker->building) {
        const auto prepared = building.get();
        if (!prepared) {
            continue;
        }
        handled.insert(prepared->handled.begin(), prepared->handled.end());
        ts2::scene::Scene& scene = hood_.scene;
        const int meshes = static_cast<int>(scene.meshes.size());
        const int images = static_cast<int>(scene.images.size());
        const int lightSets = static_cast<int>(scene.lightSets.size());
        h.preparedImages.emplace_back(images, static_cast<int>(prepared->scene.images.size()));
        app::appendScene(scene, std::move(prepared->scene), ts2::scene::Transform{});
        const auto image = [&](int i) { return i >= 0 ? i + images : i; };
        for (auto& p : prepared->households) {
            for (auto& i : p.instances) {
                if (i.mesh >= 0) {
                    i.mesh += meshes;
                }
                if (i.shadowMesh >= 0) {
                    i.shadowMesh += meshes;
                }
                i.lightMap = image(i.lightMap);
                i.incidenceMap = image(i.incidenceMap);
                if (i.lightSet >= 0) {
                    i.lightSet += lightSets;
                }
                for (auto& set : i.partLightSets) {
                    if (set >= 0) {
                        set += lightSets;
                    }
                }
            }
            h.ready.push_back(std::move(p));
        }
    }
    // A household no thread got to (one stopped or couldn't open the packages) is drawn on the main
    // thread instead.
    for (const std::uint32_t family : worker->families) {
        if (!handled.contains(family)) {
            h.tried.erase(family);
        }
    }
    renderer_.addMaterials(hood_.scene);
    renderer_.addMeshes(hood_.scene);
}

void Game::releasePreparedImages() {
    HoodPictures& h = *hoodPictures_;
    if (h.worker || !h.ready.empty() || h.preparedImages.empty()) {
        return;
    }
    // A Sim's composited skin and clothes are large, so their pixels and textures are let go,
    // each image left one transparent pixel.
    std::vector<int> released;
    for (const auto& [first, count] : h.preparedImages) {
        for (int i = first; i < first + count && static_cast<std::size_t>(i) < hood_.scene.images.size(); ++i) {
            hood_.scene.images[static_cast<std::size_t>(i)] = ts2::scene::Image{1, 1, std::vector<std::uint8_t>(4, 0), {}, 0, {}};
            released.push_back(i);
        }
    }
    h.preparedImages.clear();
    renderer_.setImages(hood_.scene, released);
}

void Game::drawPreparedFamilyPicture() {
    if (!hoodPictures_) {
        return;
    }
    takePreparedPictures(false);
    HoodPictures& h = *hoodPictures_;
    if (h.ready.empty()) {
        return;
    }
    PreparedHousehold prepared = std::move(h.ready.front());
    h.ready.pop_front();
    h.openTools(assets_);
    auto picture = drawPrepared(hood_.scene, renderer_, *h.animations, prepared, h.freeInstances);
    renderer_.show(hoodShown());
    if (picture) {
        h.drawn[prepared.family] = std::move(*picture);
    }
    releasePreparedImages();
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
            actors.push_back({std::move(*actor), poseName(place.animation)});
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
    const auto path = familyPicturesPackage(openFolder_);
    const std::vector<std::uint8_t> file = readFile(path);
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
    putFamilyPicture(package, *family, jpeg);
    return std::pair{path, ts2::dbpf::writeImage(package)};
}

} // namespace app
