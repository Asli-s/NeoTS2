// The lots bin's Move House: a house leaves the neighborhood for the bin, with the household living
// there.
#include "game.hpp"
#include "first_load.hpp"
#include "game_shared.hpp"

#include "content/lot.hpp"
#include "content/neighborhood.hpp"
#include "content/save_writer.hpp"
#include "content/ui_text.hpp"
#include "diag/log.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/image.hpp"
#include "formats/png_encode.hpp"
#include "formats/qfs.hpp"
#include "formats/str.hpp"
#include "paths/names.hpp"
#include "sim/hood_first_load.hpp"
#include "sim/house_move.hpp"
#include "sim/lot_bulldoze.hpp"
#include "sim/move_in_rules.hpp"

#include <algorithm>
#include <atomic>
#include <format>
#include <map>
#include <set>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
constexpr int kOkButton = 2;

// Whether a lot has nothing to move: it was never opened since it was placed, so its package is empty.
// The original refuses empty lots. Not known yet: whether it also refuses one opened and left bare.
bool emptyLot(const std::filesystem::path& file) {
    try {
        return readPackage(file).resources.empty();
    } catch (const std::exception&) {
        return true;
    }
}

} // namespace

std::filesystem::path Game::lotPackage(std::uint32_t lot) const {
    return openFolder_ / "Lots" / (openFolder_.filename().u8string() + u8"_Lot" + std::filesystem::path(std::to_string(lot)).u8string() + u8".package");
}

// Why a lot can't go to the bin, empty when it can.
std::string Game::moveHouseRefusal(std::uint32_t lot) const {
    // String ids, leakcheck: ok
    constexpr std::uint32_t kEmpty = 0x0083001A, kVisited = 0x00D20003, kVisitingLot = 0x00D20004, kVisitingElsewhere = 0x00D2001E;  // leakcheck: ok
    const auto text = [&](std::uint32_t id) { return data_.text(kNeighborhoodText, id); };
    if (emptyLot(lotPackage(lot))) {
        return text(kEmpty);
    }
    const auto* card = hoodUi_.card(lot);
    if (card == nullptr) {
        return {};
    }
    if (card->visited) {
        return text(kVisited);
    }
    if (card->family != 0 && card->visiting) {
        return card->visiting->empty() ? ts2::content::formatted(text(kVisitingElsewhere), {card->name}) : ts2::content::formatted(text(kVisitingLot), {card->name, *card->visiting});
    }
    return {};
}

void Game::moveHouseClicked(std::uint32_t lot) {
    if (std::ranges::find(hood_.stats.lotFootprints, lot, &ts2::scene::LotFootprint::id) == hood_.stats.lotFootprints.end()) {
        return;
    }
    // String ids, leakcheck: ok
    constexpr std::uint32_t kAsk = 0x0083001C, kAskHousehold = 0x0083001F, kAskStudents = 0x00C90005, kTenants = 0x00D2001F, kIcon = 0xCCC30300;  // leakcheck: ok
    endCameraDrag();
    const auto picture = data_.image(kImages, kIcon);
    const auto* card = hoodUi_.card(lot);
    std::string refusal = moveHouseRefusal(lot);
    // A building with tenants is highlighted as one that can move, but refused.
    if (refusal.empty() && card != nullptr && std::ranges::any_of(card->households, [](const auto& household) { return household.has_value(); })) {
        refusal = data_.text(kNeighborhoodText, kTenants);
    }
    if (!refusal.empty()) {
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, refusal, {{kOkButton, data_.text(kUiText, kOkText)}}, picture ? &*picture : nullptr);
        return;
    }
    std::string question = ts2::content::formatted(data_.text(kNeighborhoodText, kAsk), {card != nullptr ? card->address : std::string{}});
    if (card != nullptr && card->family != 0) {
        question += ts2::content::formatted(data_.text(kNeighborhoodText, hoodUi_.collegeOpen() ? kAskStudents : kAskHousehold), {card->name});
    }
    houseMoving_ = lot;
    moveHouseAsk_.open(screen_, uiWidth_, uiHeight_, {}, question, {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}},
                       picture ? &*picture : nullptr);
}

void Game::answerMoveHouse(bool yes) {
    moveHouseAsk_.close(screen_);
    if (!yes) {
        houseMoving_ = 0;
        return;
    }
    movingHousePopup_.open(screen_, uiWidth_, uiHeight_);
    moveHouseFrames_ = 2;
}

void Game::runShownMoveHouse() {
    if (moveHouseFrames_ == 0 || --moveHouseFrames_ > 0) {
        return;
    }
    const std::uint32_t lot = std::exchange(houseMoving_, 0);
    if (const std::string problem = moveHouse(lot); !problem.empty()) {
        ts2::diag::error("the house could not be moved to the bin: " + problem);
        movingHousePopup_.close(screen_);
        showHoodMessage("The house could not be moved to the bin: " + problem);
        return;
    }
    hoodUi_.hideCard();
    // The house goes at once, the box only once the neighborhood is read again.
    bulldozedLot_ = lot;
    renderer_.setImpostersLeftOut({lot});
    showHoodInstances();
    refreshNeighborhood();
    if (!hoodRefreshing_.valid()) {
        movingHousePopup_.close(screen_);
    }
}

// Writes every file or none. Returns what went wrong, empty when the house moved.
std::string Game::moveHouse(std::uint32_t lot) {
    constexpr std::uint32_t kFamilyPictureType = 0x8C3CE95A;
    try {
        if (options_.lock == nullptr) {
            return "the save folder is not held by this game";
        }
        saveDecorations();
        const auto packs = installedPacksRecordOf(install_, firstLoadTexts().packTitles);
        if (packs.empty()) {
            return "the installed packs record can't be made";
        }
        const auto id = static_cast<std::int32_t>(lot);
        const auto mainFile = ts2::content::neighborhoodPackage(openFolder_);
        const auto pictureFile = openFolder_ / "Thumbnails" / (openFolder_.filename().u8string() + u8"_FamilyThumbnails.package");
        const auto characters = ts2::content::characterFiles(openFolder_);

        // Every package of this neighborhood, as the household may own lots in any. Those changed are written.
        std::map<std::filesystem::path, ts2::dbpf::PackageImage> hoods;
        std::set<std::filesystem::path> changed{openPackage_};
        for (const auto& named : {mainFile, openPackage_}) {
            if (!hoods.contains(named)) {
                hoods.emplace(named, readPackage(named));
            }
        }
        for (const auto& file : ts2::sim::neighborhoodPackages(openFolder_)) {
            if (file.filename() != mainFile.filename() && file.filename() != openPackage_.filename()) {
                hoods.emplace(file, readPackage(file));
            }
        }
        ts2::dbpf::PackageImage& main = hoods.at(mainFile);
        ts2::dbpf::PackageImage& hood = hoods.at(openPackage_);

        std::string why;
        const auto read = ts2::sim::readMoveHood(hood, why);
        if (!read || !read->lots.contains(id)) {
            return why.empty() ? "the neighborhood does not place it" : why;
        }
        const auto household = ts2::sim::householdOn(main, id);
        std::vector<std::uint8_t> picture;
        std::optional<ts2::dbpf::PackageImage> pictures;
        if (household && std::filesystem::exists(pictureFile)) {
            const ts2::dbpf::ResourceKey* key = nullptr;
            pictures = readPackage(pictureFile);
            for (const auto& r : pictures->resources) {
                if (r.key.type == kFamilyPictureType && r.key.instance == static_cast<std::uint16_t>(household->first)) {
                    key = &r.key;
                    if (const auto decoded = ts2::image::decode(r.compressed ? ts2::qfs::decompress(r.bytes) : r.bytes)) {
                        picture = ts2::image::encodePng(*decoded);
                    }
                }
            }
            if (key == nullptr) {
                pictures.reset();
            } else {
                ts2::dbpf::removeResources(*pictures, [gone = *key](const ts2::dbpf::ResourceKey& k) { return k == gone; });
            }
        }
        const ts2::sim::HouseholdFiles files{&main, characters, picture};
        const auto file = lotPackage(lot);
        const std::atomic<bool> stop{false};
        std::optional<ts2::content::Lot> saved;
        try {
            saved = ts2::content::loadLot(file);
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::format("lot {} could not be read for graves: {}", lot, ex.what()));
        }
        const auto packed = ts2::sim::packHouse(readPackage(file), *read, hood, id, ts2::str::textLanguage(), packs, household ? &files : nullptr, stop);

        // The owner of a community lot is paid for it, and of a house in a vacation place.
        const auto& description = read->lots.at(id);
        constexpr std::uint8_t kResidential = 0;
        const auto identity = ts2::content::neighborhoodIdentity(openPackage_);
        const bool paid = description.own.type == ts2::sim::lot_type::kCommunity ||
                          (description.own.type == kResidential && identity && isVacationType(static_cast<std::int32_t>(identity->type)));
        const auto* card = hoodUi_.card(lot);
        if (paid && description.owner != 0 && card != nullptr && card->value && ts2::sim::payLotOwner(main, description.owner, *card->value)) {
            changed.insert(mainFile);
        }
        const auto moved = ts2::sim::removeMovedHousehold(main, id, characters, packs);
        if (moved) {
            changed.insert(mainFile);
            for (auto& [path, image] : hoods) {
                if (ts2::sim::giveUpOwnedLots(image, moved->members)) {
                    changed.insert(path);
                }
            }
        }
        if (std::string problem = ts2::sim::removePlacedLot(hood, static_cast<std::int16_t>(id)); !problem.empty()) {
            return problem;
        }
        // The gravestones go to the bin with the house, but the dead Sims stay in the neighborhood, so
        // their graves get another lot as when a lot is bulldozed.
        const auto graves = ts2::sim::moveGraves(main, ts2::content::loadNeighborhood(mainFile), static_cast<std::int16_t>(id), saved ? &*saved : nullptr);
        if (!graves) {
            return "the neighborhood's list of graves could not be read";
        }
        if (*graves > 0) {
            changed.insert(mainFile);
        }

        const auto catalog = options_.user / "LotCatalog";
        std::filesystem::create_directories(catalog);
        std::vector<std::string> names;
        for (const auto& entry : std::filesystem::directory_iterator(catalog)) {
            names.push_back(ts2::paths::utf8Text(entry.path().filename()));
        }
        const std::uint32_t number = ts2::sim::newCatalogNumber(names);
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(catalog / ts2::sim::catalogHouseName(number), ts2::dbpf::writeImage(packed.lot), ts2::content::SaveTarget::Create);
        for (const auto& sim : packed.sims) {
            writer.add(catalog / ts2::sim::catalogSimName(number, sim.guid), ts2::dbpf::writeImage(sim.character), ts2::content::SaveTarget::Create);
        }
        for (const auto& path : changed) {
            writer.add(path, ts2::dbpf::writeImage(hoods.at(path)), ts2::content::SaveTarget::Replace);
        }
        if (moved) {
            for (const auto& [path, image] : moved->characters) {
                writer.add(path, ts2::dbpf::writeImage(image), ts2::content::SaveTarget::Replace);
            }
        }
        if (pictures) {
            writer.add(pictureFile, ts2::dbpf::writeImage(*pictures), ts2::content::SaveTarget::Replace);
        }
        writer.remove(file);
        const bool outdated = ts2::scene::imposterOutdated(redrawnImposters(openFolder_), file);
        writer.commit();
        if (outdated) {
            ts2::scene::noteImposterOutdated(redrawnImposters(catalog), catalog / ts2::sim::catalogHouseName(number));
        }
        if (moved) {
            forgetUnsavedFamilyPictures({moved->family});
        }
        ts2::diag::info(std::format("lot {} moved to the bin as {}, with {} Sims", lot, ts2::sim::catalogHouseName(number), packed.sims.size()));
        return {};
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

void Game::showMoveHouse(bool overPanels, std::uint32_t lot) {
    hoodCursor_ = overPanels ? app::Cursors::kArrow : app::Cursors::kMoveHouse;
    if (!dragFrom_ && !turnFrom_) {
        cursors_.show(hoodCursor_);
    }
    // Asked once per lot, as it reads the lot's package.
    if (lot != moveHouseOver_.lot) {
        moveHouseOver_ = {lot, lot != 0 && moveHouseRefusal(lot).empty()};
    }
    highlightLot(moveHouseOver_.movable ? lot : 0);
    showRefusedLot(moveHouseOver_.movable ? 0 : lot);
    hoodUi_.showTag(0, 0, 0);
}

} // namespace app
