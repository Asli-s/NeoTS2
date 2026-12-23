#include "game.hpp"
#include "game_shared.hpp"

#include "content/neighborhood.hpp"
#include "first_load.hpp"
#include "make_neighborhood.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <future>
#include <string>
#include <utility>
#include <vector>

namespace app {

namespace {

constexpr std::uint32_t kPngType = 0x856DDBAC, kGenericPicture = 0xCCC30155;
constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x8E << 16 | 1, kOkButton = 2;  // a string id, leakcheck: ok
// Why a city can't become a neighborhood.
constexpr std::uint32_t kUnreadableText = 0x83 << 16 | 0x23, kNotSmallText = 0x83 << 16 | 0x24;

} // namespace

void Game::openNewNeighborhood(std::uint32_t type) {
    if (hoodMaking_.valid()) {
        return;
    }
    for (auto& name : tileNames_) {
        name.unfocus(screen_);
    }
    newNeighborhood_.open(screen_, data_, uiWidth_, uiHeight_, options_.user / "SC4Terrains",
                          [taken = takenNeighborhoodNames(options_.user / "Neighborhoods")](const std::string& name) { return taken.contains(name); }, type);
}

void Game::newNeighborhoodAnswer(const NewNeighborhoodDialogs::Answer& answer) {
    using Kind = NewNeighborhoodDialogs::Answer::Kind;
    if (answer.kind == Kind::None) {
        return;
    }
    newNeighborhood_.close(screen_);
    if (answer.kind == Kind::Closed) {
        return;
    }
    const auto result = checkCityFile(answer.city);
    if (result != MadeNeighborhood::Result::Made) {
        refuseCity(result == MadeNeighborhood::Result::NotSmall);
        return;
    }
    const NeighborhoodOrder order{answer.city, answer.picture, answer.name, answer.description, answer.ground};
    if (answer.type != 1) {
        customOrder_ = order;
        makingType_ = answer.type;
        closeCollegeChooser();
        askForColleges({std::string{}});
        return;
    }
    // Over a lot the chooser stays until the neighborhood is made, as leaving the lot asks about saving.
    if (!inLot_) {
        showCollegeLoading(order.name);
    }
    hoodMaking_ = std::async(std::launch::async, [assets = assets_, install = install_, lock = options_.lock, order, titles = firstLoadTexts().packTitles,
                                                  picture = data_.bytes(kPngType, kImages, kGenericPicture), seed = options_.seed] {
        return makeNeighborhood(install, order, lock, *assets.get(), titles, picture, seed.value_or(0));
    });
}

void Game::refuseCity(bool notSmall) {
    hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, data_.text(kNeighborhoodText, notSmall ? kNotSmallText : kUnreadableText),
                      {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
}

void Game::finishNewNeighborhood() {
    if (!hoodMaking_.valid()) {
        return;
    }
    if (hoodMaking_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        if (loadingScreen_.isOpen()) {
            loadingScreen_.tick(screen_, ts2::platform::ticksNs());
        }
        return;
    }
    const MadeNeighborhood made = hoodMaking_.get();
    if (made.result != MadeNeighborhood::Result::Made) {
        if (!inLot_) {
            loadingScreen_.close(screen_);
        }
        // Any other failure is in the log.
        if (made.result != MadeNeighborhood::Result::Failed) {
            refuseCity(made.result == MadeNeighborhood::Result::NotSmall);
        }
        return;
    }
    const std::size_t index = addNeighborhoodTile(made.folder);
    if (inLot_) {
        if (chooserOpen()) {
            closeChooser();
        }
        askToLeave(index);
        return;
    }
    chosen_ = index;
    openNeighborhood();
}

std::size_t Game::addNeighborhoodTile(const std::filesystem::path& folder) {
    const auto listed = ts2::content::listNeighborhoods(options_.user / "Neighborhoods");
    const auto at = std::ranges::find(listed, folder.filename(), [](const auto& hood) { return hood.folder.filename(); });
    const std::size_t index = std::min(static_cast<std::size_t>(at - listed.begin()), hoods_.size());
    hoods_.insert(hoods_.begin() + static_cast<std::ptrdiff_t>(index), at != listed.end() ? *at : ts2::content::neighborhoodEntry(folder));
    if (openHood_ >= index) {
        ++openHood_;
    }
    if (!videos_.empty()) {
        std::promise<std::vector<std::uint8_t>> none;
        none.set_value({});
        videos_.insert(videos_.begin() + static_cast<std::ptrdiff_t>(index), none.get_future().share());
    }
    countPages();
    if (!videosComing_ && !videos_.empty()) {
        showPage();
    }
    return index;
}

} // namespace app
