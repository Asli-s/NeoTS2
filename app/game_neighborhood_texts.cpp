#include "game.hpp"
#include "game_shared.hpp"

#include "content/neighborhood.hpp"
#include "content/save_writer.hpp"
#include "diag/log.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/str.hpp"
#include "sim/lot_place.hpp"

#include <algorithm>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace app {

namespace {

std::vector<std::uint8_t> readWhole(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

void Game::leaveTileName(std::size_t tile) {
    if (tile >= tileNames_.size() || !tileNames_[tile].focused()) {
        return;
    }
    auto& box = tileNames_[tile];
    const std::size_t index = static_cast<std::size_t>(page_) * kPerPage + tile;
    if (index >= hoods_.size()) {
        box.unfocus(screen_);
        return;
    }
    auto& hood = hoods_[index];
    if (!box.text().empty() && box.text() != hood.name) {
        hood.name = box.text();
        hood.textsChanged = true;
        showOpenName(index);
    }
    box.setText(screen_, hood.name);
}

void Game::leaveTileNames() {
    for (std::size_t tile = 0; tile < tileNames_.size(); ++tile) {
        leaveTileName(tile);
    }
}

void Game::showOpenName(std::size_t index) {
    if ((!inNeighborhood_ && !inLot_) || index != openHood_ || openPackage_ != ts2::content::neighborhoodPackage(openFolder_)) {
        return;
    }
    openName_ = hoods_[index].name;
    if (inLot_) {
        lotUi_.setNeighborhood(openName_, openName_);
    } else {
        hoodUi_.setName(openName_);
    }
}

void Game::leavePreviewDescription() {
    // An untouched hint counts as the description, as in the game.
    if (chosen_ < hoods_.size() && !description_.text().empty() && description_.text() != hoods_[chosen_].description) {
        hoods_[chosen_].description = description_.text();
        hoods_[chosen_].textsChanged = true;
    }
    description_.unfocus(screen_);
}

void Game::saveNeighborhoodTexts() {
    leaveTileNames();
    if (std::ranges::none_of(hoods_, &ts2::content::NeighborhoodEntry::textsChanged)) {
        return;
    }
    // These read or write the same packages.
    waitForHoodCamera();
    if (building_.valid()) {
        building_.wait();
    }
    if (moveLot_.saved.valid()) {
        moveLot_.saved.wait();
    }
    if (moveLot_.writing.valid()) {
        moveLot_.writing.wait();
    }
    if (placeLot_.saved.valid()) {
        placeLot_.saved.wait();
    }
    for (auto& hood : hoods_) {
        if (!hood.textsChanged) {
            continue;
        }
        const std::string folder = ts2::diag::utf8(hood.folder.filename());
        try {
            if (options_.lock == nullptr) {
                throw std::runtime_error("the save folder is not held by this game");
            }
            const auto file = ts2::content::neighborhoodPackage(hood.folder);
            ts2::dbpf::PackageImage package = ts2::dbpf::readImage(readWhole(file));
            if (!ts2::sim::setNeighborhoodTexts(package, {hood.name, hood.description}, ts2::str::textLanguage())) {
                throw std::runtime_error("its texts can't be written");
            }
            ts2::content::SaveWriter writer(*options_.lock);
            writer.add(file, ts2::dbpf::writeImage(package), ts2::content::SaveTarget::Replace);
            writer.commit();
            hood.textsChanged = false;
            ts2::diag::info("saved the name and description of neighborhood " + folder);
        } catch (const std::exception& ex) {
            ts2::diag::error("the name and description of neighborhood " + folder + " could not be saved: " + ex.what());
        }
    }
}

} // namespace app
