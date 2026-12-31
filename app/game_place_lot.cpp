#include "game.hpp"
#include "first_load.hpp"
#include "lot_view.hpp"
#include "message_box.hpp"
#include "neighborhood.hpp"

#include "content/lot_build_save.hpp"
#include "content/save_writer.hpp"
#include "diag/log.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/lot_description.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "paths/names.hpp"
#include "scene/neighborhood_paint.hpp"
#include "scene/assets.hpp"
#include "scene/imposters.hpp"
#include "scene/neighborhood_scene.hpp"
#include "sim/beach_shape.hpp"
#include "sim/lot_first_entry.hpp"
#include "sim/lot_household.hpp"
#include "sim/lot_move.hpp"
#include "sim/lot_place.hpp"
#include "sim/sim_random.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <future>
#include <iterator>
#include <random>
#include <set>
#include <stdexcept>
#include <utility>

namespace app {

namespace pf = ts2::platform;

namespace {

constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A, kUiText = 0x7FA7DC7C;  // leakcheck: ok
// "<Enter Lot Name>" (Neighborhood text 0x83, numbered from 1 as the game asks for it).
constexpr std::uint32_t kEnterLotName = 0x0083001D;  // a string id, leakcheck: ok
// "There can only be one lot with a particular name in the neighborhood..." and its title "Lot name
// not unique!" (Neighborhood text 0x82).
constexpr std::uint32_t kNameTakenText = 0x00820008, kNameTakenTitle = 0x00820009;  // string ids, leakcheck: ok
// "Your lot name cannot include any of the following characters:", the characters and the title
// "Invalid lot name" (UIText 0x99).
constexpr std::uint32_t kBadNameText = 0x00990009, kBadNameCharacters = 0x0099000A, kBadNameTitle = 0x0099000B;  // string ids, leakcheck: ok
constexpr std::uint32_t kOkText = 0x008E0001, kOkButton = 2;  // a string id, leakcheck: ok

std::vector<std::uint8_t> readWhole(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::filesystem::path lotFileOf(const std::filesystem::path& folder, std::int32_t id) {
    return folder / "Lots" / (folder.filename().u8string() + u8"_Lot" + std::filesystem::path(std::to_string(id)).u8string() + u8".package");
}

// A catalog package's lot info, none when it has none or readLotInfo refuses it.
std::optional<ts2::nhood::LotInfoRecord> catalogLotInfo(const ts2::dbpf::PackageImage& package) {
    for (const auto& r : package.resources) {
        if (r.key.type == ts2::nhood::kLotInfoType) {
            return ts2::nhood::readLotInfo(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
        }
    }
    return std::nullopt;
}

// The objects the Sims' inventories in a catalog lot name that the game has. A token of any other
// is left out when the household joins (see mergeTemplateRecords).
std::set<std::uint32_t> inventoryObjects(const ts2::dbpf::PackageImage& catalog, ts2::scene::Assets& assets) {
    std::set<std::uint32_t> out;
    for (const auto& r : catalog.resources) {
        if (r.key.type != ts2::ngbh::kLotSimInventoryType) {
            continue;
        }
        const auto inventory = ts2::ngbh::readLotSimInventory(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes);
        if (!inventory) {
            continue;
        }
        for (const auto* tokens : {&inventory->counted, &inventory->singular}) {
            for (const auto& token : *tokens) {
                if (assets.objectDefinition(token.guid) != nullptr) {
                    out.insert(token.guid);
                }
            }
        }
    }
    return out;
}

// A catalog lot's character files: LotCatalog/cx_Character_<its name>_<GUID>.package.
std::vector<std::filesystem::path> catalogCharacterFiles(const std::filesystem::path& catalogLot) {
    std::vector<std::filesystem::path> out;
    const auto lower = [](std::string text) {
        for (char& c : text) {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return text;
    };
    const std::string prefix = lower("cx_Character_" + ts2::paths::utf8Text(catalogLot.stem()) + "_");
    std::error_code ec;
    for (std::filesystem::directory_iterator it(catalogLot.parent_path(), ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = lower(ts2::paths::utf8Text(it->path().filename()));
        if (it->is_regular_file(ec) && name.starts_with(prefix) && name.ends_with(".package")) {
            out.push_back(it->path());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

// The name the Rename dialog starts with: the house's own, or when a lot has that name already the
// first of "<name>_000" to "<name>_999" no lot has. The house's own when all are taken (what the game
// does then is not known yet).
std::string defaultLotName(const ts2::sim::MoveHood& hood, std::int32_t self, const std::string& name) {
    if (!ts2::sim::lotNameTaken(hood, name, self)) {
        return name;
    }
    for (int n = 0; n < 1000; ++n) {
        std::string numbered = std::format("{}_{:03}", name, n);
        if (!ts2::sim::lotNameTaken(hood, numbered, self)) {
            return numbered;
        }
    }
    return name;
}

} // namespace

void Game::startPlacingLot(const app::NeighborhoodUi::PlaceChoice& choice) {
    stopPlacingLot();
    auto& tool = placeLot_;
    if (tool.saved.valid()) {
        return;
    }
    if (!moveLot_.data.valid()) {
        showMoveLot(false, 0);
    }
    saveDecorations();
    std::string why;
    std::optional<ts2::sim::MoveHood> hood;
    ts2::dbpf::PackageImage package;
    if (!readHoodOnce(moveLot_, openPackage_, package, hood, why)) {
        ts2::diag::error("a lot could not be placed: " + why);
        return;
    }
    std::int32_t next = nextLotId_;
    const auto id = ts2::sim::newLotId(next, [&](std::int32_t id) {
        std::error_code ec;
        return std::filesystem::exists(lotFileOf(openFolder_, id), ec);
    });
    // A description under the id without its lot file would be overwritten. The game's ids come
    // from the lot files alone, so this only guards against a broken neighborhood.
    if (!id || hood->lots.contains(*id)) {
        ts2::diag::error("a lot could not be placed: no free lot id");
        return;
    }
    if (choice.emptySize >= 0) {
        tool.size = ts2::sim::emptyLotSize(choice.emptySize);
        if (!tool.size) {
            ts2::diag::warning(std::format("empty lot size {} can't be placed yet", choice.emptySize));
            tool.size.reset();
            return;
        }
        // The facing an empty lot starts at is not known yet.
        tool.spot = {0, 0, 0};
    } else {
        std::optional<ts2::nhood::LotInfoRecord> info;
        try {
            const ts2::dbpf::PackageImage catalog = ts2::dbpf::readImage(readWhole(choice.catalogLot));
            info = catalogLotInfo(catalog);
            tool.household = ts2::sim::holdsHousehold(catalog);
            tool.specialty = choice.specialty;
            tool.householdObjects.clear();
            if (tool.household) {
                if (!assets_.valid() || assets_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
                    throw std::runtime_error("the game's objects are still loading");
                }
                tool.householdObjects = inventoryObjects(catalog, *assets_.get());
            }
        } catch (const std::exception& ex) {
            why = ex.what();
        }
        if (!info) {
            ts2::diag::error(std::format("{} could not be placed: {}", ts2::paths::utf8Text(choice.catalogLot.filename()), why.empty() ? "no lot info" : why));
            return;
        }
        ts2::sim::addCatalogLot(*hood, *id, *info);
        tool.catalogLot = choice.catalogLot;
        // The facing a house starts at is not known yet. It starts at the one it was built at.
        tool.spot = {0, 0, info->ownFacing};
    }
    tool.hood = std::move(hood);
    tool.package = std::move(package);
    tool.id = *id;
    tool.nextId = next;
    tool.ok = false;
    tool.asking = false;
    tool.cursor = app::Cursors::kArrow;
    hoodUi_.showTag(0, 0, 0);
    if (!tool.size) {
        showNewLotImposter(true);
    }
}

void Game::placeLotMouse(const ts2::platform::Event& e, float x, float y, const std::array<float, 3>& ray, bool overPanels) {
    (void)x;
    (void)y;
    auto& tool = placeLot_;
    if (!tool.carrying()) {
        return;
    }
    const bool free = !neighborhoodCovered() && !dialogOpen() && !placeLotDialog_.isOpen() && !hoodRefreshing_.valid() && !hoodSceneInUse() &&
                      !loading(lotSimBuilding_) && !lotSaveRunning();
    const auto ground = [&]() -> std::optional<std::array<float, 3>> {
        if (!hood_.scene.terrain) {
            return std::nullopt;
        }
        const auto camera = orbit_.camera();
        return app::hoodGroundHit(*hood_.scene.terrain, {camera.eye[0], camera.eye[1], camera.eye[2]}, ray);
    };
    const bool left = e.button == pf::MouseButton::Left;
    if (e.type == pf::Event::Type::MouseDown && left) {
        if (!free || overPanels) {
            return;
        }
        if (const auto at = ground()) {
            tool.turnFrom = std::array<float, 2>{(*at)[0], (*at)[1]};
        }
        return;
    }
    if (e.type == pf::Event::Type::MouseMotion) {
        const auto at = ground();
        if (!at) {
            return;
        }
        if (tool.turnFrom) {
            const auto facing = app::facingFromDrag((*tool.turnFrom)[0], (*tool.turnFrom)[1], (*at)[0], (*at)[1]);
            if (facing && *facing != tool.spot.facing) {
                tool.spot.facing = *facing;
                carryNewLot();
                tool.cursor = app::turnCursor(*facing);
            }
            return;
        }
        const auto tx = static_cast<std::int32_t>(std::floor((*at)[0] / 10)), ty = static_cast<std::int32_t>(std::floor((*at)[1] / 10));
        if (tx != tool.spot.x || ty != tool.spot.y || moveLot_.instance < 0) {
            tool.spot.x = tx;
            tool.spot.y = ty;
            carryNewLot();
        }
        return;
    }
    if (e.type == pf::Event::Type::MouseUp && left) {
        // A release places the lot where it fits, asking for its name first, and keeps carrying it otherwise.
        tool.turnFrom.reset();
        tool.cursor = app::Cursors::kArrow;
        if (!free || overPanels) {
            return;
        }
        carryNewLot();
        if (!tool.ok) {
            return;
        }
        endCameraDrag();
        if (!tool.size && (tool.household || tool.specialty)) {
            // A house with its household or a specialty lot is placed at once under its own name, as
            // the game asks for none. What it does when another lot has that name is not known yet.
            savePlacedLot(tool.hood->lots.at(tool.id).own.name, 0);
            return;
        }
        bool open = false;
        if (tool.size) {
            open = placeLotDialog_.open(screen_, uiWidth_, uiHeight_, app::PlaceLotDialog::Kind::ChooseLotType, data_.text(kNeighborhoodText, kEnterLotName));
        } else {
            const auto& own = tool.hood->lots.at(tool.id).own;
            open = placeLotDialog_.open(screen_, uiWidth_, uiHeight_, app::PlaceLotDialog::Kind::Rename, defaultLotName(*tool.hood, tool.id, own.name));
        }
        if (!open) {
            ts2::diag::error("the lot naming dialog is missing");
            return;
        }
        tool.asking = true;
        showHoodInstances();
    }
}

void Game::carryNewLot() {
    auto& tool = placeLot_;
    if (!tool.hood || !hood_.scene.terrain || !moveLot_.data.valid()) {
        return;
    }
    const auto data = moveLot_.data.get();
    if (!data) {
        tool.ok = false;
        return;
    }
    const auto rules = catalogRules(data->catalog);
    // MaxLotSlope is in degrees. The game turns it into the slope's tangent with this factor.
    const float maxSlope = std::tan(data->tunables.maxSlope * 0.0174444f);
    ts2::sim::TileRect rect;
    std::array<bool, 4> roadSides{};
    if (tool.size) {
        tool.ok = ts2::sim::checkEmptyLotSpot(*tool.hood, *tool.size, tool.spot, rules, maxSlope).ok;
        rect = ts2::sim::emptyLotRect(*tool.size, tool.spot);
        // An empty lot's ghost marks the road row on its facing side.
        roadSides[tool.spot.facing & 3] = true;
    } else {
        const auto& record = tool.hood->lots.at(tool.id);
        tool.ok = ts2::sim::checkLotSpot(*tool.hood, tool.id, tool.spot, rules, maxSlope).ok;
        rect = ts2::sim::lotRectAt(record, tool.spot);
        // A house's marks its own road sides, turned to the spot.
        const unsigned turn = (static_cast<unsigned>(tool.spot.facing) - record.own.ownFacing + 4) & 3;
        for (unsigned i = 0; i < 4; ++i) {
            roadSides[(turn + i) % 4] = (record.own.roadSides >> i & 1) != 0;
        }
        // The house's imposter follows as a moved lot's does, standing on the highest corner of the
        // ground under it.
        if (const auto highest = app::highestCorner(*hood_.scene.terrain, rect); highest && tool.imposterShown) {
            float elevation = 0;
            std::memcpy(&elevation, &record.elevation, sizeof elevation);
            const ts2::sim::LotSpot added{static_cast<std::int32_t>(record.x), static_cast<std::int32_t>(record.y), record.facing};
            moveImposter(tool.id, app::imposterPlace(record, tool.spot, *highest) * app::imposterPlace(record, added, elevation).rigidInverse(), tool.moved);
        }
    }
    showLotGhost(rect, roadSides, tool.spot.facing, tool.ok);
}

void Game::showNewLotImposter(bool show) {
    auto& tool = placeLot_;
    if (!hood_.scene.terrain || show == tool.imposterShown) {
        return;
    }
    const auto lot = static_cast<std::uint32_t>(tool.id);
    ts2::scene::PaintedTerrain with;
    if (show) {
        if (!tool.hood || !tool.hood->lots.contains(tool.id)) {
            return;
        }
        std::vector<std::string> warnings;
        bool added = false;
        try {
            added = ts2::scene::addImposter(with, tool.catalogLot, app::imposterDescription(tool.hood->lots.at(tool.id)), hood_.stats.imposterZOffset, warnings);
        } catch (const std::exception& ex) {
            warnings.push_back(ex.what());
        }
        for (const auto& w : warnings) {
            ts2::diag::warning(ts2::paths::utf8Text(tool.catalogLot.filename()) + ": " + w);
        }
        if (!added) {
            return;
        }
    }
    // Instances of the lot's imposter objects are not made for a carried house, so only its parts change.
    ts2::scene::replaceImposter(*hood_.scene.terrain, lot, std::move(with));
    renderer_.addImposters(hood_.scene);
    tool.imposterShown = show;
    tool.moved = {};
}

void Game::stopPlacingLot() {
    auto& tool = placeLot_;
    if (placeLotDialog_.isOpen() && renamingLot_ == 0) {
        placeLotDialog_.close(screen_);
    }
    if (!tool.hood && !tool.asking) {
        return;
    }
    showNewLotImposter(false);
    tool.hood.reset();
    tool.package = {};
    tool.catalogLot.clear();
    tool.household = false;
    tool.specialty = false;
    tool.size.reset();
    tool.turnFrom.reset();
    tool.asking = false;
    tool.ok = false;
    tool.cursor = app::Cursors::kArrow;
    showHoodInstances();
}

void Game::answerPlaceLotDialog(app::PlaceLotDialog::Answer answer) {
    auto& tool = placeLot_;
    if (renamingLot_ != 0) {
        answerRenameLot(answer);
        return;
    }
    if (answer == app::PlaceLotDialog::Answer::None || !tool.asking || !tool.hood) {
        return;
    }
    if (answer == app::PlaceLotDialog::Answer::Cancel) {
        // Cancel goes back to carrying the lot.
        placeLotDialog_.close(screen_);
        tool.asking = false;
        carryNewLot();
        showHoodInstances();
        return;
    }
    const std::string name = placeLotDialog_.name();
    const auto refuse = [&](const std::string& title, const std::string& message) {
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, title, message, {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
        placeLotDialog_.refuseOk(screen_);
    };
    if (placeLotDialog_.kind() == app::PlaceLotDialog::Kind::Rename) {
        // Only a name other than the one the dialog started with is checked against the other lots.
        const auto& own = tool.hood->lots.at(tool.id).own;
        if (name != defaultLotName(*tool.hood, tool.id, own.name) && ts2::sim::lotNameTaken(*tool.hood, name, tool.id)) {
            refuse(data_.text(kNeighborhoodText, kNameTakenTitle), data_.text(kNeighborhoodText, kNameTakenText));
            return;
        }
    } else {
        if (!app::lotTypeNameAllowed(name)) {
            refuse(data_.text(kUiText, kBadNameTitle), data_.text(kUiText, kBadNameText) + "\n" + data_.text(kUiText, kBadNameCharacters));
            return;
        }
        if (ts2::sim::lotNameTaken(*tool.hood, name, tool.id)) {
            refuse(data_.text(kNeighborhoodText, kNameTakenTitle), data_.text(kNeighborhoodText, kNameTakenText));
            return;
        }
    }
    const std::uint8_t type = placeLotDialog_.lotType();
    placeLotDialog_.close(screen_);
    tool.asking = false;
    savePlacedLot(name, type);
}

void Game::savePlacedLot(const std::string& name, std::uint8_t type) {
    auto& tool = placeLot_;
    if (options_.lock == nullptr) {
        ts2::diag::error("the lot could not be placed: the save folder is not held by this game");
        stopPlacingLot();
        return;
    }

    tool.placing = tool.id;
    // What the ground is repainted from, as for a moved lot.
    ts2::scene::PaintedTerrain built = groundToRepaint();
    tool.saved = std::async(std::launch::async, [built = std::move(built), light = hood_.times.now().terrain, night = hood_.times.atNight,
                                                 assets = assets_, imposterZOffset = hood_.stats.imposterZOffset, season = hood_.stats.season,
                                                 deepenSea = options_.smoothLotSkirts,
                                                 lock = options_.lock, hoodFolder = openFolder_, hoodFile = openPackage_,
                                                 lotFile = lotFileOf(openFolder_, tool.id), redrawn = redrawnImposters(openFolder_),
                                                 catalogRedrawn = redrawnImposters(options_.user / "LotCatalog"), data = moveLot_.data.get(), id = tool.id, spot = tool.spot,
                                                 size = tool.size, catalogLot = tool.catalogLot, household = tool.household,
                                                 objects = std::move(tool.householdObjects), name, type, hood = std::move(*tool.hood),
                                                 package = std::move(tool.package), install = install_, packTitles = firstLoadTexts().packTitles]() mutable {
        app::MoveLotTool::Placed out;
        try {
            const auto rules = catalogRules(data->catalog);
            const auto flora = hood.objects.flora;
            const auto decorations = hood.objects.decorations;
            // The lot's texture comes from the ground's paints under it before it is placed.
            std::string texture;
            if (data->paints) {
                const auto rect = size ? ts2::sim::emptyLotRect(*size, spot) : ts2::sim::lotRectAt(hood.lots.at(id), spot);
                const auto paints = ts2::scene::neighborhoodPaints(sceneTerrain(hood.terrain), sceneRoads(hood.objects), *data->paints);
                texture = ts2::scene::lotPaintUnder(paints, *data->paints, rect.x0, rect.y0, rect.x1, rect.y1);
            }
            std::vector<std::uint8_t> lotBytes;
            if (size) {
                if (!ts2::sim::placeEmptyLot(hood, id, *size, spot, name, type, rules, data->tunables.smoothing)) {
                    throw std::runtime_error("the spot has no road");
                }
                lotBytes = ts2::sim::emptyLotPackage();
            }
            std::vector<std::uint8_t> packs;
            if (!size) {
                packs = app::installedPacksRecordOf(install, packTitles);
                if (packs.empty()) {
                    throw std::runtime_error("the installed packs record can't be made");
                }
                hood.lots.at(id).own.name = name;
                ts2::sim::placeLot(hood, id, spot, rules);
                if (!household) {
                    lotBytes = ts2::dbpf::writeImage(ts2::sim::catalogLotPackage(ts2::dbpf::readImage(readWhole(catalogLot)), packs));
                }
            }
            hood.lots.at(id).texture = texture;
            ts2::sim::writeMoveHood(hood, package);
            if (const std::string problem = ts2::sim::writeNewLots(hood, package); !problem.empty()) {
                throw std::runtime_error(problem);
            }
            // A house with its household brings the household into the neighborhood, with new
            // character files, and its files leave the lot catalog, all in the same save.
            std::vector<std::pair<std::filesystem::path, std::vector<std::uint8_t>>> characters;
            std::vector<std::filesystem::path> catalogFiles;
            if (!size && household) {
                ts2::sim::LotHouseholdInput in;
                in.catalog = ts2::dbpf::readImage(readWhole(catalogLot));
                catalogFiles = catalogCharacterFiles(catalogLot);
                for (const auto& file : catalogFiles) {
                    in.characters.push_back(ts2::dbpf::readImage(readWhole(file)));
                }
                catalogFiles.push_back(catalogLot);
                in.lotId = id;
                in.hoodId = ts2::paths::utf8Text(hoodFolder.filename());
                std::error_code listed;
                for (std::filesystem::directory_iterator it(hoodFolder / "Characters", listed), end; !listed && it != end; it.increment(listed)) {
                    in.characterFiles.push_back(ts2::paths::utf8Text(it->path().filename()));
                }
                in.installedPacks = packs;
                in.objectExists = [&objects](std::uint32_t guid) { return objects.contains(guid); };
                ts2::sim::SimRandom random(std::random_device{}());
                ts2::sim::FirstLoadDraws draws;
                draws.guidCounts = app::guidCountDraws();
                draws.below = [&](std::uint32_t n) { return static_cast<std::uint32_t>((static_cast<std::uint64_t>(random()) * n) >> 32); };
                ts2::sim::LotHouseholdOutput made = ts2::sim::importLotHousehold(package, in, draws);
                lotBytes = ts2::dbpf::writeImage(made.lot);
                for (const auto& [fileName, image] : made.characters) {
                    characters.emplace_back(hoodFolder / "Characters" / (fileName + ".package"), ts2::dbpf::writeImage(image));
                }
            }
            ts2::content::SaveWriter writer(*lock);
            writer.add(lotFile, std::move(lotBytes), ts2::content::SaveTarget::Create);
            writer.add(hoodFile, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
            for (auto& [file, bytes] : characters) {
                writer.add(file, std::move(bytes), ts2::content::SaveTarget::Create);
            }
            for (const auto& file : catalogFiles) {
                writer.remove(file);
            }
            const bool outdated = !size && ts2::scene::imposterOutdated(catalogRedrawn, catalogLot);
            writer.commit();
            if (outdated) {
                ts2::scene::noteImposterOutdated(redrawn, lotFile);
            }
            // The placed lot is shown without building the neighborhood again.
            if (data->paints && built.columns > 0 && assets.valid()) {
                if (deepenSea) {
                    built.beachLots = app::beachLotsOf(hood);
                }
                out.beachLots = built.beachLots;
                out.ground = ts2::scene::repaintGround(built, sceneTerrain(hood.terrain), sceneRoads(hood.objects), *data->paints, light);
                out.night = night;
                plantChanges(flora, hood.objects.flora, out.plants);
                plantChanges(decorations, hood.objects.decorations, out.plants);
            }
            if (out.ground) {
                ts2::scene::PaintedTerrain ground;
                ground.columns = built.columns;
                ground.rows = built.rows;
                ground.heights = out.ground->heights;
                ground.normals = out.ground->normals;
                const auto description = ts2::nhood::parseLotDescription(ts2::nhood::writeLotDescriptionRecord(hood.lots.at(id)));
                ts2::scene::SceneBuilder builder(*assets.get());
                builder.setSeason(season);
                std::vector<std::string> warnings;
                auto& added = out.added.emplace();
                added.lot = ts2::scene::addPlacedLot(builder, added.parts, ground, lotFile, description, imposterZOffset, warnings);
                if (added.lot.imposter) {
                    added.lot.imposter->redraw = outdated;
                }
                added.scene = std::move(builder.scene());
                for (const auto& w : warnings) {
                    ts2::diag::warning(ts2::paths::utf8Text(lotFile.filename()) + ": " + w);
                }
            }
            hood.newLots.clear();
            std::error_code ec;
            const auto written = std::filesystem::last_write_time(hoodFile, ec);
            if (!ec) {
                out.read = app::MoveLotTool::ReadHood{hoodFile, written, std::move(package), std::move(hood)};
            }
        } catch (const std::exception& ex) {
            out.problem = ex.what();
        }
        return out;
    });
    tool.hood.reset();
    tool.package = {};
    // The tool ends once the lot is placed. The game ends it after an empty lot. Whether it ends
    // after a house is not known yet.
    hoodUi_.setTool(app::NeighborhoodUi::Tool::None);
    showHoodInstances();
}

void Game::endLotSaves() {
    endingLotSaves_ = true;
    if (moveLot_.saved.valid()) {
        moveLot_.saved.wait();
        finishLotPlacing();
    }
    if (moveLot_.writing.valid()) {
        moveLot_.writing.wait();
        finishLotPlacing();
    }
    if (placeLot_.saved.valid()) {
        placeLot_.saved.wait();
        finishNewLot();
    }
    endingLotSaves_ = false;
    hoodSavedInLot_ = false;
}

void Game::finishNewLot() {
    auto& tool = placeLot_;
    if (!tool.saved.valid() || tool.saved.wait_for(std::chrono::seconds(0)) != std::future_status::ready || hoodSceneInUse()) {
        return;
    }
    auto placed = tool.saved.get();
    const std::int32_t lot = std::exchange(tool.placing, 0);
    if (!placed.problem.empty()) {
        ts2::diag::error("the lot could not be placed: " + placed.problem);
        showNewLotImposter(false);
        return;
    }
    tool.imposterShown = false;
    ts2::diag::info(std::format("placed new lot {}", lot));
    nextLotId_ = tool.nextId;
    moveLot_.movable.clear();
    if (!showNewLot(placed)) {
        ts2::diag::info("the neighborhood is built again to show the new lot");
        refreshNeighborhood();
    }
    moveLot_.read = std::move(placed.read);
}

bool Game::showNewLot(app::MoveLotTool::Placed& placed) {
    auto& scene = hood_.scene;
    if (!placed.added || !scene.terrain || !assets_.valid() || !showPlacedGround(placed)) {
        return false;
    }
    auto& added = *placed.added;
    // The carried house's imposter gives way to the lot's own.
    ts2::scene::replaceImposter(*scene.terrain, added.lot.footprint.id, std::move(added.parts));
    renderer_.addImposters(scene);
    placeLot_.imposterShown = false;
    auto footprint = added.lot.footprint;
    const auto first = static_cast<int>(scene.instances.size());
    for (int* instance : {&footprint.highlight, &footprint.placeholder}) {
        if (*instance >= 0) {
            *instance += first;
        }
    }
    app::appendScene(scene, std::move(added.scene), ts2::scene::Transform{});
    // Its plumbob, as every lot with an imposter has.
    if (hood_.effects) {
        ts2::scene::SceneBuilder builder(*assets_.get());
        ts2::scene::NeighborhoodPlumbobs plumbobs;
        app::addLotPlumbobs(builder, *hood_.effects, footprint, plumbobs);
        const std::size_t at = scene.instances.size();
        app::appendScene(scene, std::move(builder.scene()), ts2::scene::Transform{});
        hood_.plumbobs.append(std::move(plumbobs), at);
    }
    renderer_.addMaterials(scene);
    renderer_.addMeshes(scene);
    for (auto i = static_cast<std::size_t>(first); i < scene.instances.size(); ++i) {
        renderer_.setInstance(scene, i);
    }
    ++hood_.stats.lots;
    if (added.lot.imposter) {
        hood_.stats.imposters += footprint.hasImposter ? 1 : 0;
        hood_.stats.imposterLots.push_back(std::move(*added.lot.imposter));
    }
    hood_.stats.lotFootprints.push_back(std::move(footprint));
    // The households and lot cards are read again, which also shows the new lot's plumbob.
    hoodSavedInLot_ = true;
    startImposterBaker(hoodHighImposters());
    showHoodInstances();
    return true;
}

bool Game::buildNeverEnteredLot(std::uint32_t id, const std::filesystem::path& file) {
    unsavedNewLot_.reset();
    builtNewLot_ = false;
    std::vector<std::uint8_t> before = readWhole(file);
    if (before.empty() || options_.lock == nullptr) {
        return true;
    }
    try {
        if (!ts2::sim::neverEntered(ts2::dbpf::readImage(before))) {
            return true;
        }
        std::string why;
        const ts2::dbpf::PackageImage hoodPackage = ts2::dbpf::readImage(readWhole(openPackage_));
        const auto hood = ts2::sim::readMoveHood(hoodPackage, why);
        const auto lot = static_cast<std::int32_t>(id);
        if (!hood || !hood->lots.contains(lot)) {
            throw std::runtime_error("the neighborhood can't be read" + (why.empty() ? std::string() : ": " + why));
        }
        const std::string name = ts2::sim::lotTemplateName(hood->lots.at(lot).own);
        const auto templateFile = ts2::sim::findLotTemplate(lotUi_.products(), name);
        if (!templateFile) {
            throw std::runtime_error("no pack has the template " + name);
        }
        // Where the game takes the European crosswalks from is not known yet, so they are never used.
        const auto built = ts2::sim::firstEntryPackage(ts2::dbpf::readImage(readWhole(*templateFile)), lot, *hood, false,
                                                         ts2::sim::firstQuadrantSeason(hoodPackage), why);
        if (!built) {
            throw std::runtime_error(why);
        }
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(file, ts2::dbpf::writeImage(*built), ts2::content::SaveTarget::Replace);
        writer.commit();
        unsavedNewLot_ = std::move(before);
        builtNewLot_ = true;
        ts2::diag::info(std::format("built lot {} from {}", id, name));
        return true;
    } catch (const std::exception& ex) {
        ts2::diag::error(std::format("lot {} could not be built from its lot template: {}", id, ex.what()));
        app::showMessage(app::MessageKind::Warning,
                         std::format("This lot can't be entered yet. It has never been entered, and its ground can't be made: {}.\n\n"
                                     "If The Sims 2 is open with this save folder, close it and try again.",
                                     ex.what()),
                         pf::mouseFocus());
        return false;
    }
}

void Game::reshapeMovedBeach(std::uint32_t id, const std::filesystem::path& file) {
    if (options_.lock == nullptr) {
        return;
    }
    try {
        const auto lot = static_cast<std::int32_t>(id);
        ts2::dbpf::Package descriptions{openPackage_};
        const auto entry = std::find_if(descriptions.entries().begin(), descriptions.entries().end(), [&](const auto& e) {
            return e.key.type == ts2::nhood::kLotDescriptionType && e.key.instance == id;
        });
        if (entry == descriptions.entries().end() || !ts2::sim::beachMoved(ts2::nhood::parseLotDescription(descriptions.read(*entry)).flags)) {
            return;
        }
        std::vector<std::uint8_t> before = readWhole(file);
        std::string why;
        const auto hood = ts2::sim::readMoveHood(ts2::dbpf::readImage(readWhole(openPackage_)), why);
        if (!hood) {
            throw std::runtime_error(why);
        }
        ts2::content::Lot content = ts2::content::loadLot(file);
        ts2::dbpf::PackageImage package = ts2::dbpf::readImage(before);
        if (!ts2::sim::reshapeMovedBeach(content, *hood, lot) || ts2::content::putBuildRecords(package, content) == 0) {
            throw std::runtime_error("its ground can't be changed");
        }
        ts2::sim::clearBeachMoved(package);
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(file, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
        writer.commit();
        unsavedNewLot_ = std::move(before);
        ts2::diag::info(std::format("made the beach of lot {} again where it stands now", id));
    } catch (const std::exception& ex) {
        ts2::diag::warning(std::format("the beach of lot {}, which was moved, stays as it was: {}", id, ex.what()));
    }
}

void Game::restoreUnsavedNewLot() {
    if (!unsavedNewLot_ || options_.lock == nullptr) {
        return;
    }
    waitForHoodCamera();
    try {
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(lotFile_, std::move(*unsavedNewLot_), ts2::content::SaveTarget::Replace);
        writer.commit();
    } catch (const std::exception& ex) {
        ts2::diag::error(std::string("a lot left unsaved could not be put back as it was: ") + ex.what());
    }
    unsavedNewLot_.reset();
}

} // namespace app
