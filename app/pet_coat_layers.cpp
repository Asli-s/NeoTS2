#include "pet_coat_layers.hpp"

#include "scene/outfit_catalog.hpp"
#include "sim/character_models.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kColours = 0xD13BBEC9, kMarkings = 0x713BB275;
constexpr std::uint32_t kLayerGrid = 0xF13BB2F7, kLayerArea = 0x1006, kLayerBar = 0x1008;
constexpr std::uint32_t kLayerItem = 0xFEEDCACA, kLayerButton = 0xAA, kLayerName = 0xCC;
constexpr std::uint32_t kAdd = 0xB13BC4A0, kDelete = 0xB13BC4B2, kUp = 0xB15BA250, kDown = 0x713BC472;
constexpr std::uint32_t kAmountBar = 0xD1AE6B18, kLabel = 0xB15C6B84;
constexpr int kMostAmount = 255, kAmountStep = 5;

constexpr std::uint32_t kDogFur = 0x91CCC218, kCatFur = 0x91CCC219, kCat = 8;
struct Fur {
    std::uint32_t button, kind;
};
constexpr std::array<Fur, 5> kFur{{{0x91882DBF, 1}, {0xB1882DE1, 2}, {0x7188309A, 4}, {0x51883085, 8}, {0x718830AC, 16}}};

std::string catalogFamily(const std::string& guid) {
    return guid.empty() ? std::string() : ts2::scene::catalogGuid(guid);
}

} // namespace

std::vector<std::string> catalogFamilies(const std::vector<std::string>& guids) {
    std::vector<std::string> out;
    for (const auto& guid : guids) {
        out.push_back(catalogFamily(guid));
    }
    return out;
}

std::vector<std::string> dashedGuids(const std::vector<std::string>& families) {
    std::vector<std::string> out;
    std::ranges::transform(families, std::back_inserter(out), ts2::sim::dashedGuid);
    return out;
}

void PetCoatLayers::attach(ts2::ui::Screen& screen, int page) {
    *this = {};
    page_ = page;
    if (page_ < 0) {
        return;
    }
    colours_.attach(screen, page_, std::array{OverlayRows::Kinds{kColours, {10}, {}, true}});
    markings_.attach(screen, page_, std::array{OverlayRows::Kinds{kMarkings, {12}, {}}});
    const int grid = screen.find(page_, kLayerGrid);
    layerBar_.attach(screen, screen.find(grid, kLayerBar), kImages, 0xCA200395, 0xCA200390);
    amountBar_.attach(screen, screen.find(screen.find(page_, kMarkings), kAmountBar), kImages, 0xE9F50515, 0xE9F50510, true);
    std::vector<std::string> constants;
    for (const int child : screen.children(grid)) {
        const auto table = screen.childTexts(child);
        constants.insert(constants.end(), table.begin(), table.end());
    }
    constexpr std::uint32_t kMostRows = 32;  // against a broken script
    layersShown_ = std::clamp(tableNumber(constants, "kCollapsedRows", 2), 1u, kMostRows);
    layerItem_ = tableNumber(constants, "kThumbnailScriptID", kLayerItem);
}

void PetCoatLayers::setSource(ts2::ui::Screen& screen, Source source, std::uint32_t species) {
    species_ = species;
    source_ = std::move(source);
    colours_.setSource(source_.overlays, {}, {});
    auto markings = source_.overlays;
    markings.overlaysOf = [all = source_.overlays.overlaysOf](const auto& subtypes, const auto& bins, const auto& tone) {
        auto choices = all ? all(subtypes, bins, tone) : std::vector<OverlayRows::Choice>{};
        for (auto& c : choices) {
            c.bin = 0;
        }
        return choices;
    };
    markings.binOf = [](const std::string&) { return std::optional<std::uint32_t>(0); };
    markings_.setSource(std::move(markings), {}, {});
    screen.setVisible(screen.find(page_, kDogFur), species_ != kCat);
    screen.setVisible(screen.find(page_, kCatFur), species_ == kCat);
}

void PetCoatLayers::setLook(const ts2::sim::PetLook& look, bool keepPicked) {
    look_ = look;
    layers_ = ts2::sim::coatMarks(look_);
    if (!keepPicked || picked_ >= layers_.size()) {
        picked_ = firstLayer_ = 0;
    }
}

void PetCoatLayers::show(ts2::ui::Screen& screen) {
    if (page_ < 0) {
        return;
    }
    showFur(screen);
    showLayers(screen);
    showPicked(screen);
}

std::size_t PetCoatLayers::lastFirstLayer() const {
    return layers_.size() > layersShown_ ? layers_.size() - layersShown_ : 0;
}

void PetCoatLayers::showLayers(ts2::ui::Screen& screen) {
    for (const int row : layerRows_) {
        screen.remove(row);
    }
    layerRows_.clear();
    const int area = screen.find(screen.find(page_, kLayerGrid), kLayerArea);
    if (area < 0) {
        return;
    }
    firstLayer_ = std::min(firstLayer_, lastFirstLayer());
    const std::size_t end = std::min(layers_.size(), firstLayer_ + layersShown_);
    for (std::size_t i = firstLayer_; i < end; ++i) {
        const int row = screen.load(kScripts, layerItem_, 0, 0, area);
        if (row < 0) {
            return;
        }
        layerRows_.push_back(row);
        const auto below = static_cast<int>(layersShown_ - 1 - (i - firstLayer_));
        screen.move(row, (screen.width(area) - screen.width(row)) / 2, below * screen.height(row));
        const auto name = [&](const std::string& guid) { return source_.nameOf ? source_.nameOf(catalogFamily(guid)) : std::string(); };
        if (const int text = screen.find(row, kLayerName); text >= 0) {
            screen.setText(text, layers_[i].marking.empty() ? name(layers_[i].colour) : name(layers_[i].colour) + ", " + name(layers_[i].marking));
        }
        screen.setChecked(screen.find(row, kLayerButton), i == picked_);
    }
    layerBar_.set(screen, static_cast<int>(layers_.size()), static_cast<int>(layersShown_), static_cast<int>(lastFirstLayer() - firstLayer_));
}

void PetCoatLayers::showPicked(ts2::ui::Screen& screen) {
    const bool base = picked_ == 0;
    screen.setVisible(screen.find(page_, kMarkings), !base);
    for (const int child : screen.children(page_)) {
        if (screen.id(child) == kLabel) {
            screen.setVisible(child, base);
        }
    }
    screen.setEnabled(screen.find(page_, kDelete), !base);
    screen.setEnabled(screen.find(page_, kUp), !base && picked_ + 1 < layers_.size());
    screen.setEnabled(screen.find(page_, kDown), picked_ > 1);
    if (picked_ >= layers_.size()) {
        return;
    }
    colours_.setWorn({catalogFamily(layers_[picked_].colour)});
    colours_.fill(screen, 0);
    if (!base) {
        const std::string marking = catalogFamily(layers_[picked_].marking);
        markings_.setWorn(marking.empty() ? std::vector<std::string>{} : std::vector{marking});
        markings_.fill(screen, 0);
        amountBar_.set(screen, kMostAmount + kAmountStep, kAmountStep, static_cast<int>(layers_[picked_].amount));
    }
}

void PetCoatLayers::showFur(ts2::ui::Screen& screen) {
    const int row = screen.find(page_, species_ == kCat ? kCatFur : kDogFur);
    for (const auto& fur : kFur) {
        screen.setChecked(screen.find(row, fur.button), ts2::sim::furKind(look_) == fur.kind);
    }
}

void PetCoatLayers::pickLayer(ts2::ui::Screen& screen, std::size_t layer) {
    picked_ = layer;
    if (picked_ < firstLayer_) {
        firstLayer_ = picked_;
    } else if (picked_ >= firstLayer_ + layersShown_) {
        firstLayer_ = picked_ + 1 - layersShown_;
    }
    showLayers(screen);
    showPicked(screen);
}

void PetCoatLayers::setLayers(ts2::ui::Screen& screen, std::vector<ts2::sim::CoatMark> layers, std::size_t picked) {
    layers_ = std::move(layers);
    ts2::sim::setCoatMarks(look_, layers_);
    pickLayer(screen, picked);
}

bool PetCoatLayers::clickedLayers(ts2::ui::Screen& screen, int window, std::uint32_t id) {
    if (id == kLayerButton || id == kLayerName) {
        const auto row = std::ranges::find(layerRows_, screen.parent(window));
        if (row != layerRows_.end()) {
            pickLayer(screen, firstLayer_ + static_cast<std::size_t>(row - layerRows_.begin()));
        }
        return false;
    }
    auto layers = layers_;
    if (id == kAdd) {
        layers.push_back({ts2::sim::plainCoatColour(species_), {}, 255});
        const std::size_t top = layers.size() - 1;
        setLayers(screen, std::move(layers), top);
    } else if (id == kDelete && picked_ > 0 && picked_ < layers.size()) {
        layers.erase(layers.begin() + static_cast<std::ptrdiff_t>(picked_));
        setLayers(screen, std::move(layers), picked_ - 1);
    } else if (id == kUp && picked_ > 0 && picked_ + 1 < layers.size()) {
        std::swap(layers[picked_], layers[picked_ + 1]);
        setLayers(screen, std::move(layers), picked_ + 1);
    } else if (id == kDown && picked_ > 1 && picked_ < layers.size()) {
        std::swap(layers[picked_], layers[picked_ - 1]);
        setLayers(screen, std::move(layers), picked_ - 1);
    } else if (const auto fur = std::ranges::find(kFur, id, &Fur::button); fur != kFur.end()) {
        const bool other = ts2::sim::furKind(look_) != fur->kind;
        if (other) {
            ts2::sim::setFurKind(look_, fur->kind);
        }
        showFur(screen);
        return other;
    } else {
        return false;
    }
    return true;
}

bool PetCoatLayers::clicked(ts2::ui::Screen& screen, int window) {
    if (page_ < 0 || window < 0 || !screen.visible(page_)) {
        return false;
    }
    if (clickedLayers(screen, window, screen.id(window))) {
        return true;
    }
    if (picked_ >= layers_.size()) {
        return false;
    }
    auto layers = layers_;
    if (colours_.clicked(screen, window).value_or(false) && !colours_.worn().empty()) {
        layers[picked_].colour = ts2::sim::dashedGuid(colours_.worn().front());
    } else if (picked_ > 0 && markings_.clicked(screen, window).value_or(false)) {
        layers[picked_].marking = markings_.worn().empty() ? std::string() : ts2::sim::dashedGuid(markings_.worn().front());
    } else {
        return false;
    }
    setLayers(screen, std::move(layers), picked_);
    return true;
}

void PetCoatLayers::followLayerBar(ts2::ui::Screen& screen) {
    firstLayer_ = lastFirstLayer() - std::min(lastFirstLayer(), static_cast<std::size_t>(layerBar_.value()));
    showLayers(screen);
}

bool PetCoatLayers::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (page_ < 0 || !screen.visible(page_)) {
        return false;
    }
    const std::uint64_t now = ts2::platform::ticksNs() / 1'000'000;
    const bool pressed = e.type == ts2::platform::Event::Type::MouseDown;
    const bool amountShown = picked_ > 0;
    const bool took = pressed && (layerBar_.hit(screen, x, y) != GameScrollBar::Part::None ||
                                  (amountShown && amountBar_.hit(screen, x, y) != GameScrollBar::Part::None));
    if (layerBar_.mouseEvent(screen, e, x, y, now)) {
        followLayerBar(screen);
    }
    if (amountShown) {
        amountBar_.mouseEvent(screen, e, x, y, now);
    }
    return took || layerBar_.holdsMouse() || amountBar_.holdsMouse();
}

bool PetCoatLayers::tick(ts2::ui::Screen& screen) {
    if (page_ < 0) {
        return false;
    }
    const std::uint64_t now = ts2::platform::ticksNs() / 1'000'000;
    if (layerBar_.tick(screen, now)) {
        followLayerBar(screen);
    }
    amountBar_.tick(screen, now);
    if (!screen.visible(page_) || picked_ == 0 || picked_ >= layers_.size() || amountBar_.holdsMouse()) {
        return false;
    }
    const auto amount = static_cast<std::uint32_t>(std::clamp(amountBar_.value(), 0, kMostAmount));
    if (amount == layers_[picked_].amount) {
        return false;
    }
    layers_[picked_].amount = amount;
    ts2::sim::setCoatMarks(look_, layers_);
    return true;
}

} // namespace app
