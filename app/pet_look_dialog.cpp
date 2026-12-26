#include "pet_look_dialog.hpp"

#include "dialog_fills.hpp"
#include "plan_outfit_dialog.hpp"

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

constexpr std::uint32_t kNoCollars = 0xAA;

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
    layers_.attach(screen, screen.find(root_, kPages[1]));
    layers_.setSource(screen, {source_.overlays, source_.nameOf}, source_.species);
    layers_.setLook(source_.look, false);
    collars_.attach(screen, root_, std::array{OverlayRows::Kinds{kPages[2], {5}, {1}}}, OverlayRows::kCreateSimBar);
    collars_.setSource(source_.overlays, catalogFamilies(ts2::sim::collars(source_.look)), {});
    collars_.fill(screen, 0);

    screen.setVisible(screen.find(screen.find(root_, kPages[2]), kNoCollars),
                      !collars_.offers({5}, {1}));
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
        layers_.show(screen);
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

void PetLookDialog::lookChanged() {
    changed_ = moved_ = true;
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
    layers_.setLook(source_.look, false);
    lookChanged();
    showCoats(screen);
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
            ts2::sim::setCollars(source_.look, dashedGuids(collars_.worn()));
            layers_.setLook(source_.look, true);
            lookChanged();
        }
    } else if (layers_.clicked(screen, window)) {
        source_.look = layers_.look();
        lookChanged();
    }
    return std::nullopt;
}

bool PetLookDialog::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (root_ < 0 || turning()) {
        return false;
    }
    return page_ == Page::Collars ? collars_.mouseEvent(screen, e, x, y) : page_ == Page::Layers && layers_.mouseEvent(screen, e, x, y);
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

void PetLookDialog::update(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    collars_.tick(screen);
    if (layers_.tick(screen)) {
        source_.look = layers_.look();
        lookChanged();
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
