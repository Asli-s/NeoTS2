#include "create_pet_body.hpp"

namespace app {

namespace {

constexpr std::uint32_t kDogIcons = 0xCA0, kCatIcons = 0xCA1, kFirstDogIcon = 0x4CB80000, kFirstCatIcon = 0x4CB40000;
constexpr std::uint32_t kShapes = 0x713916A3, kSliders = 0xF139172C;
constexpr std::uint32_t kBodyOptions = 0x519D219A, kOverlays = 0x31391665;
constexpr std::uint32_t kBothEyes = 0xF179F443, kRightEye = 0x1179F46F, kLeftEye = 0xF179F455;

struct View {
    std::uint32_t icon;
    std::uint32_t window;
    std::int16_t camera;
    bool forCats;
    CreatePetBody::Tiles tiles = CreatePetBody::Tiles::None;
};
constexpr std::array<View, 9> kViewList{{{9, 0xED2A0009, 4, true},
                                         {3, 0xED2A0004, 4, false},
                                         {0, 0xED2A0001, 5, true},
                                         {1, 0xED2A0002, 1, true, CreatePetBody::Tiles::Eyes},
                                         {2, 0xED2A0003, 3, true},
                                         {4, 0xED2A0005, 6, true, CreatePetBody::Tiles::Ears},
                                         {5, 0xED2A0006, 7, true, CreatePetBody::Tiles::Tail},
                                         {6, 0xED2A000A, 4, false},
                                         {7, 0xED2A0008, 4, true, CreatePetBody::Tiles::Fur}}};
constexpr std::size_t kWholePet = 0, kCoatShapeView = 7;
constexpr int kCat = 3;

OverlayRows::Kinds kindsOf(CreatePetBody::Tiles tiles) {
    constexpr std::uint32_t kEars = 0, kTail = 1, kEyes = 3, kFur = 0, kFurToo = 11;
    switch (tiles) {
    case CreatePetBody::Tiles::Eyes: return {kOverlays, {kEyes}, {}, true};
    case CreatePetBody::Tiles::Ears: return {kBodyOptions, {kEars}, {}, true};
    case CreatePetBody::Tiles::Tail: return {kBodyOptions, {kTail}, {}, true};
    default: return {kOverlays, {kFur, kFurToo}, {0, 11, 12, 13, 14, 200, 201, 202, 203, 204, 205, 206, 207, 208, 209, 210}};
    }
}

std::vector<std::string> onlyWorn(const std::string& family) {
    return family.empty() ? std::vector<std::string>{} : std::vector<std::string>{family};
}

} // namespace

CreatePetBody::Tiles CreatePetBody::tilesOf(std::size_t view) {
    return kViewList[view].tiles;
}

void CreatePetBody::attach(ts2::ui::Screen& screen, int page) {
    *this = {};
    page_ = page;
    if (page_ < 0) {
        return;
    }
    for (std::size_t i = 0; i < kViewList.size(); ++i) {
        windows_[i] = screen.find(page_, kViewList[i].window);
        shapes_[i].attach(screen, screen.find(windows_[i], kShapes));
        sliders_[i].attach(screen, screen.find(windows_[i], kSliders));
        if (kViewList[i].tiles != Tiles::None) {
            rows_[i].attach(screen, windows_[i], std::array{kindsOf(kViewList[i].tiles)}, OverlayRows::kCreateSimBar);
        }
        screen.setVisible(windows_[i], false);
    }
    coatShape_.attach(screen, windows_[kCoatShapeView]);
    markIcons(screen);
}

void CreatePetBody::setSpecies(ts2::ui::Screen& screen, int species) {
    if (page_ < 0 || species_ == species) {
        return;
    }
    species_ = species;
    for (auto& shapes : shapes_) {
        shapes.forgetPictures();
    }
    const bool cat = species == kCat, changed = cat_ != cat;
    cat_ = cat;
    screen.setVisible(screen.find(page_, kDogIcons), !cat);
    screen.setVisible(screen.find(page_, kCatIcons), cat);
    if (changed && screen.visible(page_)) {
        openView(screen, cat && !kViewList[view_].forCats ? kWholePet : view_);
    } else {
        markIcons(screen);
    }
}

void CreatePetBody::markIcons(ts2::ui::Screen& screen) {
    const int icons = screen.find(page_, cat_ ? kCatIcons : kDogIcons);
    for (std::size_t i = 0; i < kViewList.size(); ++i) {
        const int icon = screen.find(icons, (cat_ ? kFirstCatIcon : kFirstDogIcon) + kViewList[i].icon);
        screen.setVisible(icon, !cat_ || kViewList[i].forCats);
        screen.setChecked(icon, i == view_);
    }
}

void CreatePetBody::openView(ts2::ui::Screen& screen, std::size_t view) {
    view_ = view;
    for (std::size_t i = 0; i < kViewList.size(); ++i) {
        screen.setVisible(windows_[i], i == view);
    }
    markIcons(screen);
    events_.push_back({ts2::sim::CreateSimEvent::PetCamera, kViewList[view].camera});
    viewOpened_ = tilesFromStart_ = eyesOver_ = true;
    keepsEye_ = false;
}

void CreatePetBody::open(ts2::ui::Screen& screen) {
    if (page_ < 0) {
        return;
    }
    events_.push_back({ts2::sim::CreateSimEvent::EditFace});
    openView(screen, kWholePet);
}

void CreatePetBody::leave() {
    events_.push_back({ts2::sim::CreateSimEvent::DoneEditFace});
    dragged_.reset();
    left_ = true;
}

void CreatePetBody::forget() {
    events_.clear();
    pick_.reset();
    change_.reset();
    eyesPicked_.reset();
    tilesPicked_.reset();
    coatShape_.takeChange();
    viewOpened_ = left_ = false;
}

void CreatePetBody::setTileSources(TileSources sources) {
    for (std::size_t i = 0; i < kViewList.size(); ++i) {
        if (const Tiles tiles = kViewList[i].tiles; tiles != Tiles::None) {
            rows_[i].setSource(std::move(sources[static_cast<std::size_t>(tiles) - 1]), {}, {});
            rows_[i].forgetPictures();
        }
    }
}

void CreatePetBody::showTiles(ts2::ui::Screen& screen, std::vector<std::string> worn) {
    auto& row = rows_[view_];
    row.setWorn(std::move(worn));
    row.relist(!std::exchange(tilesFromStart_, false));
    row.fill(screen, 0);
}

void CreatePetBody::showEyes(ts2::ui::Screen& screen, const ts2::sim::PetEyes& eyes) {
    eyes_ = eyes;
    keepsEye_ = false;
    if (std::exchange(eyesOver_, false)) {
        eye_ = eyes_.left.empty() ? Eye::Both : Eye::Right;
    }
    markEyes(screen);
}

void CreatePetBody::markEyes(ts2::ui::Screen& screen) {
    const int row = screen.find(windows_[view_], kOverlays);
    screen.setChecked(screen.find(row, kBothEyes), eye_ == Eye::Both);
    screen.setChecked(screen.find(row, kLeftEye), eye_ == Eye::Left);
    screen.setChecked(screen.find(row, kRightEye), eye_ == Eye::Right);
    showTiles(screen, onlyWorn(eye_ == Eye::Left ? eyes_.left : eyes_.right));
}

void CreatePetBody::pickEye(ts2::ui::Screen& screen, Eye eye) {
    if (eye_ != eye) {
        eye_ = eye;
        if (eyes_.left.empty() == (eye != Eye::Both)) {
            eyes_.left = eye == Eye::Both ? std::string() : eyes_.right;
            eyesPicked_ = eyes_;
            keepsEye_ = true;
        }
    }
    markEyes(screen);
}

void CreatePetBody::showCoatShape(ts2::ui::Screen& screen, const ts2::sim::CoatShape& shape) {
    if (view_ == kCoatShapeView) {
        coatShape_.show(screen, shape);
    }
}

void CreatePetBody::clickedTiles(ts2::ui::Screen& screen, int window) {
    if (tiles() == Tiles::Eyes) {
        switch (screen.id(window)) {
        case kBothEyes: pickEye(screen, Eye::Both); return;
        case kLeftEye: pickEye(screen, Eye::Left); return;
        case kRightEye: pickEye(screen, Eye::Right); return;
        default: break;
        }
    }
    auto& row = rows_[view_];
    if (!row.clicked(screen, window).value_or(false)) {
        return;
    }
    if (tiles() == Tiles::Eyes) {
        (eye_ == Eye::Left ? eyes_.left : eyes_.right) = row.picked();
        eyesPicked_ = eyes_;
        keepsEye_ = true;
    } else {
        tilesPicked_ = {tiles(), row.worn()};
    }
}

FacePresetComponent* CreatePetBody::shapes() {
    return page_ >= 0 && shapes_[view_].attached() ? &shapes_[view_] : nullptr;
}

FaceSliderComponent* CreatePetBody::sliders() {
    return page_ >= 0 && sliders_[view_].attached() ? &sliders_[view_] : nullptr;
}

bool CreatePetBody::clicked(ts2::ui::Screen& screen, int window) {
    if (!isOpen(screen)) {
        return false;
    }
    const std::uint32_t icon = screen.id(window) - (cat_ ? kFirstCatIcon : kFirstDogIcon);
    for (std::size_t i = 0; i < kViewList.size(); ++i) {
        if (kViewList[i].icon == icon) {
            openView(screen, i);
            return true;
        }
    }
    if (auto* shown = shapes()) {
        if (auto family = shown->clicked(screen, window)) {
            pick_ = Pick{std::move(*family), false};
            return true;
        }
    }
    if (auto* shown = sliders()) {
        change_ = shown->clicked(screen, window);
    }
    if (tiles() != Tiles::None) {
        clickedTiles(screen, window);
    } else if (view_ == kCoatShapeView) {
        coatShape_.clicked(screen, window);
    }
    return true;
}

bool CreatePetBody::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (!isOpen(screen)) {
        return false;
    }
    if (auto* shown = shapes(); shown != nullptr && shown->mouseEvent(e, x, y)) {
        if (auto family = shown->takeNudge()) {
            pick_ = Pick{std::move(*family), true};
        }
        return true;
    }
    if (tiles() != Tiles::None && rows_[view_].mouseEvent(screen, e, x, y)) {
        return true;
    }
    if (view_ == kCoatShapeView) {
        return coatShape_.mouseEvent(screen, e, x, y);
    }
    auto* shown = sliders();
    if (shown == nullptr) {
        return false;
    }
    const bool held = shown->mouseEvent(e, x, y);
    if (auto moved = shown->takeMoved()) {
        dragged_ = std::move(moved);
    }
    if (shown->takeReleased()) {
        change_ = std::exchange(dragged_, std::nullopt);
    }
    return held;
}

void CreatePetBody::tick(ts2::ui::Screen& screen) {
    if (tiles() != Tiles::None && isOpen(screen)) {
        rows_[view_].tick(screen);
    }
    if (auto* shown = shapes()) {
        shown->tick();
    }
}

} // namespace app
