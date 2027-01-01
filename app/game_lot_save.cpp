#include "game.hpp"

#include "game_shared.hpp"
#include "first_load.hpp"

#include "content/lot_build_save.hpp"
#include "content/neighborhood.hpp"
#include "content/save_writer.hpp"
#include "diag/log.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "formats/qfs.hpp"
#include "paths/names.hpp"
#include "scene/imposter_cache.hpp"
#include "sim/character_file.hpp"
#include "sim/create_sim_save.hpp"
#include "sim/hood_save.hpp"
#include "sim/house_move.hpp"
#include "sim/lot_place.hpp"
#include "sim/lot_save.hpp"
#include "sim/move_in_rules.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace app {

namespace {

// Each named joint's place relative to its parent, without the body stretch, which a load puts on
// again. Nullopt when `nodes` don't fit the rig.
std::optional<std::vector<ts2::cobject::PosedJoint>> localJoints(const ts2::scene::Rig& rig, const std::vector<ts2::scene::Transform>& nodes) {
    if (nodes.size() != rig.nodes.size()) {
        return std::nullopt;
    }
    const auto word = [](float v) { return std::bit_cast<ts2::cobject::Word>(v); };
    std::vector<ts2::cobject::PosedJoint> joints;
    for (std::size_t node = 0; node < rig.nodes.size(); ++node) {
        if (rig.nodes[node].name.empty()) {
            continue;
        }
        // Nodes are in the model's space, so the parent's place is undone.
        const int parent = rig.nodes[node].parent;
        const ts2::scene::Transform local = parent >= 0 ? nodes[static_cast<std::size_t>(parent)].rigidInverse() * nodes[node] : nodes[node];
        const auto& m = local.m;
        const auto at = ts2::scene::stretchedPlace(rig.nodes[node], {m[3], m[7], m[11]}, rig.stretch, 1);
        const std::array<float, 4> q = local.rotation();
        joints.push_back({rig.nodes[node].name, {word(at[0]), word(at[1]), word(at[2]), word(q[0]), word(q[1]), word(q[2]), word(q[3])}});
    }
    return joints;
}

std::vector<ts2::cobject::PosedJoint> restJoints(const ts2::scene::Rig& rig) {
    const auto word = [](float v) { return std::bit_cast<ts2::cobject::Word>(v); };
    std::vector<ts2::cobject::PosedJoint> joints;
    for (const auto& node : rig.nodes) {
        if (!node.name.empty()) {
            const auto& t = node.translation;
            const auto& q = node.rotation;
            joints.push_back({node.name, {word(t[0]), word(t[1]), word(t[2]), word(q[0]), word(q[1]), word(q[2]), word(q[3])}});
        }
    }
    return joints;
}

// Closed again, as the save moves the file aside.
std::vector<std::uint8_t> readFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

// A Sim's or object's drawn place, in the lot's own frame, as its scene record saves it.
std::optional<ts2::cobject::Place> Game::drawnSimPlace(std::int16_t sim) const {
    const auto actor = std::find_if(lot_.actors.begin(), lot_.actors.end(),
                                    [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(sim); });
    std::optional<ts2::scene::Transform> drawn;
    if (actor != lot_.actors.end()) {
        drawn = actor->lotFrame.rigidInverse() * actor->place;
    } else if (const auto placed = std::find_if(lot_.placedObjects.begin(), lot_.placedObjects.end(),
                                                [&](const ts2::scene::PlacedObject& p) { return p.object == static_cast<std::uint32_t>(sim); });
               placed != lot_.placedObjects.end() && placed->instance < lot_.instances.size()) {
        // A held object is where the hand last put it.
        const auto hung = lotPose_.drawnAt.find(placed->object);
        drawn = placed->lotFrame.rigidInverse() * (hung != lotPose_.drawnAt.end() ? hung->second : lot_.instances[placed->instance].transform);
    }
    if (!drawn) {
        return std::nullopt;
    }
    const auto& m = drawn->m;
    const std::array<float, 4> q = drawn->rotation();
    const auto word = [](float v) { return std::bit_cast<ts2::cobject::Word>(v); };
    return ts2::cobject::Place{word(m[3]), word(m[7]), word(m[11]), word(q[0]), word(q[1]), word(q[2]), word(q[3])};
}

std::optional<std::vector<ts2::cobject::PosedJoint>> Game::drawnSimJoints(std::int16_t sim) const {
    for (const auto& [index, nodes] : lotPose_.nodes) {
        if (index >= lot_.actors.size() || lot_.actors[index].object != static_cast<std::uint32_t>(sim) || !lot_.actors[index].rig) {
            continue;
        }
        return localJoints(*lot_.actors[index].rig, nodes);
    }
    const auto actor = std::find_if(lot_.objectActors.begin(), lot_.objectActors.end(),
                                    [&](const ts2::scene::Actor& a) { return a.object == static_cast<std::uint32_t>(sim); });
    const auto nodes = lotPose_.objectNodes.find(static_cast<std::uint32_t>(sim));
    if (actor != lot_.objectActors.end() && actor->rig && nodes != lotPose_.objectNodes.end()) {
        return localJoints(*actor->rig, nodes->second);
    }
    // A dining chair slid under its table moves whole with one joint, so it has no actor.
    const auto placed = std::find_if(lot_.placedObjects.begin(), lot_.placedObjects.end(),
                                     [&](const ts2::scene::PlacedObject& p) { return p.object == static_cast<std::uint32_t>(sim); });
    const ts2::scene::Transform* stands = placed != lot_.placedObjects.end() ? lotLife_->placeBeforeClip(placed->instance) : nullptr;
    const auto rig = stands != nullptr ? lotLife_->objectMaterials().objectRig(placed->model, {}) : nullptr;
    if (!rig || rig->nodes.empty()) {
        return std::nullopt;
    }
    const ts2::scene::Transform toModel = stands->rigidInverse();
    std::vector<ts2::scene::Transform> posed;
    for (const auto& node : rig->nodes) {
        const auto bone = std::ranges::find(placed->bones, ts2::hash::crc32(node.name), &std::pair<std::uint32_t, ts2::scene::Transform>::first);
        if (!node.name.empty() && bone != placed->bones.end()) {
            posed.push_back(toModel * bone->second);
        } else {
            const auto rest = ts2::scene::Transform::of(node.translation, node.rotation);
            posed.push_back(node.parent >= 0 ? posed[static_cast<std::size_t>(node.parent)] * rest : rest);
        }
    }
    return localJoints(*rig, posed);
}

struct Game::CharacterEdits {
    std::map<std::filesystem::path, std::vector<std::uint8_t>> files;  // each rewritten file's bytes
    std::vector<std::int16_t> faces, petLooks;
    int bios = 0;
};

struct Game::SavedArchives {
    std::vector<std::pair<std::uint32_t, std::int16_t>> saved;  // id and owner of each archive written
    std::vector<std::int16_t> deleted;                          // owners whose deleted archives are gone
};

std::optional<ts2::sim::LotCameraView> Game::cameraToSave() const {
    std::optional<ts2::sim::LotCameraView> view;
    if (orbit_.rig) {
        // Saved in the lot's own coordinates.
        float at[3] = {orbit_.target[0], orbit_.target[1], orbit_.target[2]};
        lotPlace_.rigidInverse().apply(at, true);
        ts2::savedcamera::ViewState state;
        state.target = {at[0], at[1], at[2]};
        state.distance = orbit_.distance;
        state.zoomingTo = orbit_.distanceGoal;
        state.yaw = orbit_.yaw - std::atan2(lotPlace_.m[4], lotPlace_.m[0]);
        state.pitchBlend = orbit_.pitchBlend;
        state.storey = lotView_.view.level - lotView_.ground;
        state.wallMode = lotView_.wallMode();
        view.emplace();
        view->rig = *orbit_.rig;
        view->state = ts2::savedcamera::swappedAxes(state);
        if (loadedView_ && orbit_.target == loadedView_->target) {
            view->state.target = loadedView_->saved.target;
        }
        if (loadedView_ && orbit_.yaw == loadedView_->yaw) {
            view->state.yaw = loadedView_->saved.yaw;
        }
        const auto& angles = lotAngles_[static_cast<std::size_t>(LotCamera::Live)];
        for (std::size_t slot = 1; slot < angles.size(); ++slot) {
            if (angles[slot] && liveAnglesNew_[slot]) {
                view->angles[slot] = app::savedAngle(*angles[slot], lotPlace_);
            }
        }
        for (std::size_t slot = 0; slot < lotFreeAngles_.size(); ++slot) {
            auto angle = lotFreeAnglesNew_[slot] ? lotFreeAngles_[slot] : std::nullopt;
            if (slot == 0) {
                if (freeCam_) {
                    angle = freeCam_->angle();
                }
                if (angle) {
                    angle->storey = state.storey;
                    angle->wallMode = state.wallMode;
                }
            }
            if (angle) {
                view->free[slot] = ts2::savedcamera::freeView(app::savedFreeAngle(*angle, lotPlace_));
            }
        }
    }
    return view;
}

int Game::putBuildWork(ts2::dbpf::PackageImage& package) const {
    // A lot nothing was built on keeps its build data byte for byte.
    const bool built = !wallsBuilt_.empty() || !floorsLaid_.empty() || !paintsDone_.empty() || !platformsSmashed_.empty() || !roofsBuilt_.empty() || !awningsBuilt_.empty() || !levelled_.empty() || stairsLevelled_;
    if (!lotContent_) {
        return 0;
    }
    return built ? ts2::content::putBuildRecords(package, *lotContent_) : ts2::content::putLightingFile(package, *lotContent_);
}

int Game::addBuildingLots(ts2::content::SaveWriter& writer, const ts2::dbpf::PackageImage& loaded, const ts2::dbpf::PackageImage& saved) const {
    const auto& world = lotLife_->simulation().world();
    const auto played = static_cast<std::int32_t>(enteredLot_);
    if (world.placedLotType(played) != ts2::sim::lot_type::kApartment || ts2::content::sameBuilding(loaded, saved)) {
        return 0;
    }
    // The other lots' lists of the objects on each tile have no place for a new storey.
    if (!ts2::content::sameLotBounds(loaded, saved)) {
        ts2::diag::warning("save: the apartment got another storey, so the building's other apartments keep the building as they had it");
        return 0;
    }
    std::set<std::int32_t> others{world.placedLotBuilding(played)};
    for (const auto& tenant : world.lotApartments(played)) {
        others.insert(static_cast<std::int32_t>(tenant[0]));
    }
    others.erase(played);
    int updated = 0;
    for (const std::int32_t lot : others) {
        const auto file = lotPackage(static_cast<std::uint32_t>(lot));
        std::error_code ec;
        if (!world.placedLotType(lot) || !std::filesystem::is_regular_file(file, ec)) {
            continue;
        }
        try {
            ts2::dbpf::PackageImage package = ts2::dbpf::readImage(readFile(file));
            // Older versions of NeoTS2 saved building work in the played apartment's file alone.
            if (!ts2::content::sameBuilding(package, loaded)) {
                ts2::diag::warning(std::format("save: lot {} no longer matches the apartment building, so it keeps its own walls and floors", lot));
                continue;
            }
            ts2::content::copyBuilding(package, saved);
            writer.add(file, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
            ++updated;
        } catch (const std::exception& ex) {
            ts2::diag::warning(std::format("save: lot {} keeps the apartment building as it had it: {}", lot, ex.what()));
        }
    }
    return updated;
}

const std::vector<std::uint8_t>& Game::packsRecord() {
    if (installedPacksRecord_.empty()) {
        installedPacksRecord_ = app::installedPacksRecordOf(install_, firstLoadTexts().packTitles);
    }
    return installedPacksRecord_;
}

void Game::putPacksRecord(ts2::dbpf::PackageImage& package) {
    if (!packsRecord().empty()) {
        ts2::sim::putInstalledPacks(package, installedPacksRecord_);
    }
}

std::vector<std::uint8_t> Game::withHoodInventories(std::vector<std::uint8_t> hoodImage, const ts2::sim::LotSaveCounts& counts,
                                                    SavedArchives& archives, std::int16_t place) const {
    const auto& world = lotLife_->simulation().world();
    std::vector<std::uint32_t> deleted;
    for (const auto& [id, owner] : world.deletedArchives()) {
        if (owner == place) {
            deleted.push_back(id);
        }
    }
    std::vector<ts2::sim::ArchiveBytes> written;
    for (const ts2::sim::WrittenArchive& a : counts.archives) {
        if (a.owner == place) {
            written.push_back({a.id, a.bytes, a.pictures});
        }
    }
    if (!deleted.empty() || !written.empty()) {
        try {
            hoodImage = ts2::sim::withArchives(hoodImage, deleted, written, world.lastArchiveId(place));
            for (const auto& a : written) {
                archives.saved.emplace_back(a.id, place);
            }
            archives.deleted.push_back(place);
        } catch (const std::exception& ex) {
            ts2::diag::warning("save: objects put in or taken out of the neighborhood's inventories are left out: " + std::string(ex.what()));
        }
    }
    return hoodImage;
}

std::optional<std::vector<std::uint8_t>> Game::withBio(std::span<const std::uint8_t> file, const std::string& text, CharacterEdits& edits) {
    try {
        std::vector<std::uint8_t> out = ts2::sim::rewriteBio(file, text, ts2::str::textLanguage());
        ++edits.bios;
        return out;
    } catch (const std::exception& ex) {
        ts2::diag::warning("save: a Sim's bio is left out: " + std::string(ex.what()));
        return std::nullopt;
    }
}

// A look that can't be written is left out alone. Takes the bios of these Sims out of `bios`.
bool Game::addChangedLooks(CharacterEdits& edits, std::map<std::int16_t, std::string>& bios) {
    std::optional<std::set<std::uint64_t>> takenMaterials;  // read once, when a face is saved
    for (const auto& changed : lotLife_->changedLooks()) {
        const auto* petLook = lotLife_->changedCharacter(changed.neighbor);
        const std::vector<std::uint8_t> character = petLook != nullptr ? *petLook : readFile(changed.file);
        if (character.empty()) {
            return false;
        }
        std::vector<std::uint8_t> bytes;
        try {
            bytes = ts2::sim::rewriteOutfitLook(character, changed.look);
        } catch (const std::exception& ex) {
            ts2::diag::warning("save: the changed look of " + ts2::paths::utf8Text(changed.file.filename()) + " is left out: " + ex.what());
            continue;
        }
        // A makeup change or plastic surgery builds the face anew. A face that fails stays as saved.
        if (changed.face || changed.reshaped) {
            if (!takenMaterials) {
                takenMaterials = ts2::sim::characterMaterials(changed.file.parent_path());
            }
            try {
                bytes = lotLife_->withNewFace(character, changed, *takenMaterials);
                edits.faces.push_back(changed.neighbor);
            } catch (const std::exception& ex) {
                ts2::diag::warning("save: the new face of " + ts2::paths::utf8Text(changed.file.filename()) + " is left out: " + ex.what());
            }
        }
        // The rewrite took out the portrait of the Sim's age and its shadow, which are drawn anew.
        if (const std::uint32_t age = ts2::propset::number(changed.look.properties, "age"); age != 0) {
            const auto portrait = portraitToSave(changed.neighbor);
            const auto picture = portrait ? ts2::image::encodeJpegWithAlpha(*portrait) : std::vector<std::uint8_t>{};
            const auto shadow = portrait ? ts2::image::encodeJpegWithAlpha(ts2::content::portraitSilhouette(*portrait)) : std::vector<std::uint8_t>{};
            try {
                if (picture.empty() || shadow.empty()) {
                    throw std::runtime_error("it can't be drawn");
                }
                bytes = ts2::sim::withPortrait(bytes, age, picture, shadow);
            } catch (const std::exception& ex) {
                ts2::diag::warning("save: a Sim's portrait is left out: " + std::string(ex.what()));
            }
        }
        if (const auto bio = bios.find(changed.neighbor); bio != bios.end()) {
            if (auto with = withBio(bytes, bio->second, edits)) {
                bytes = std::move(*with);
            }
            bios.erase(bio);
        }
        edits.files[changed.file] = std::move(bytes);
        if (petLook != nullptr) {
            edits.petLooks.push_back(changed.neighbor);
        }
    }
    return true;
}

namespace {

// The packages of the neighborhoods besides `open` that place a lot a script changed, such as a shop
// in the shopping district bought from home. Each with its owner number (see World::archiveOwner).
std::map<std::filesystem::path, std::int16_t> otherChangedNeighborhoods(const std::filesystem::path& folder, const std::set<std::filesystem::path>& open,
                                                                        const ts2::sim::World& world) {
    std::set<std::int32_t> changed;
    const auto add = [&](std::int32_t lot) {
        if (const auto neighborhood = world.placedLotNeighborhood(lot)) {
            changed.insert(*neighborhood);
        }
    };
    for (const auto& [lot, changes] : world.lotChanges()) {
        add(lot);
    }
    for (const auto& [lot, business] : world.changedBusinesses()) {
        add(lot);
    }
    for (const std::int32_t lot : ts2::sim::lotsWithChangedInventories(world)) {
        if (world.archiveOwner(ts2::sim::InventoryKind::Lot, lot) < 0) {
            add(lot);
        }
    }
    for (const auto& [archive, owner] : world.deletedArchives()) {
        if (owner < 0) {
            changed.insert(-owner);
        }
    }
    if (changed.empty()) {
        return {};
    }
    const auto identityOf = [](const std::filesystem::path& package) -> std::optional<ts2::nhoodid::NeighborhoodId> {
        try {
            return ts2::content::neighborhoodIdentity(package);
        } catch (const std::exception&) {  // a broken package can't stop the save
            return std::nullopt;
        }
    };
    for (const std::filesystem::path& package : open) {
        if (const auto id = identityOf(package)) {
            changed.erase(id->id);
        }
    }
    std::map<std::filesystem::path, std::int16_t> found;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !changed.empty() && !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".package" || open.contains(it->path())) {
            continue;
        }
        if (const auto id = identityOf(it->path()); id && changed.erase(id->id) > 0) {
            found.emplace(it->path(), static_cast<std::int16_t>(-id->id));
        }
    }
    if (!changed.empty()) {
        ts2::diag::warning("save: the package of a lot a script changed was not found, so the change is left out");
    }
    return found;
}

} // namespace

void Game::addBios(CharacterEdits& edits, const std::map<std::int16_t, std::string>& bios) {
    for (const auto& [neighbor, text] : bios) {
        const auto path = lotLife_->simulation().characterFile(neighbor);
        if (!path) {
            continue;
        }
        const std::vector<std::uint8_t> character = readFile(*path);
        if (character.empty()) {
            ts2::diag::warning("save: a Sim's bio is left out: its character file could not be read");
            continue;
        }
        if (auto bytes = withBio(character, text, edits)) {
            edits.files[*path] = std::move(*bytes);
        }
    }
}

// The first names and surnames scripts gave Sims. A Sim made this run already has them in its new file.
void Game::addNames(CharacterEdits& edits, const ts2::sim::NewCharacterFiles& made) {
    const auto& world = lotLife_->simulation().world();
    const auto put = [&](std::int16_t neighbor, const std::optional<std::string>& name, auto rewrite) {
        const auto path = lotLife_->simulation().characterFile(neighbor);
        if (!path || !name || std::ranges::any_of(made.files, [&](const auto& f) { return f.path == *path; })) {
            return;
        }
        const auto kept = edits.files.find(*path);
        const std::vector<std::uint8_t> base = kept != edits.files.end() ? kept->second : readFile(*path);
        if (base.empty()) {
            ts2::diag::warning("save: a Sim's new name is left out: its character file could not be read");
            return;
        }
        try {
            edits.files[*path] = rewrite(base, *name, ts2::str::textLanguage());
        } catch (const std::exception& ex) {
            ts2::diag::warning("save: a Sim's new name is left out: " + std::string(ex.what()));
        }
    };
    for (const std::int16_t neighbor : world.renamedFirstNames()) {
        put(neighbor, world.neighborFirstName(neighbor), ts2::sim::rewriteFirstName);
    }
    for (const std::int16_t neighbor : world.renamedSurnames()) {
        put(neighbor, world.neighborSurname(neighbor), ts2::sim::rewriteSurname);
    }
}

void Game::addInventories(CharacterEdits& edits, const ts2::sim::LotSaveCounts& counts, SavedArchives& archives) {
    const auto& world = lotLife_->simulation().world();
    // A Sim's inventory objects go into its character file. If they don't fit, they wait for
    // the next save.
    std::map<std::int16_t, std::pair<std::vector<std::uint32_t>, std::vector<const ts2::sim::WrittenArchive*>>> archivesByOwner;
    for (const auto& [id, owner] : world.deletedArchives()) {
        if (owner > 0) {
            archivesByOwner[owner].first.push_back(id);
        }
    }
    for (const ts2::sim::WrittenArchive& a : counts.archives) {
        if (a.owner > 0) {
            archivesByOwner[a.owner].second.push_back(&a);
        }
    }
    for (const auto& [owner, lists] : archivesByOwner) {
        const auto& [deleted, written] = lists;
        const auto path = lotLife_->simulation().characterFile(owner);
        const auto lastId = world.lastArchiveId(owner);
        if (!path || (!written.empty() && !lastId)) {
            continue;
        }
        const auto kept = edits.files.find(*path);
        const std::vector<std::uint8_t> base = kept != edits.files.end() ? kept->second : readFile(*path);
        std::vector<ts2::sim::ArchiveBytes> bytes;
        for (const auto* a : written) {
            bytes.push_back({a->id, a->bytes, a->pictures});
        }
        try {
            edits.files[*path] = ts2::sim::withArchives(base, deleted, bytes, lastId);
            for (const auto* a : written) {
                archives.saved.emplace_back(a->id, owner);
            }
            archives.deleted.push_back(owner);
        } catch (const std::exception& ex) {
            ts2::diag::warning("save: objects put in or taken out of a Sim's inventory are left out: " + std::string(ex.what()));
        }
    }
}

// Someone unlinked from their character keeps only names and pictures in the file, for the family trees.
void Game::addUnlinkedSims(CharacterEdits& edits) {
    constexpr std::uint32_t kAgeData = 0xAC598EAC;
    auto& simulation = lotLife_->simulation();
    for (const std::int16_t neighbor : simulation.world().unlinkedNeighbors()) {
        const auto path = simulation.characterFile(neighbor);
        if (!path) {
            continue;
        }
        const auto edited = edits.files.find(*path);
        try {
            ts2::dbpf::PackageImage character = ts2::dbpf::readImage(edited != edits.files.end() ? edited->second : readFile(*path));
            // Without a look it was already saved this way.
            if (std::ranges::none_of(character.resources, [](const auto& r) { return r.key.type == kAgeData; })) {
                continue;
            }
            putPacksRecord(character);
            edits.files[*path] = ts2::dbpf::writeImage(ts2::sim::familyTreeCharacter(std::move(character), installedPacksRecord_));
        } catch (const std::exception& ex) {
            ts2::diag::warning("save: the file of an unlinked Sim stays as it was: " + std::string(ex.what()));
        }
    }
}

void Game::dropSavedArchives(const SavedArchives& archives) {
    auto& world = lotLife_->simulation().world();
    for (const std::int16_t owner : archives.deleted) {
        world.forgetDeletedArchives(owner);
    }
    for (const auto& [id, owner] : archives.saved) {
        // A copied object stays on the lot.
        if (const auto pending = world.takePendingArchive(id, owner); pending && !pending->copied) {
            for (const auto& object : pending->objects) {
                for (const std::int16_t part : object.parts) {
                    if (auto* o = world.findIncludingRemoved(part)) {
                        world.remove(*o);
                    }
                }
            }
        }
    }
}

void Game::readCharactersAgain(const std::vector<std::filesystem::path>& files) {
    for (const auto& path : files) {
        try {
            assets_.get()->refreshCharacterFile(path);
            lotLife_->simulation().refreshPackage(path);
        } catch (const std::exception& ex) {
            ts2::diag::warning("save: a rewritten character file could not be read again: " + std::string(ex.what()));
        }
    }
}

std::string Game::saveLot(bool writeLot) {
    if (!inLot_ || !lotLife_ || lotFile_.empty()) {
        return "no lot is being played";
    }
    if (options_.lock == nullptr) {
        return "the save folder is not held by this game";
    }
    // What is only planned or in the hand must not be saved. Plans go first, as settling the hand sells
    // for good what a planned demolish put aside.
    if (lotContent_) {
        stopPlans();
    }
    settleHand();
    lotLife_->inventoryCommit();
    if (writeLot) {
        ts2::sim::endCutscene(lotLife_->simulation().world());  // its props must not be saved
        if (lotContent_) {
            lotLife_->simulation().valueBuilding(*lotContent_);
        }
    }
    // The game saves from Options, where Live mode's tool is off.
    lotLife_->simulation().setLiveTool(false);
    saveCardTexts();
    try {
        const std::vector<std::uint8_t> file = readFile(lotFile_);
        if (file.empty()) {
            return "the lot's package could not be read";
        }
        const auto hoodFile = openFolder_ / (openFolder_.filename().u8string() + u8"_Neighborhood.package");
        const std::vector<std::uint8_t> hoodBytes = readFile(hoodFile);
        if (hoodBytes.empty()) {
            return "the neighborhood's package could not be read";
        }
        // A sub-neighborhood's lot keeps its records in its own package.
        const bool subHood = openPackage_ != ts2::content::neighborhoodPackage(openFolder_);
        const std::vector<std::uint8_t> subHoodBytes = subHood ? readFile(openPackage_) : std::vector<std::uint8_t>{};
        if (subHood && subHoodBytes.empty()) {
            return "the neighborhood's package could not be read";
        }
        ts2::dbpf::PackageImage package = ts2::dbpf::readImage(file);
        if (!ts2::sim::canSaveLot(package)) {
            return "the lot was last saved by an older version of the game, which NeoTS2 cannot write yet";
        }
        const std::optional<ts2::sim::LotCameraView> view = cameraToSave();
        // Sims made this run are saved with their files, or not at all.
        ts2::sim::NewCharacterFiles made = lotLife_->newCharacterFiles(openFolder_, packsRecord());
        if (!made.problem.empty()) {
            ts2::diag::warning("save: Sims made this run are left out: " + made.problem);
        }
        const ts2::sim::LotSaveCounts counts =
            ts2::sim::fillLotPackage(
                package, lotLife_->simulation(), view ? &*view : nullptr, made.neighbors, [this](std::int16_t sim) { return drawnSimPlace(sim); },
                [this](std::int16_t sim) { return drawnSimJoints(sim); }, runningEffectsOf(),
                [this](std::int16_t object) { return lotLife_->drawnMorphs(lot_, lotPose_, object); },
                [this](const std::string& model) -> std::optional<std::vector<ts2::cobject::PosedJoint>> {
                    const auto rig = lotLife_->objectMaterials().objectRig(model, {});
                    return rig && !rig->nodes.empty() ? std::optional(restJoints(*rig)) : std::nullopt;
                },
                [this](std::int16_t object) { return lotLife_->lookBoxPoint(object); });
        const int buildRecords = putBuildWork(package);
        ts2::sim::putTileLists(package, lotLife_->simulation().world());
        if (lotContent_) {
            ts2::sim::putCornerHeights(package, *lotContent_);
        }
        putPacksRecord(package);
        const ts2::lotrecords::ViewRecord shown = shownView();
        ts2::sim::putViewRecord(package, shown);
        const bool outdated = writeLot && ts2::scene::imposterOutdated(redrawnImposters(openFolder_), lotFile_);
        if (outdated || (writeLot && buyHand_.changedLot())) {
            for (const auto& resource : package.resources) {
                if (resource.key.type != ts2::nhood::kLotInfoType) {
                    continue;
                }
                if (const auto own = ts2::nhood::readLotInfo(resource.compressed ? ts2::qfs::decompress(resource.bytes) : resource.bytes)) {
                    ts2::content::putLotSnapshots(package, drawLotPictures(own->ownFacing));
                }
                break;
            }
        }
        ts2::dbpf::PackageImage hood = ts2::dbpf::readImage(hoodBytes);
        ts2::sim::HoodSaveCounts hoodCounts = ts2::sim::fillNeighborhoodPackage(
            hood, package, enteredLot_, lotLife_->simulation().world(), lotLife_->simulation().globals(), made.leftOut,
            subHood ? ts2::sim::HoodPart::Sims : ts2::sim::HoodPart::All);
        int newClothes = 0;
        if (const auto& added = lotLife_->simulation().world().addedToWardrobes(); !added.empty()) {
            newClothes = ts2::sim::addToWardrobes(hood, added, ts2::sim::newNumber(lotLife_->simulation()),
                                                  [this](const ts2::scenegraph::Link& outfit) { return lotLife_->pieceProduct(outfit); });
        }
        ts2::content::SaveWriter writer(*options_.lock);
        if (writeLot) {
            writer.add(lotFile_, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
            if (buildRecords > 0) {
                if (const int others = addBuildingLots(writer, ts2::dbpf::readImage(file), package); others > 0) {
                    ts2::diag::info(std::format("save: {} other lots of the apartment building get its walls and floors", others));
                }
            }
        }
        SavedArchives archives;
        writer.add(hoodFile, withHoodInventories(ts2::dbpf::writeImage(hood), counts, archives, 0), ts2::content::SaveTarget::Replace);
        if (subHood) {
            ts2::dbpf::PackageImage own = ts2::dbpf::readImage(subHoodBytes);
            const ts2::sim::HoodSaveCounts place = ts2::sim::fillNeighborhoodPackage(
                own, package, enteredLot_, lotLife_->simulation().world(), lotLife_->simulation().globals(), made.leftOut,
                ts2::sim::HoodPart::Place);
            hoodCounts.lotDescription = place.lotDescription;
            hoodCounts.weather = place.weather;
            hoodCounts.inventories += place.inventories;
            const std::int16_t owner = lotLife_->simulation().world().archiveOwner(ts2::sim::InventoryKind::Lot, static_cast<std::int32_t>(enteredLot_));
            writer.add(openPackage_, owner < 0 ? withHoodInventories(ts2::dbpf::writeImage(own), counts, archives, owner) : ts2::dbpf::writeImage(own),
                       ts2::content::SaveTarget::Replace);
        }
        for (const auto& [other, place] : otherChangedNeighborhoods(openFolder_, {hoodFile, openPackage_}, lotLife_->simulation().world())) {
            try {
                const auto& world = lotLife_->simulation().world();
                ts2::dbpf::PackageImage image = ts2::dbpf::readImage(readFile(other));
                const int changed = ts2::sim::saveLotChanges(image, world, made.leftOut, place);
                SavedArchives here;
                writer.add(other, withHoodInventories(ts2::dbpf::writeImage(image), counts, here, place), ts2::content::SaveTarget::Replace);
                archives.saved.insert(archives.saved.end(), here.saved.begin(), here.saved.end());
                archives.deleted.insert(archives.deleted.end(), here.deleted.begin(), here.deleted.end());
                hoodCounts.changedLots += changed;
            } catch (const std::exception& ex) {  // the lot being played is still saved
                ts2::diag::warning(std::string("save: a changed lot's neighborhood can't be read, so the change is left out: ") + ex.what());
            }
        }
        std::map<std::int16_t, std::vector<std::uint8_t>> redrawn;
        CharacterEdits edits;
        auto bios = lotLife_->simulation().world().neighborBios();
        for (ts2::sim::NewCharacterFile& newFile : made.files) {
            if (const auto bio = bios.find(newFile.neighbor); bio != bios.end()) {
                if (auto with = withBio(newFile.bytes, bio->second, edits)) {
                    newFile.bytes = std::move(*with);
                }
                bios.erase(bio);
            }
            if (lotLife_->hasLookInMemory(newFile.neighbor)) {
                redrawn.try_emplace(newFile.neighbor, newFile.bytes);
            }
            writer.add(newFile.path, std::move(newFile.bytes), ts2::content::SaveTarget::Create);
        }
        if (auto picture = familyPictureFile()) {
            writer.add(picture->first, std::move(picture->second), ts2::content::SaveTarget::Replace);
        }
        if (!addChangedLooks(edits, bios)) {
            return "a character file could not be read";
        }
        addBios(edits, bios);
        addNames(edits, made);
        addInventories(edits, counts, archives);
        addUnlinkedSims(edits);
        for (const auto& changed : {std::cref(edits.faces), std::cref(edits.petLooks)}) {
            for (const std::int16_t neighbor : changed.get()) {
                const auto path = lotLife_->simulation().characterFile(neighbor);
                if (const auto at = path ? edits.files.find(*path) : edits.files.end(); at != edits.files.end()) {
                    redrawn.try_emplace(neighbor, at->second);
                }
            }
        }
        std::vector<std::filesystem::path> rewritten;
        for (auto& [path, bytes] : edits.files) {
            writer.add(path, std::move(bytes), ts2::content::SaveTarget::Replace);
            rewritten.push_back(path);
        }
        writer.commit();
        unsavedNewLot_.reset();
        dropSavedArchives(archives);
        if (hoodCounts.savedFunds) {
            lotLife_->simulation().world().setFamilyLastSavedFunds(hoodCounts.savedFunds->first, hoodCounts.savedFunds->second);
        }
        for (const ts2::sim::NewCharacterFile& newFile : made.files) {
            lotLife_->simulation().addCharacterFile(newFile.neighbor, newFile.path);
        }
        readCharactersAgain(rewritten);
        for (const auto& [neighbor, bytes] : redrawn) {
            lotLife_->characterSaved(neighbor, bytes);
        }
        ts2::diag::info(std::format("saved the lot: {} objects, {} of them new, {} left out, {} build records, {} Sim descriptions, {} new character "
                                    "files, {} rewritten character files, {} faces, {} bios, {} inventory archives ({} left out), {} clothes",
                                    counts.objects, counts.objectsAdded, counts.objectsUnnamed, buildRecords, hoodCounts.descriptions,
                                    made.files.size(), rewritten.size(), edits.faces.size(), edits.bios, archives.saved.size(),
                                    counts.archivesLeftOut, newClothes));
        // Nothing left to ask about on leaving.
        lotRan_ = false;
        if (writeLot) {
            rememberedView_ = shown;
            // The note counts only while the package keeps its pictures, and this save may have added a painting
            // or photo.
            if (outdated && !buyHand_.changedLot()) {
                ts2::scene::noteImposterOutdated(redrawnImposters(openFolder_), lotFile_);
            }
            noteLotImposter(buyHand_.changedLot());
        }
        buyHand_.lotSaved();
        hoodSavedInLot_ = true;
        return {};
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

// Each object's effects. Empty before they start, so a save keeps the loaded ones.
std::function<std::vector<ts2::xobj::Effect>(std::int16_t)> Game::runningEffectsOf() {
    if (!lotEffects_) {
        return {};
    }
    return [this](std::int16_t object) {
        std::vector<ts2::xobj::Effect> out;
        for (const auto& e : lotEffects_->saved(object)) {
            out.push_back({e.name, e.bone, static_cast<std::uint32_t>(e.number), static_cast<std::uint32_t>(e.kind), e.keep});
        }
        return out;
    };
}

void Game::saveLotShown(std::function<void(const std::string& problem)> after, bool leaving, bool toNeighborhood) {
    if (inLot_ && lotLife_) {
        constexpr std::uint32_t kLeaveLotFlags = 0x3801, kLoadingScreen = 0x0CE5F8D7;
        lotLife_->simulation().tellSaving(leaving ? kLeaveLotFlags : 0, leaving ? kLoadingScreen : 0);
    }
    savingPopup_.open(screen_, uiWidth_, uiHeight_);
    afterShownSave_ = std::move(after);
    saveEndsLiveMode_ = toNeighborhood;
    // This frame draws the box, the next one saves.
    shownSaveFrames_ = 2;
}

void Game::runShownSave() {
    if (shownSaveFrames_ == 0 || --shownSaveFrames_ > 0) {
        return;
    }
    if (std::exchange(saveEndsLiveMode_, false) && inLot_ && lotLife_) {
        lotLife_->simulation().showLoadingScreen();
    }
    const std::string problem = inLot_ ? saveLot() : "not on a lot";
    savingPopup_.close(screen_);
    if (auto after = std::move(afterShownSave_)) {
        afterShownSave_ = nullptr;
        after(problem);
    }
}

} // namespace app
