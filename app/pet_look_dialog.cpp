#include "pet_look_dialog.hpp"

#include "dialog_fills.hpp"
#include "plan_outfit_dialog.hpp"
#include "scene/outfit_catalog.hpp"
#include "sim/character_models.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xFEEDBAA7, kImages = 0x499DB772;
constexpr std::uint32_t kOk = 0x11111111, kCancel = 0x22222222, kView = 0x2CC7315A;
constexpr std::uint32_t kTurnLeft = 0x2CAFB772, kTurnRight = 0x4CAFB7AA, kZoomIn = 0x2D486AC2, kZoomOut = 0x2D486ACD;

constexpr std::array<std::uint32_t, 3> kPageButtons{0x8C6B0002, 0x8C6B0004, 0x8C6B0003};
constexpr std::array<std::uint32_t, 3> kPages{0xFEEDCA03, 0xFEEDCA05, 0xFEEDCA04};

constexpr std::uint32_t kCoatItem = 0xFEEDCACF, kCoatShape = 0xFEEDCC94;
constexpr std::uint32_t kGrid = 0x4011, kPrevious = 0x4008, kNext = 0x4009, kItemButton = 0x5, kItemPicture = 0x6;
constexpr std::size_t kCoatColumns = 2, kCoatsShown = 4;

constexpr std::uint32_t kColours = 0xD13BBEC9, kMarkings = 0x713BB275, kNoCollars = 0xAA;
constexpr std::uint32_t kLayerGrid = 0xF13BB2F7, kLayerArea = 0x1006, kLayerBar = 0x1008;
constexpr std::uint32_t kLayerItem = 0xFEEDCACA, kLayerButton = 0xAA, kLayerName = 0xCC;
constexpr std::uint32_t kAdd = 0xB13BC4A0, kDelete = 0xB13BC4B2, kUp = 0xB15BA250, kDown = 0x713BC472;
constexpr std::uint32_t kAmountBar = 0xD1AE6B18, kLabel = 0xB15C6B84;
constexpr std::size_t kLayersShown = 2;
constexpr int kMostAmount = 255, kAmountStep = 5;

constexpr std::uint32_t kDogFur = 0x91CCC218, kCatFur = 0x91CCC219, kCat = 8;
struct Fur {
    std::uint32_t button, kind;
};
constexpr std::array<Fur, 5> kFur{{{0x91882DBF, 1}, {0xB1882DE1, 2}, {0x7188309A, 4}, {0x51883085, 8}, {0x718830AC, 16}}};

std::string catalogFamily(const std::string& guid) {
    return guid.empty() ? std::string() : ts2::scene::catalogGuid(guid);
}

std::vector<std::string> catalogFamilies(const std::vector<std::string>& guids) {
    std::vector<std::string> out;
    for (const auto& guid : guids) {
        out.push_back(catalogFamily(guid));
    }
    return out;
}

} // namespace

bool PetLookDialog::open(ts2::ui::Screen& screen, int width, int height, Source source) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    source_ = std::move(source);
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    layers_ = ts2::sim::coatMarks(source_.look);

    colours_.attach(screen, root_, std::array{OverlayRows::Kinds{kColours, {10}, {}, true}});
    markings_.attach(screen, root_, std::array{OverlayRows::Kinds{kMarkings, {12}, {}}});
    collars_.attach(screen, root_, std::array{OverlayRows::Kinds{kPages[2], {5}, {1}}}, OverlayRows::kCreateSimBar);
    colours_.setSource(source_.overlays, {}, {});
    // A layer has one marking, so any other takes its place.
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
    collars_.setSource(source_.overlays, catalogFamilies(ts2::sim::collars(source_.look)), {});
    collars_.fill(screen, 0);

    const int grid = screen.find(root_, kLayerGrid);
    layerBar_.attach(screen, grid >= 0 ? screen.find(grid, kLayerBar) : -1, kImages, 0xCA200395, 0xCA200390);
    const int markingPane = screen.find(root_, kMarkings);
    amountBar_.attach(screen, markingPane >= 0 ? screen.find(markingPane, kAmountBar) : -1, kImages, 0xE9F50515, 0xE9F50510, true);

    const bool cat = source_.species == kCat;
    screen.setVisible(screen.find(root_, kDogFur), !cat);
    screen.setVisible(screen.find(root_, kCatFur), cat);
    screen.setVisible(screen.find(screen.find(root_, kPages[2]), kNoCollars),
                      !collars_.offers({5}, {1}));
    showFur(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    showPage(screen, Page::Coats);
    showView(screen);
    return true;
}

void PetLookDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    *this = {};
}

void PetLookDialog::showPage(ts2::ui::Screen& screen, Page page) {
    page_ = page;
    for (std::size_t i = 0; i < kPages.size(); ++i) {
        screen.setVisible(screen.find(root_, kPages[i]), i == static_cast<std::size_t>(page));
        if (const int button = screen.find(root_, kPageButtons[i]); button >= 0) {
            screen.setChecked(button, i == static_cast<std::size_t>(page));
        }
    }
    if (page == Page::Coats) {
        showCoats(screen);
    } else if (page == Page::Layers) {
        showLayers(screen);
        showPicked(screen);
    }
}

void PetLookDialog::showCoats(ts2::ui::Screen& screen) {
    for (const int tile : coatTiles_) {
        screen.remove(tile);
    }
    coatTiles_.clear();
    const int page = screen.find(root_, kPages[0]);
    const int grid = page >= 0 ? screen.find(page, kGrid) : -1;
    if (grid < 0) {
        return;
    }
    const std::size_t end = std::min(source_.coats.size(), firstCoat_ + kCoatsShown);
    for (std::size_t i = firstCoat_; i < end; ++i) {
        const int tile = screen.load(kScripts, kCoatItem, 0, 0, grid);
        if (tile < 0) {
            return;
        }
        coatTiles_.push_back(tile);
        const std::size_t at = i - firstCoat_;
        screen.move(tile, static_cast<int>(at % kCoatColumns) * screen.width(tile), static_cast<int>(at / kCoatColumns) * screen.height(tile));
        auto [kept, isNew] = coatPictures_.try_emplace(i);
        if (isNew && source_.coatPicture) {
            if (auto picture = source_.coatPicture(source_.coats[i])) {
                const auto shape = screen.data().image(kImages, kCoatShape);
                kept->second = shape ? framedClothingPicture(std::move(*picture), *shape) : std::move(*picture);
            }
        }
        if (const int window = screen.find(tile, kItemPicture); window >= 0 && kept->second) {
            screen.setImage(window, *kept->second);
        }
        if (const int button = screen.find(tile, kItemButton); button >= 0) {
            screen.setChecked(button, pickedCoat_ == i);
        }
    }
    screen.setVisible(screen.find(page, kPrevious), firstCoat_ > 0);
    screen.setVisible(screen.find(page, kNext), end < source_.coats.size());
}

std::size_t PetLookDialog::lastFirstLayer() const {
    return layers_.size() > kLayersShown ? layers_.size() - kLayersShown : 0;
}

// The list fills from the bottom up, as the layers lie on the pet, so its bar runs backwards.
void PetLookDialog::showLayers(ts2::ui::Screen& screen) {
    for (const int row : layerRows_) {
        screen.remove(row);
    }
    layerRows_.clear();
    const int grid = screen.find(root_, kLayerGrid);
    const int area = grid >= 0 ? screen.find(grid, kLayerArea) : -1;
    if (area < 0) {
        return;
    }
    firstLayer_ = std::min(firstLayer_, lastFirstLayer());
    const std::size_t end = std::min(layers_.size(), firstLayer_ + kLayersShown);
    for (std::size_t i = firstLayer_; i < end; ++i) {
        const int row = screen.load(kScripts, kLayerItem, 0, 0, area);
        if (row < 0) {
            return;
        }
        layerRows_.push_back(row);
        const auto below = static_cast<int>(kLayersShown - 1 - (i - firstLayer_));
        screen.move(row, (screen.width(area) - screen.width(row)) / 2, below * screen.height(row));
        const auto name = [&](const std::string& guid) { return source_.nameOf ? source_.nameOf(catalogFamily(guid)) : std::string(); };
        if (const int text = screen.find(row, kLayerName); text >= 0) {
            screen.setText(text, layers_[i].marking.empty() ? name(layers_[i].colour) : name(layers_[i].colour) + ", " + name(layers_[i].marking));
        }
        if (const int button = screen.find(row, kLayerButton); button >= 0) {
            screen.setChecked(button, i == picked_);
        }
    }
    layerBar_.set(screen, static_cast<int>(layers_.size()), static_cast<int>(kLayersShown), static_cast<int>(lastFirstLayer() - firstLayer_));
}

// The base colour has no marking, so a hint takes the markings' place while it is picked.
void PetLookDialog::showPicked(ts2::ui::Screen& screen) {
    const bool base = picked_ == 0;
    const int page = screen.find(root_, kPages[1]);
    const int markings = screen.find(root_, kMarkings);
    screen.setVisible(markings, !base);
    for (const int child : screen.children(page)) {
        if (screen.id(child) == kLabel) {
            screen.setVisible(child, base);
        }
    }
    const auto enable = [&](std::uint32_t id, bool on) {
        if (const int button = screen.find(root_, id); button >= 0) {
            screen.setEnabled(button, on);
        }
    };
    enable(kDelete, !base);
    enable(kUp, !base && picked_ + 1 < layers_.size());
    enable(kDown, picked_ > 1);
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

void PetLookDialog::showFur(ts2::ui::Screen& screen) {
    const int row = screen.find(root_, source_.species == kCat ? kCatFur : kDogFur);
    for (const auto& fur : kFur) {
        if (const int button = row >= 0 ? screen.find(row, fur.button) : -1; button >= 0) {
            screen.setChecked(button, ts2::sim::furKind(source_.look) == fur.kind);
        }
    }
}

void PetLookDialog::lookChanged() {
    changed_ = moved_ = true;
}

void PetLookDialog::pickLayer(ts2::ui::Screen& screen, std::size_t layer) {
    picked_ = layer;
    if (picked_ < firstLayer_) {
        firstLayer_ = picked_;
    } else if (picked_ >= firstLayer_ + kLayersShown) {
        firstLayer_ = picked_ + 1 - kLayersShown;
    }
    showLayers(screen);
    showPicked(screen);
}

void PetLookDialog::setLayers(ts2::ui::Screen& screen, std::vector<ts2::sim::CoatMark> layers, std::size_t picked) {
    layers_ = std::move(layers);
    ts2::sim::setCoatMarks(source_.look, layers_);
    lookChanged();
    pickLayer(screen, picked);
}

bool PetLookDialog::clickedCoats(ts2::ui::Screen& screen, int window, std::uint32_t id) {
    if (id == kPrevious || id == kNext) {
        if (id == kPrevious) {
            firstCoat_ -= std::min(firstCoat_, kCoatsShown);
        } else if (firstCoat_ + kCoatsShown < source_.coats.size()) {
            firstCoat_ += kCoatsShown;
        }
        showCoats(screen);
        return true;
    }
    const auto tile = std::ranges::find(coatTiles_, screen.parent(window));
    if (id != kItemButton || tile == coatTiles_.end()) {
        return false;
    }
    pickedCoat_ = firstCoat_ + static_cast<std::size_t>(tile - coatTiles_.begin());
    ts2::sim::takeCoat(source_.look, source_.coats[*pickedCoat_].ageData);
    layers_ = ts2::sim::coatMarks(source_.look);
    picked_ = firstLayer_ = 0;
    lookChanged();
    showCoats(screen);
    return true;
}

bool PetLookDialog::clickedLayers(ts2::ui::Screen& screen, int window, std::uint32_t id) {
    if (id == kLayerButton || id == kLayerName) {
        const auto row = std::ranges::find(layerRows_, screen.parent(window));
        if (row != layerRows_.end()) {
            pickLayer(screen, firstLayer_ + static_cast<std::size_t>(row - layerRows_.begin()));
        }
        return true;
    }
    auto layers = layers_;
    if (id == kAdd) {
        layers.push_back({ts2::sim::plainCoatColour(source_.species), {}, 255});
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
        if (ts2::sim::furKind(source_.look) != fur->kind) {
            ts2::sim::setFurKind(source_.look, fur->kind);
            lookChanged();
        }
        showFur(screen);
    } else {
        return false;
    }
    return true;
}

std::optional<bool> PetLookDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk || id == kCancel) {
        return id == kOk;
    }
    if (const auto page = std::ranges::find(kPageButtons, id); page != kPageButtons.end()) {
        showPage(screen, static_cast<Page>(page - kPageButtons.begin()));
        return std::nullopt;
    }
    if (page_ == Page::Coats) {
        clickedCoats(screen, window, id);
    } else if (page_ == Page::Collars) {
        if (collars_.clicked(screen, window).value_or(false)) {
            std::vector<std::string> worn;
            for (const auto& family : collars_.worn()) {
                worn.push_back(ts2::sim::dashedGuid(family));
            }
            ts2::sim::setCollars(source_.look, worn);
            lookChanged();
        }
    } else if (!clickedLayers(screen, window, id) && picked_ < layers_.size()) {
        auto layers = layers_;
        if (colours_.clicked(screen, window).value_or(false) && !colours_.worn().empty()) {
            layers[picked_].colour = ts2::sim::dashedGuid(colours_.worn().front());
            setLayers(screen, std::move(layers), picked_);
        } else if (picked_ > 0 && markings_.clicked(screen, window).value_or(false)) {
            layers[picked_].marking = markings_.worn().empty() ? std::string() : ts2::sim::dashedGuid(markings_.worn().front());
            setLayers(screen, std::move(layers), picked_);
        }
    }
    return std::nullopt;
}

bool PetLookDialog::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (root_ < 0 || turning()) {
        return false;
    }
    if (page_ == Page::Collars) {
        return collars_.mouseEvent(screen, e, x, y);
    }
    if (page_ != Page::Layers) {
        return false;
    }
    const std::uint64_t now = ts2::platform::ticksNs() / 1'000'000;
    const bool pressed = e.type == ts2::platform::Event::Type::MouseDown;
    bool took = pressed && (layerBar_.hit(screen, x, y) != GameScrollBar::Part::None || amountBar_.hit(screen, x, y) != GameScrollBar::Part::None);
    if (layerBar_.mouseEvent(screen, e, x, y, now)) {
        firstLayer_ = lastFirstLayer() - std::min(lastFirstLayer(), static_cast<std::size_t>(layerBar_.value()));
        showLayers(screen);
    }
    amountBar_.mouseEvent(screen, e, x, y, now);
    return took || layerBar_.holdsMouse() || amountBar_.holdsMouse();
}

bool PetLookDialog::overSimView(const ts2::ui::Screen& screen, int x, int y) const {
    const int view = root_ >= 0 ? screen.find(root_, kView) : -1;
    if (view < 0) {
        return false;
    }
    // The camera's buttons lie over the view.
    for (const std::uint32_t id : {kTurnLeft, kTurnRight, kZoomIn, kZoomOut}) {
        if (const int button = screen.find(root_, id); button >= 0) {
            const auto [bx, by] = screen.position(button);
            if (x >= bx && y >= by && x < bx + screen.width(button) && y < by + screen.height(button)) {
                return false;
            }
        }
    }
    const auto [vx, vy] = screen.position(view);
    return x >= vx && y >= vy && x < vx + screen.width(view) && y < vy + screen.height(view);
}

void PetLookDialog::turnTo(int x) {
    constexpr float kTurnPerUnit = 0.01f;
    if (turnFrom_ && x != *turnFrom_) {
        turn_ += static_cast<float>(x - *turnFrom_) * kTurnPerUnit;
        turnFrom_ = x;
        moved_ = true;
    }
}

std::array<int, 2> PetLookDialog::endTurn(const ts2::ui::Screen& screen) {
    turnFrom_.reset();
    const int view = root_ >= 0 ? screen.find(root_, kView) : -1;
    if (view < 0) {
        return {0, 0};
    }
    const auto [vx, vy] = screen.position(view);
    return {vx + screen.width(view) / 2, vy + screen.height(view) / 2};
}

// The game moves the camera one step a tick of its window. How long that tick is isn't known yet, so a
// step here is a 60th of a second.
void PetLookDialog::moveCamera(ts2::ui::Screen& screen) {
    constexpr float kTurnStep = 0.03f, kZoomStep = 0.03f, kNearest = 0.4f, kFurthest = 0.8f;
    constexpr std::uint64_t kStepNs = 1'000'000'000 / 60, kMostSteps = 6;
    const auto held = [&](std::uint32_t id) {
        const int button = screen.find(root_, id);
        return button >= 0 && screen.held(button);
    };
    const float turn = static_cast<float>(held(kTurnLeft)) - static_cast<float>(held(kTurnRight));
    const float zoom = static_cast<float>(held(kZoomOut)) - static_cast<float>(held(kZoomIn));
    if (turn == 0 && zoom == 0) {
        heldSince_.reset();
        return;
    }
    const std::uint64_t now = ts2::platform::ticksNs();
    if (!heldSince_) {
        heldSince_ = now - kStepNs;
    }
    const std::uint64_t steps = (now - *heldSince_) / kStepNs;
    if (steps == 0) {
        return;
    }
    heldSince_ = *heldSince_ + steps * kStepNs;
    const float moved = static_cast<float>(std::min(steps, kMostSteps));
    turn_ += turn * kTurnStep * moved;
    if (zoom != 0) {
        zoom_ = std::clamp(zoom_ + zoom * kZoomStep * moved, kNearest, kFurthest);
    }
    moved_ = true;
}

// The pet is built anew for a changed marking strength only once its bar is let go.
void PetLookDialog::update(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    collars_.tick(screen);
    const std::uint64_t now = ts2::platform::ticksNs() / 1'000'000;
    if (layerBar_.tick(screen, now)) {
        firstLayer_ = lastFirstLayer() - std::min(lastFirstLayer(), static_cast<std::size_t>(layerBar_.value()));
        showLayers(screen);
    }
    amountBar_.tick(screen, now);
    if (page_ == Page::Layers && picked_ > 0 && picked_ < layers_.size() && !amountBar_.holdsMouse()) {
        const auto amount = static_cast<std::uint32_t>(std::clamp(amountBar_.value(), 0, kMostAmount));
        if (amount != layers_[picked_].amount) {
            layers_[picked_].amount = amount;
            ts2::sim::setCoatMarks(source_.look, layers_);
            lookChanged();
        }
    }
    moveCamera(screen);
    if (moved_) {
        showView(screen);
    }
}

void PetLookDialog::showView(ts2::ui::Screen& screen) {
    moved_ = false;
    const int view = root_ >= 0 ? screen.find(root_, kView) : -1;
    if (view < 0 || !source_.petView || screen.width(view) <= 0 || screen.height(view) <= 0) {
        return;
    }
    if (auto picture = source_.petView(source_.look, static_cast<unsigned>(screen.width(view)), static_cast<unsigned>(screen.height(view)), turn_, zoom_)) {
        screen.setImage(view, std::move(*picture), true);
    }
}

} // namespace app
