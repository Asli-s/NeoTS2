// What the lot card's buttons do to its lot: Rename Lot and Package Lot.
#include "game.hpp"
#include "game_shared.hpp"

#include "content/downloads.hpp"
#include "content/neighborhood.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/image.hpp"
#include "formats/png_encode.hpp"
#include "formats/sims2pack.hpp"
#include "diag/log.hpp"
#include "formats/long_path.hpp"
#include "formats/str.hpp"
#include "paths/names.hpp"
#include "scene/assets.hpp"
#include "sim/lot_pack.hpp"
#include "sim/lot_place.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <vector>

namespace app {

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C;
constexpr std::uint32_t kNameTakenText = 0x00820008, kNameTakenTitle = 0x00820009;  // string ids, leakcheck: ok
constexpr std::uint32_t kOkText = 0x008E0001, kOkButton = 2;                        // a string id, leakcheck: ok
// Neighborhood text 0x86: "...packaged into the file %s located in the %s directory." with the file's
// name, then its folder.
constexpr std::uint32_t kPackagedText = 0x0086003A, kNotPackagedText = 0x0086003B, kPackagedTitle = 0x00860039;  // leakcheck: ok

struct HouseholdParts {
    HouseholdParts(const std::filesystem::path& hoodFolder, const std::filesystem::path& install, std::uint32_t family)
        : mainHood(ts2::dbpf::readImage(readWhole(hoodFolder / (hoodFolder.filename().u8string() + u8"_Neighborhood.package")))), assets(install) {
        source.mainHood = &mainHood;
        source.assets = &assets;
        source.characterFiles = ts2::content::characterFiles(hoodFolder);
        source.picture = familyPicture(hoodFolder, family);
    }
    HouseholdParts(const HouseholdParts&) = delete;
    HouseholdParts& operator=(const HouseholdParts&) = delete;

    ts2::dbpf::PackageImage mainHood;
    ts2::scene::Assets assets;
    ts2::sim::HouseholdSource source;

private:
    static std::vector<std::uint8_t> readWhole(const std::filesystem::path& file) {
        std::ifstream in(ts2::files::longPath(file), std::ios::binary);
        if (!in) {
            throw std::runtime_error("the neighborhood can't be read");
        }
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    // The household's picture as a PNG, empty when there is none.
    static std::vector<std::uint8_t> familyPicture(const std::filesystem::path& hoodFolder, std::uint32_t family) {
        constexpr std::uint32_t kFamilyPictureType = 0x8C3CE95A;
        const auto file = hoodFolder / "Thumbnails" / (hoodFolder.filename().u8string() + u8"_FamilyThumbnails.package");
        try {
            ts2::dbpf::Package pictures(file);
            for (const auto& entry : pictures.entries()) {
                if (entry.key.type == kFamilyPictureType && entry.key.instance == family) {
                    if (const auto picture = ts2::image::decode(pictures.read(entry))) {
                        return ts2::image::encodePng(*picture);
                    }
                }
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("lot pack: the household's picture can't be read: ") + ex.what());
        }
        return {};
    }
};

} // namespace

void Game::startRenamingLot() {
    const auto* card = hoodUi_.card(hoodUi_.cardLot());
    if (card == nullptr || placeLotDialog_.isOpen() || hoodRefreshing_.valid() || lotBuilding_.valid() || loading(lotSimBuilding_)) {
        return;
    }
    if (!placeLotDialog_.open(screen_, uiWidth_, uiHeight_, app::PlaceLotDialog::Kind::Rename, card->address)) {
        ts2::diag::error("the lot naming dialog is missing");
        return;
    }
    renamingLot_ = hoodUi_.cardLot();
}

void Game::answerRenameLot(app::PlaceLotDialog::Answer answer) {
    // The neighborhood may still be saving an earlier change, which the next one is written over.
    if (answer == app::PlaceLotDialog::Answer::None ||
        (answer == app::PlaceLotDialog::Answer::Ok && (moveLot_.saved.valid() || moveLot_.writing.valid() || placeLot_.saved.valid()))) {
        return;
    }
    const std::uint32_t lot = renamingLot_;
    const auto* card = hoodUi_.card(lot);
    const std::string name = placeLotDialog_.name();
    const auto close = [this] {
        placeLotDialog_.close(screen_);
        renamingLot_ = 0;
    };
    if (answer == app::PlaceLotDialog::Answer::Cancel || card == nullptr || name == card->address) {
        close();
        return;
    }
    if (options_.lock == nullptr) {
        ts2::diag::error("the lot could not be renamed: the save folder is not held by this game");
        close();
        return;
    }
    saveDecorations();
    std::string why;
    std::optional<ts2::sim::MoveHood> hood;
    ts2::dbpf::PackageImage package;
    if (!readHoodOnce(moveLot_, openPackage_, package, hood, why) || !moveLot_.read) {
        ts2::diag::error("the lot could not be renamed: " + why);
        close();
        return;
    }
    // Another spelling of the lot's own name is taken too.
    if (ts2::sim::lotNameTaken(*hood, name)) {
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, data_.text(kNeighborhoodText, kNameTakenTitle), data_.text(kNeighborhoodText, kNameTakenText),
                          {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
        placeLotDialog_.refuseOk(screen_);
        return;
    }
    close();
    if (!ts2::sim::renameLot(moveLot_.read->hood, moveLot_.read->package, static_cast<std::int32_t>(lot), name, ts2::str::textLanguage())) {
        ts2::diag::error(std::format("lot {} could not be renamed: its records can't be written", lot));
        return;
    }
    // The game writes the name with the neighborhood's next save. Ours writes it at once.
    writeChangedHood();
    hoodUi_.setLotName(lot, name);
    ts2::diag::info(std::format("renamed lot {}", lot));
}

void Game::startPackagingLot() {
    const auto* card = hoodUi_.card(hoodUi_.cardLot());
    if (card == nullptr || packageLotDialog_.isOpen() || packaging_.valid() || hoodRefreshing_.valid() || lotBuilding_.valid() || loading(lotSimBuilding_)) {
        return;
    }
    // The game packs an apartment building only while no household lives in it.
    const bool tenants = std::any_of(card->households.begin(), card->households.end(), [](const auto& tenant) { return tenant.has_value(); });
    if (tenants) {
        ts2::diag::error("the lot can't be packaged: households live in the apartment building");
        hoodMessage_.open(screen_, uiWidth_, uiHeight_, data_.text(kNeighborhoodText, kPackagedTitle), data_.text(kNeighborhoodText, kNotPackagedText),
                          {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
        return;
    }
    if (!packageLotDialog_.open(screen_, uiWidth_, uiHeight_)) {
        ts2::diag::error("the lot packaging dialog is missing");
        return;
    }
    packagingLot_ = hoodUi_.cardLot();
}

void Game::answerPackageLot(app::PackageLotDialog::Answer answer) {
    if (answer == app::PackageLotDialog::Answer::None) {
        return;
    }
    packageLotDialog_.close(screen_);
    if (answer == app::PackageLotDialog::Answer::Cancel || packaging_.valid()) {
        return;
    }
    std::string why;
    std::optional<ts2::sim::MoveHood> hood;
    ts2::dbpf::PackageImage package;
    if (!readHoodOnce(moveLot_, openPackage_, package, hood, why)) {
        std::promise<PackagedLot> failed;
        failed.set_value({{}, why});
        packaging_ = failed.get_future();
        return;
    }
    const auto lotFile = openFolder_ / "Lots" /
                         (openFolder_.filename().u8string() + u8"_Lot" + std::filesystem::path(std::to_string(packagingLot_)).u8string() + u8".package");
    const auto* card = hoodUi_.card(packagingLot_);
    const std::uint32_t family = card != nullptr ? card->family : 0;
    std::vector<ts2::sim::OwnedLot> ownedLots;
    for (const auto& [id, lot] : hood->lots) {
        const auto* owned = lot.owner != 0 ? hoodUi_.card(static_cast<std::uint32_t>(id)) : nullptr;
        if (owned != nullptr && owned->ownedValue) {
            ownedLots.push_back({lot.owner, *owned->ownedValue});
        }
    }
    packaging_ = std::async(std::launch::async, [lotFile, package = std::move(package), hood = std::move(*hood), id = static_cast<std::int32_t>(packagingLot_),
                                                 family, ownedLots = std::move(ownedLots), hoodFolder = openFolder_, install = install_, stop = packagingStop_.flag,
                                                 folder = options_.user / "PackagedLots", language = ts2::str::textLanguage()]() -> PackagedLot {
        try {
            ts2::content::ResourceIndex downloads;
            ts2::content::addDownloads(downloads);
            std::optional<HouseholdParts> household;
            if (family != 0) {
                household.emplace(hoodFolder, install, family);
                household->source.ownedLots = ownedLots;
            }
            std::filesystem::create_directories(ts2::files::longPath(folder));
            const auto target = ts2::sims2pack::newFile(folder, hood.lots.at(id).own.name, "Lot");
            const std::size_t packages =
                ts2::sim::packageLot(lotFile, hood, package, id, language, downloads, household ? &household->source : nullptr, target, *stop);
            ts2::diag::info(std::format("packaged lot {} with {} packages of custom content", id, packages));
            return {target, {}};
        } catch (const std::exception& ex) {
            return {{}, ex.what()};
        }
    });
}

void Game::finishPackagingLot() {
    if (!packaging_.valid() || hoodMessage_.isOpen() || packaging_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    const PackagedLot done = packaging_.get();
    std::string message = data_.text(kNeighborhoodText, done.problem.empty() ? kPackagedText : kNotPackagedText);
    if (!done.problem.empty()) {
        ts2::diag::error("the lot could not be packaged: " + done.problem);
    } else {
        message = packagedMessage(std::move(message), done.file);
    }
    hoodMessage_.open(screen_, uiWidth_, uiHeight_, data_.text(kNeighborhoodText, kPackagedTitle), message, {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
}

} // namespace app
