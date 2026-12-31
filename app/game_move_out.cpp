// The family bin's Move Family: a household leaves its home for the bin.
#include "game.hpp"
#include "game_shared.hpp"

#include "content/install.hpp"
#include "content/neighborhood.hpp"
#include "content/save_writer.hpp"
#include "content/ui_text.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "scene/neighborhood_scene.hpp"
#include "sim/move_in_rules.hpp"
#include "sim/move_out.hpp"

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
constexpr int kOkButton = 2;

std::filesystem::path lotFile(const std::filesystem::path& folder, std::uint32_t lot) {
    std::filesystem::path name = folder.filename();
    name += "_Lot" + std::to_string(lot) + ".package";
    return folder / "Lots" / name;
}

// Whether a lot came with its household and was never played, which its package marks.
bool neverPlayed(const std::filesystem::path& lot) {
    constexpr std::uint32_t kImportedMark = 0x45585069;
    ts2::dbpf::Package package{lot};
    return std::ranges::any_of(package.entries(), [](const auto& e) { return e.key.type == kImportedMark; });
}

} // namespace

void Game::moveFamilyClicked(std::uint32_t lot) {
    if (const auto resident = hoodUi_.resident(lot)) {
        askToMoveOut(*resident);
        return;
    }
    const auto* card = hoodUi_.card(lot);
    if (card != nullptr && std::ranges::any_of(card->households, [](const auto& household) { return household.has_value(); })) {
        if (const auto ui = lotCentreOnUi(lot)) {
            hoodUi_.showTenants(lot, (*ui)[0], (*ui)[1]);
        }
    }
}

void Game::moveTenantClicked() {
    const auto tenant = hoodUi_.chosenTenant();
    hoodUi_.hideCard();
    if (tenant) {
        askToMoveOut(*tenant);
    }
}

void Game::askToMoveOut(const NeighborhoodUi::Resident& resident) {
    // String ids, leakcheck: ok
    constexpr std::uint32_t kPlayFirst = 0x00820010, kPlayFirstStudents = 0x00C90011, kVisiting = 0x00D20012, kVisitingElsewhere = 0x00D2001E;  // leakcheck: ok
    constexpr std::uint32_t kAsk = 0x00830013, kAskStudents = 0x00C90004, kAskGreekHouse = 0x00C9001E;  // leakcheck: ok
    constexpr std::uint32_t kStudentsIcon = 0xCCC30325, kPetsIcon = 0xCCC30310, kFamilyIcon = 0xCCC30311, kPetsPack = 1u << 6;
    const bool college = hoodUi_.collegeOpen();
    const bool pets = (ts2::content::installedPacksMask(lotUi_.products()) & kPetsPack) != 0;
    const auto picture = data_.image(kImages, college ? kStudentsIcon : pets ? kPetsIcon : kFamilyIcon);
    const auto text = [&](std::uint32_t id) { return data_.text(kNeighborhoodText, id); };
    endCameraDrag();
    std::string refusal, title;
    try {
        if (neverPlayed(lotFile(openFolder_, resident.home))) {
            refusal = text(college ? kPlayFirstStudents : kPlayFirst);
        }
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("a lot's package can't be read: ") + ex.what());
        return;
    }
    if (refusal.empty() && resident.visiting) {
        title = gameName();
        refusal = resident.visiting->empty() ? ts2::content::formatted(text(kVisitingElsewhere), {resident.name}) : ts2::content::formatted(text(kVisiting), {resident.name, *resident.visiting});
    }
    if (!refusal.empty()) {
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, title, refusal, {{kOkButton, data_.text(kUiText, kOkText)}},
                          picture && title.empty() ? &*picture : nullptr);
        return;
    }
    movingOut_ = resident;
    const std::string question = resident.lotType == ts2::sim::lot_type::kGreekHouse ? text(kAskGreekHouse) : ts2::content::formatted(text(college ? kAskStudents : kAsk), {resident.name});
    moveOutAsk_.open(screen_, uiWidth_, uiHeight_, {}, question, {{kYesButton, data_.text(kUiText, kYesText)}, {kNoButton, data_.text(kUiText, kNoText)}},
                     picture ? &*picture : nullptr);
}

void Game::answerMoveOut(bool yes) {
    moveOutAsk_.close(screen_);
    if (!yes) {
        movingOut_.reset();
        return;
    }
    // The button lets go once a household moves. Whether the original's tool goes on is not known yet.
    hoodUi_.setTool(NeighborhoodUi::Tool::None);
    movingOutPopup_.open(screen_, uiWidth_, uiHeight_);
    moveOutFrames_ = 2;
}

void Game::runShownMoveOut() {
    if (moveOutFrames_ == 0 || --moveOutFrames_ > 0) {
        return;
    }
    if (const auto resident = std::exchange(movingOut_, std::nullopt)) {
        if (const std::string problem = moveOut(*resident); !problem.empty()) {
            ts2::diag::error("the household could not be moved out: " + problem);
            movingOutPopup_.close(screen_);
            showHoodMessage("The household could not be moved out: " + problem);
            return;
        }
    }
    hoodUi_.hideCard();
    refreshNeighborhood();
    if (!hoodRefreshing_.valid()) {
        movingOutPopup_.close(screen_);
    }
}

// Writes every file or none. Returns what went wrong, empty when the household moved.
std::string Game::moveOut(const NeighborhoodUi::Resident& resident) {
    try {
        if (options_.lock == nullptr) {
            return "the save folder is not held by this game";
        }
        saveDecorations();
        const ts2::sim::MoveOut out{resident.family, static_cast<std::int32_t>(resident.home), resident.lotType,
                                    static_cast<std::int32_t>(std::clamp<std::int64_t>(resident.worth, 0, INT32_MAX)), static_cast<std::int32_t>(resident.building)};
        const auto mainFile = ts2::content::neighborhoodPackage(openFolder_);
        ts2::dbpf::PackageImage main = readPackage(mainFile);
        // The lot can stand in a sub-neighborhood, whose package places it.
        std::optional<ts2::dbpf::PackageImage> sub;
        if (openPackage_ != mainFile) {
            sub = readPackage(openPackage_);
        }
        if (std::string why = ts2::sim::moveHouseholdOut(main, sub ? *sub : main, out); !why.empty()) {
            return why;
        }
        const bool emptied = ts2::sim::emptyHome(main, out) || (sub && ts2::sim::emptyHome(*sub, out));
        if (!emptied) {
            return "the neighborhood does not place its home";
        }
        const int dismissed = ts2::sim::dismissEmployees(main, sub ? *sub : main, out.home);
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(mainFile, ts2::dbpf::writeImage(main), ts2::content::SaveTarget::Replace);
        if (sub) {
            writer.add(openPackage_, ts2::dbpf::writeImage(*sub), ts2::content::SaveTarget::Replace);
        }
        writer.commit();
        ts2::diag::info(std::format("household {} moved out of lot {}, {} Sims lost their job there", resident.family, resident.home, dismissed));
        return {};
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

// Lots without a household to move show the refusing highlight.
void Game::showRefusedLot(std::uint32_t lot) {
    auto& refused = refusedLot_;
    if (lot == refused.lot && (lot == 0 || hoodOverlayMade(refused.overlay))) {
        return;
    }
    refused.lot = lot;
    ts2::scene::Mesh mesh;
    auto& scene = hood_.scene;
    const auto where = std::ranges::find(hood_.stats.lotFootprints, lot, &ts2::scene::LotFootprint::id);
    if (lot != 0 && where != hood_.stats.lotFootprints.end() && scene.terrain && assets_.valid()) {
        constexpr const char* kTexture = "lotselection-bad";
        const auto made = [&](int material) {
            return material >= 0 && static_cast<std::size_t>(material) < scene.materials.size() &&
                   scene.materials[static_cast<std::size_t>(material)].name == kTexture;
        };
        if (!made(refused.material)) {
            auto image = assets_.get()->texture(kTexture);
            if (!image) {
                ts2::diag::warnOnce(std::string("lot highlight texture missing: ") + kTexture);
                return;
            }
            ts2::scene::Material highlight;
            highlight.name = kTexture;
            highlight.color = {1, 1, 1, 0.40f};
            highlight.unlit = true;
            highlight.image = static_cast<int>(scene.images.size());
            highlight.alpha = ts2::scene::AlphaMode::Blend;
            highlight.overSurface = true;  // it lies on the ground of a lot without an imposter
            scene.images.push_back(std::move(*image));
            refused.material = static_cast<int>(scene.materials.size());
            scene.materials.push_back(std::move(highlight));
        }
        if (auto p = ts2::scene::friendLotHighlight(*scene.terrain, *where, refused.material)) {
            mesh.primitives.push_back(std::move(*p));
        }
    }
    showHoodOverlay(refused.overlay, std::move(mesh));
}

void Game::showMoveFamily(bool overPanels, std::uint32_t lot) {
    hoodCursor_ = overPanels ? app::Cursors::kArrow : hoodUi_.collegeOpen() ? app::Cursors::kMoveStudents : app::Cursors::kMoveFamily;
    if (!dragFrom_ && !turnFrom_) {
        cursors_.show(hoodCursor_);
    }
    const auto* card = hoodUi_.card(lot);
    const bool movable = card != nullptr && (!card->households.empty() || (card->family != 0 && !card->visiting));
    highlightLot(movable ? lot : 0);
    showRefusedLot(movable ? 0 : lot);
    hoodUi_.showTag(0, 0, 0);
}

} // namespace app
