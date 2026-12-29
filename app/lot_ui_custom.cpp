#include "lot_ui.hpp"

#include "content/downloads.hpp"
#include "content/lot.hpp"
#include "content/lot_content.hpp"
#include "content/recolour_package.hpp"
#include "sim/custom_use.hpp"

#include <algorithm>
#include <utility>

// Deleting custom content: the button of Buy and Build mode's catalogs and of the Design tool's strips.
namespace app {

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C, kTitle = 0x0016000F, kInUse = 0x00160010, kAskDelete = 0x00160011;  // string ids, leakcheck: ok
constexpr std::uint32_t kYesText = 0x008E0003, kNoText = 0x008E0004, kOkText = 0x008E0001;                        // string ids, leakcheck: ok
constexpr std::uint32_t kYes = 1, kNo = 2, kOk = 3;

std::filesystem::path customOf(const std::vector<ts2::content::CatalogFence>& list, std::uint32_t guid) {
    const auto it = std::ranges::find(list, guid, &ts2::content::CatalogFence::guid);
    return it != list.end() ? it->custom : std::filesystem::path{};
}

} // namespace

std::optional<LotUi::CustomClick> LotUi::takeCustomClick() {
    if (const auto item = buyPanel_.grid().takeDelete()) {
        return CustomClick{false, *item};
    }
    if (const auto item = buildPanel_.grid().takeDelete()) {
        return CustomClick{true, *item};
    }
    return std::nullopt;
}

std::filesystem::path LotUi::customFile(LotLife& life, bool building, std::uint32_t item) const {
    using Listing = BuildPanel::Listing;
    const Listing listing = building ? buildPanel_.listing() : Listing::Objects;
    if (listing == Listing::Greenhouse && isGreenhousePart(item)) {
        return customOf(greenhouseWalls_, item);
    }
    switch (listing) {
    case Listing::Objects:
    case Listing::Greenhouse:
        if (const auto* covering = building ? nullptr : collectionCovering(item)) {
            return covering->custom;
        }
        return scriptedItems_.contains(item) ? std::filesystem::path{} : life.simulation().code().customPackage(item).value_or(std::filesystem::path{});
    case Listing::Walls:
    case Listing::Floors:
        if (const auto* covering = coveringOf(item)) {
            return covering->custom;
        }
        return {};
    case Listing::HalfWalls: return customOf(halfWalls_, item);
    case Listing::Fences: return customOf(fences_, item);
    case Listing::RoofPatterns: return customOf(roofPatterns_, item);
    case Listing::GroundPaints: return item >= 1 && item <= groundPaints_.size() ? groundPaints_[item - 1].custom : std::filesystem::path{};
    default: return {};
    }
}

bool LotUi::usedOnLot(LotLife& life, bool building, std::uint32_t item) const {
    using Listing = BuildPanel::Listing;
    const Listing listing = building ? buildPanel_.listing() : Listing::Objects;
    const bool fence = listing == Listing::HalfWalls || listing == Listing::Fences || (listing == Listing::Greenhouse && isGreenhousePart(item));
    if (!fence && (listing == Listing::Objects || listing == Listing::Greenhouse)) {
        return ts2::sim::typeOnLot(life.simulation().world(), life.simulation().code(), item);
    }
    const auto* lot = life.lot();
    if (lot == nullptr) {
        return true;
    }
    if (fence) {
        return ts2::content::usesFence(*lot, item);
    }
    if (listing == Listing::GroundPaints) {
        return item < 1 || item > groundPaints_.size() || ts2::content::hasGroundPaint(*lot, groundPaints_[item - 1].texture);
    }
    return ts2::content::usesCovering(*lot, listing == Listing::Walls, item);
}

void LotUi::askDeleteCustom(LotLife& life, const CustomClick& click) {
    auto& c = customDelete_;
    c.file = customFile(life, click.building, click.item);
    c.asked = click;
    c.strip.reset();
    if (c.file.empty()) {
        return;
    }
    if (click.building && buildPanel_.listing() == BuildPanel::Listing::RoofPatterns) {
        // A roof covering is on the lot's roofs as soon as it is picked, so another one is picked first.
        CatalogGrid& grid = buildPanel_.grid();
        if (grid.items().size() >= 2) {
            pickRoofPattern(grid.items()[grid.placeOf(click.item) == 0 ? 1 : 0]);
            openCustomQuestion(true);
        }
        return;
    }
    openCustomQuestion(!usedOnLot(life, click.building, click.item));
}

void LotUi::pickRoofPattern(std::uint32_t guid) {
    roofPatternChosen_ = guid;
    roofPatternPicked_ = guid;
}

void LotUi::openCustomQuestion(bool allowed) {
    auto& data = screen_.data();
    const auto [width, height] = screen_.size();
    std::vector<DialogBox::Button> buttons;
    if (allowed) {
        buttons = {{kYes, data.text(kUiText, kYesText)}, {kNo, data.text(kUiText, kNoText)}};
    } else {
        buttons = {{kOk, data.text(kUiText, kOkText)}};
    }
    customDelete_.allowed = allowed;
    customDelete_.ask.open(screen_, width, height, data.text(kUiText, kTitle), data.text(kUiText, allowed ? kAskDelete : kInUse), buttons);
}

bool LotUi::customQuestionClicked(int window, LotLife& life) {
    const auto button = customDelete_.ask.clicked(screen_, window);
    return button && answerCustomQuestion(*button == kYes, life);
}

bool LotUi::answerCustomQuestion(bool yes, LotLife& life) {
    auto& c = customDelete_;
    c.ask.close(screen_);
    if (!yes || !c.allowed) {
        return false;
    }
    // The whole file goes, with whatever else it holds.
    if (!ts2::content::deleteDownload(c.file)) {
        return false;
    }
    // The item now in the deleted one's place is picked, and its tool with it.
    CatalogGrid& grid = c.asked.building ? buildPanel_.grid() : buyPanel_.grid();
    const std::size_t place = grid.placeOf(c.asked.item);
    const int page = grid.page();
    unlistCustom(life, c.file);
    if (!c.strip) {
        grid.showPlace(place, page);
        if (c.asked.building && buildPanel_.listing() == BuildPanel::Listing::RoofPatterns && !grid.items().empty()) {
            pickRoofPattern(grid.items()[std::min(place, grid.items().size() - 1)]);
        }
        return false;
    }
    designDialog_.showChoices(designSwatches(life), chosenStrips_);
    return true;
}

void LotUi::relistCatalogs() {
    buyPanel_.removeItems(deletedTypes_);
    buildPanel_.removeItems(deletedTypes_);
}

void LotUi::unlistCustom(LotLife& life, const std::filesystem::path& file) {
    auto& code = life.simulation().code();
    std::vector<std::uint32_t> gone;
    for (const std::uint32_t guid : code.objectTypeGuids()) {
        if (code.customPackage(guid) == file) {
            gone.push_back(guid);
        }
    }
    deletedTypes_.insert(gone.begin(), gone.end());
    if (!gone.empty()) {
        buyPanel_.removeItems(deletedTypes_);
        buildPanel_.removeItems(deletedTypes_);
    }
    life.simulation().removeCustomRecolours(file);

    const auto isGone = [&](const auto& entry) { return entry.custom == file; };
    if (std::ranges::any_of(coverings_, isGone)) {
        auto left = std::exchange(coverings_, {});
        std::erase_if(left, isGone);
        coveringByGuid_.clear();
        coveringByFile_.clear();
        coveringByHash_.clear();
        takeCoverings(std::move(left));
        if (buildPanel_.hasCoverings()) {
            buildPanel_.setCoverings(coveringEntries());
        }
    }
    const auto guids = [](const auto& list) {
        std::vector<std::uint32_t> out;
        for (const auto& f : list) {
            out.push_back(f.guid);
        }
        return out;
    };
    if (std::erase_if(halfWalls_, isGone) > 0) {
        buildPanel_.setHalfWalls(guids(halfWalls_));
    }
    if (std::erase_if(fences_, isGone) > 0) {
        buildPanel_.setFences(guids(fences_));
    }
    if (std::erase_if(greenhouseWalls_, isGone) > 0) {
        listGreenhouse();
    }
    if (std::erase_if(roofPatterns_, isGone) > 0) {
        buildPanel_.setRoofPatterns(guids(roofPatterns_));
    }
    if (std::erase_if(groundPaints_, isGone) > 0) {
        groundPaintImages_.clear();
        listGroundPaints();
    }

    // The Design tool's strips keep their place, or go to the last colour when it was the one deleted.
    const auto chosen = designDialog_.isOpen() ? designDialog_.chosen() : std::vector<std::size_t>{};
    chosenStrips_.clear();
    for (std::size_t k = 0; k < chosen.size() && k < designStrips_.size(); ++k) {
        auto& strip = designStrips_[k];
        const auto shift = [&](std::size_t at) {
            const auto end = strip.choices.begin() + static_cast<std::ptrdiff_t>(std::min(at, strip.choices.size()));
            return at - static_cast<std::size_t>(std::count_if(strip.choices.begin(), end, isGone));
        };
        const std::size_t before = strip.choices.size();
        const std::size_t picked = shift(chosen[k]), worn = shift(strip.chosen);
        const bool pickedNone = chosen[k] >= before, wornNone = strip.chosen >= before;
        std::erase_if(strip.choices, isGone);
        const std::size_t none = strip.choices.size(), last = none == 0 ? 0 : none - 1;
        strip.chosen = wornNone ? none : std::min(worn, last);
        chosenStrips_.push_back(pickedNone ? none : std::min(picked, last));
    }
    if (collections_) {
        relistCollections(life, buyPanel_.openCollection());
    }
}

const ts2::content::RecolourChoice* LotUi::designChoice(std::size_t strip) const {
    const auto chosen = designDialog_.chosen();
    if (strip >= chosen.size() || strip >= designStrips_.size() || chosen[strip] >= designStrips_[strip].choices.size()) {
        return nullptr;
    }
    return &designStrips_[strip].choices[chosen[strip]];
}

void LotUi::checkDesignColours(LotLife& life) {
    const auto sale = life.handSale(designObject_);
    const auto own = sale ? life.simulation().code().customPackage(sale->guid) : std::nullopt;
    customDelete_.coloursUsed.clear();
    for (std::size_t k = 0; k < designStrips_.size(); ++k) {
        const auto* choice = designChoice(k);
        // A colour that came in the object's own file can't be deleted without it.
        const bool deletable = choice != nullptr && !choice->custom.empty() && !choice->unsaved && own != choice->custom;
        designDialog_.showDelete(screen_, k, deletable || (choice != nullptr && choice->unsaved && designStrips_[k].choices.size() > 1));
        customDelete_.coloursUsed.push_back(deletable && ts2::sim::recolourOnLot(life.simulation().world(), *choice));
    }
}

void LotUi::askDeleteColour(std::size_t strip) {
    auto& c = customDelete_;
    const auto* choice = designChoice(strip);
    if (choice == nullptr || choice->custom.empty() || choice->unsaved || strip >= c.coloursUsed.size()) {
        return;
    }
    c.file = choice->custom;
    c.strip = strip;
    openCustomQuestion(!c.coloursUsed[strip]);
}

bool LotUi::takeOffUnsaved(LotLife& life, std::size_t strip) {
    const auto* choice = designChoice(strip);
    if (choice == nullptr || !choice->unsaved || designStrips_[strip].choices.size() < 2) {
        return false;
    }
    takenOff_.insert(choice->family);
    auto chosen = designDialog_.chosen();
    leaveOutTakenOff();
    chosen[strip] = std::min(chosen[strip], designStrips_[strip].choices.size() - 1);
    designDialog_.showChoices(designSwatches(life), chosen);
    return true;
}

std::filesystem::path LotUi::pickWholeRecolour(LotLife& life, std::size_t strip) {
    const auto* choice = designChoice(strip);
    const std::filesystem::path place = choice != nullptr ? ts2::content::recolourPlace(*choice) : std::filesystem::path();
    auto chosen = designDialog_.chosen();
    for (std::size_t k = 0; !place.empty() && k < chosen.size() && k < designStrips_.size(); ++k) {
        const auto& choices = designStrips_[k].choices;
        const auto made = std::ranges::find(choices, place, ts2::content::recolourPlace);
        if (k != strip && made != choices.end()) {
            chosen[k] = static_cast<std::size_t>(made - choices.begin());
        }
    }
    designDialog_.showChoices(designSwatches(life), chosen);
    return place;
}

void LotUi::replaceUnsaved(LotLife& life, const std::filesystem::path& had, const std::filesystem::path& made) {
    const auto picks = designPicks();
    for (auto& strip : designStrips_) {
        auto& choices = strip.choices;
        const auto old = std::ranges::find(choices, had, ts2::content::recolourPlace), fresh = std::ranges::find(choices, made, ts2::content::recolourPlace);
        if (old == choices.end() || fresh == choices.end()) {
            continue;
        }
        takenOff_.insert(old->family);
        life.placeUnsaved(designObject_, fresh->family, old->family);
        std::iter_swap(old, fresh);
        choices.erase(fresh);
    }
    pickDesign(life, picks);
    checkDesignColours(life);
}

void LotUi::redrawColours(LotLife& life, const std::filesystem::path& file) {
    coloursChanged_ = file;
    (void)designSwatches(life);
    coloursChanged_.clear();
}

void LotUi::leaveOutTakenOff() {
    for (auto& strip : designStrips_) {
        for (std::size_t k = strip.choices.size(); k-- > 0;) {
            if (strip.choices.size() < 2 || !strip.choices[k].unsaved || !takenOff_.contains(strip.choices[k].family)) {
                continue;
            }
            strip.choices.erase(strip.choices.begin() + static_cast<std::ptrdiff_t>(k));
            strip.chosen = strip.chosen == k ? strip.choices.size() : strip.chosen > k ? strip.chosen - 1 : strip.chosen;
        }
    }
}

} // namespace app
