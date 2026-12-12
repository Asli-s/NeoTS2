// What the lot card's buttons do to its lot: Rename Lot and Package Lot.
#include "game.hpp"

#include "content/downloads.hpp"
#include "content/neighborhood.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/image.hpp"
#include "formats/png_encode.hpp"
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

constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A, kUiText = 0x7FA7DC7C;  // leakcheck: ok
constexpr std::uint32_t kNameTakenText = 0x00820008, kNameTakenTitle = 0x00820009;  // string ids, leakcheck: ok
constexpr std::uint32_t kOkText = 0x008E0001, kOkButton = 2;                        // a string id, leakcheck: ok
// Neighborhood text 0x86: "...packaged into the file %s located in the %s directory." with the file's
// name, then its folder.
constexpr std::uint32_t kPackagedText = 0x0086003A, kNotPackagedText = 0x0086003B, kPackagedTitle = 0x00860039;  // leakcheck: ok

// CON, NUL, COM1 and so on, whatever follows the first dot.
bool deviceName(std::string_view name) {
    std::string base(name.substr(0, name.find('.')));
    while (!base.empty() && base.back() == ' ') {
        base.pop_back();
    }
    std::transform(base.begin(), base.end(), base.begin(), [](unsigned char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c); });
    const bool numbered = base.size() == 4 && (base.starts_with("com") || base.starts_with("lpt")) && base[3] >= '0' && base[3] <= '9';
    return numbered || base == "con" || base == "prn" || base == "aux" || base == "nul";
}

// The file a lot is packed to: its name, then name_1, name_2 and so on when a file there has it.
// Characters Windows takes in no file name become "_", and a device name gets one in front. An empty
// name or one that isn't UTF-8 becomes "Lot".
std::filesystem::path packTarget(const std::filesystem::path& folder, std::string name) {
    for (char& c : name) {
        if (static_cast<unsigned char>(c) < 0x20 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos) {
            c = '_';
        }
    }
    if (deviceName(name)) {
        name.insert(0, "_");
    }
    const std::filesystem::path stem = folder / (name.empty() ? std::filesystem::path("Lot") : ts2::paths::pathFromUtf8(name).value_or("Lot"));
    auto target = std::filesystem::path(stem) += ".Sims2Pack";
    for (int n = 1; std::filesystem::exists(ts2::files::longPath(target)); ++n) {
        target = std::filesystem::path(stem) += std::format("_{}.Sims2Pack", n);
    }
    return target;
}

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
    packaging_ = std::async(std::launch::async, [lotFile, package = std::move(package), hood = std::move(*hood), id = static_cast<std::int32_t>(packagingLot_),
                                                 family, hoodFolder = openFolder_, install = install_, stop = packagingStop_.flag,
                                                 folder = options_.user / "PackagedLots", language = ts2::str::textLanguage()]() -> PackagedLot {
        try {
            ts2::content::ResourceIndex downloads;
            ts2::content::addDownloads(downloads);
            std::optional<HouseholdParts> household;
            if (family != 0) {
                household.emplace(hoodFolder, install, family);
            }
            std::filesystem::create_directories(ts2::files::longPath(folder));
            const auto target = packTarget(folder, hood.lots.at(id).own.name);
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
        std::size_t from = 0;
        for (const auto& part : {done.file.filename(), done.file.parent_path()}) {
            if (const auto at = message.find("%s", from); at != std::string::npos) {
                const std::string text = ts2::paths::utf8Text(part);
                message.replace(at, 2, text);
                from = at + text.size();
            }
        }
    }
    hoodMessage_.open(screen_, uiWidth_, uiHeight_, data_.text(kNeighborhoodText, kPackagedTitle), message, {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
}

} // namespace app
