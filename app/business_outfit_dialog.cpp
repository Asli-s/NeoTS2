#include "business_outfit_dialog.hpp"

#include "dialog_fills.hpp"
#include "overlay_rows.hpp"
#include "scene/business_outfit.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xABBA6500;
constexpr std::uint32_t kOk = 0xA000, kCancel = 0xA001, kAdd = 0xA002, kCreateTab = 0xA003, kSavedTab = 0xA004;
constexpr std::uint32_t kMaking = 0x00010000, kKeeping = 0x00020000;  // window ids, leakcheck: ok
constexpr std::uint32_t kHairs = 0x2CEDF326, kClothesPage = 0xCB980E84, kClothes = 0x3086DE9B;
constexpr std::uint32_t kHairButton = 0x0200000A, kFirstCategoryButton = 0x02000000, kLastCategoryButton = 0x02000009;
constexpr std::uint32_t kBin = 0xCB980E86;
constexpr std::uint32_t kSimView = 0x2CC7315A;
constexpr std::uint32_t kTurnLeft = 0x2CAFB772, kTurnRight = 0x4CAFB7AA, kZoomIn = 0x2D486AC2, kZoomOut = 0x2D486ACD;
constexpr std::array<std::uint32_t, 2> kHairBar{0xCA200405, 0xCA200400};
constexpr std::uint32_t kHair = 0x01, kTop = 0x04, kBody = 0x08, kBottom = 0x10, kEveryday = 0x01;

constexpr std::uint32_t kLiveText = 0x7F96C284, kUiText = 0x7FA7DC7C;
constexpr std::uint32_t kDeleteTitle = 0x00D80030, kDeleteText = 0x00D80031;                          // string ids, leakcheck: ok
constexpr std::uint32_t kBuilderText = 0x7F549C7F, kNothingTitle = 0x008C0004, kNothingText = 0x008C000F;  // string ids, leakcheck: ok
constexpr std::uint32_t kYesText = 0x008E0003, kNoText = 0x008E0004, kOkText = 0x008E0001;            // string ids, leakcheck: ok
constexpr std::uint32_t kYes = 1, kNo = 2, kClose = 3;

} // namespace

bool BusinessOutfitDialog::open(ts2::ui::Screen& screen, int width, int height, Source source) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    width_ = width;
    height_ = height;
    paintFills(screen, root_, kScripts, kScript);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    source_ = std::move(source);
    source_.clothes.worn = [this](std::uint32_t category, std::uint32_t part) {
        const auto it = planned_.lists.find(category << 16 | part);
        return it != planned_.lists.end() ? it->second : std::vector<ts2::scenegraph::Link>{};
    };
    planned_ = source_.start;
    category_ = ts2::scene::kWorkOutfit;
    clothes_.attach(screen, screen.find(root_, kClothesPage));
    hair_.attach(screen, root_, kHairBar);
    bin_.attach(screen, screen.find(root_, kBin), {4, 8, 0xCB980E54, 0xCA2B0260});
    if (source_.saved) {
        saved_ = source_.saved();
    }
    showTab(screen, saved_.empty() ? Tab::Hair : Tab::Saved);
    showSimView(screen);
    return true;
}

void BusinessOutfitDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    ask_.close(screen);
    clothes_.detach();
    hair_.clear();
    bin_.detach();
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    source_ = {};
    planned_ = {};
    changed_ = partsShown_ = false;
    saved_.clear();
    selected_ = 0;
    turn_ = 0;
    zoom_ = 1;
    turnFrom_.reset();
    moved_ = false;
    heldSince_.reset();
}

// The hairs and clothes draw many pictures, so they are filled in when first shown.
void BusinessOutfitDialog::showParts(ts2::ui::Screen& screen) {
    if (std::exchange(partsShown_, true)) {
        return;
    }
    const auto tone = planned_.properties.find("haircolor");
    hair_.setHairs(screen, tone != planned_.properties.end() ? tone->second : std::string(), ts2::scene::hairSlots(planned_), source_.hairs);
    clothes_.setSim(screen, source_.clothes, true);
}

void BusinessOutfitDialog::showTab(ts2::ui::Screen& screen, Tab tab) {
    tab_ = tab;
    refresh(screen);
    if (tab == Tab::Saved) {
        listSaved(screen);
    } else {
        showParts(screen);
    }
    refresh(screen);
}

void BusinessOutfitDialog::refresh(ts2::ui::Screen& screen) {
    const auto show = [&](std::uint32_t id, bool visible) { screen.setVisible(screen.find(root_, id), visible); };
    const auto check = [&](std::uint32_t id, bool checked) { screen.setChecked(screen.find(root_, id), checked); };
    show(kMaking, tab_ != Tab::Saved);
    show(kKeeping, tab_ == Tab::Saved);
    show(kHairs, tab_ == Tab::Hair);
    show(kClothes, tab_ == Tab::Clothes);
    show(kAdd, tab_ != Tab::Saved);
    screen.setEnabled(screen.find(root_, kAdd), changed_);
    screen.setEnabled(screen.find(root_, kOk), changed_ || (source_.anySaved && source_.anySaved()));
    check(kSavedTab, tab_ == Tab::Saved);
    check(kCreateTab, tab_ != Tab::Saved);
    check(kHairButton, tab_ == Tab::Hair);
    if (tab_ == Tab::Hair) {
        for (std::uint32_t id = kFirstCategoryButton; id <= kLastCategoryButton; ++id) {
            check(id, false);
        }
    }
}

void BusinessOutfitDialog::listSaved(ts2::ui::Screen& screen) {
    saved_ = source_.saved ? source_.saved() : std::vector<Saved>{};
    if (std::none_of(saved_.begin(), saved_.end(), [&](const Saved& s) { return s.number == selected_; })) {
        selected_ = 0;
    }
    CreateSimHeadBin::Source source;
    for (const Saved& s : saved_) {
        source.heads.push_back(std::to_string(s.number));
    }
    source.pictureOf = [this](std::size_t at) {
        return at < saved_.size() && source_.savedPicture ? source_.savedPicture(saved_[at]) : std::nullopt;
    };
    source.worn = [this] { return selected_ != 0 ? std::to_string(selected_) : std::string(); };
    bin_.setSim(screen, std::move(source), true);
    screen.setVisible(screen.find(root_, kDeleteCustomButton), true);
}

// The look as planned is the work outfit's, so each change is copied there from the outfit it was
// made in.
void BusinessOutfitDialog::planned(std::uint32_t parts) {
    ts2::scene::copyOutfit(planned_, category_, ts2::scene::kWorkOutfit, parts);
    changed_ = true;
}

// The hair made into a business outfit is the everyday one, so the Sim view shows that one.
void BusinessOutfitDialog::pickHair() {
    if (source_.wearHairs) {
        source_.wearHairs(planned_, hair_.hairSlots(), hair_.hairTone());
    }
    ts2::scene::copyOutfit(planned_, category_ == ts2::scene::kWorkOutfit ? kEveryday : category_, ts2::scene::kWorkOutfit, kHair);
    changed_ = true;
}

void BusinessOutfitDialog::pickSaved(std::size_t at) {
    if (at >= saved_.size()) {
        return;
    }
    selected_ = saved_[at].number;
    planned_ = ts2::scene::businessOutfitStart(std::move(planned_), ts2::scene::kWorkOutfit, &saved_[at].data);
    category_ = ts2::scene::kWorkOutfit;
    changed_ = true;
}

std::uint32_t BusinessOutfitDialog::addPlanned() {
    changed_ = false;
    return source_.add ? source_.add(planned_) : 0;
}

void BusinessOutfitDialog::askDelete(ts2::ui::Screen& screen) {
    auto& data = screen.data();
    if (selected_ == 0) {
        ask_.open(screen, width_, height_, data.text(kBuilderText, kNothingTitle), data.text(kBuilderText, kNothingText),
                  {{kClose, data.text(kUiText, kOkText)}});
        return;
    }
    ask_.open(screen, width_, height_, data.text(kLiveText, kDeleteTitle), data.text(kLiveText, kDeleteText),
              {{kYes, data.text(kUiText, kYesText)}, {kNo, data.text(kUiText, kNoText)}});
}

void BusinessOutfitDialog::deleteSelected(ts2::ui::Screen& screen) {
    if (source_.remove) {
        source_.remove(selected_);
    }
    selected_ = 0;
    planned_ = source_.start;
    category_ = ts2::scene::kWorkOutfit;
    changed_ = true;
    listSaved(screen);
}

std::optional<bool> BusinessOutfitDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    if (ask_.isOpen()) {
        if (const auto button = ask_.clicked(screen, window)) {
            ask_.close(screen);
            if (*button == kYes) {
                deleteSelected(screen);
                refresh(screen);
                showSimView(screen);
            }
        }
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    switch (id) {
    case kOk:
        if (tab_ != Tab::Saved) {
            selected_ = changed_ ? addPlanned() : 0;
        }
        return true;
    case kCancel: return false;
    case kAdd:
        selected_ = addPlanned();
        refresh(screen);
        return std::nullopt;
    case kCreateTab:
    case kHairButton: showTab(screen, Tab::Hair); return std::nullopt;
    case kSavedTab: showTab(screen, Tab::Saved); return std::nullopt;
    default: break;
    }
    if (tab_ == Tab::Saved) {
        if (id == kDeleteCustomButton) {
            askDelete(screen);
            return std::nullopt;
        }
        const auto at = bin_.clicked(screen, window);
        if (at) {
            pickSaved(*at);
            bin_.setSim(screen, {}, false);
            showSimView(screen);
        }
        refresh(screen);
        screen.setVisible(screen.find(root_, kDeleteCustomButton), true);
        return std::nullopt;
    }
    if (tab_ == Tab::Hair) {
        if (const auto hairChanged = hair_.clicked(screen, window)) {
            if (*hairChanged) {
                pickHair();
                refresh(screen);
                showSimView(screen);
            }
            return std::nullopt;
        }
    }
    const bool category = id >= kFirstCategoryButton && id <= kLastCategoryButton;
    const auto click = clothes_.clicked(screen, window);
    if (category) {
        tab_ = Tab::Clothes;
        category_ = clothes_.category();
        planned(kTop | kBody | kBottom);
    } else if (click.kind == CreateSimClothes::Click::Kind::Wear) {
        if (source_.wearPiece) {
            source_.wearPiece(planned_, click.piece, click.category, click.part);
        }
        category_ = click.category;
        planned(kTop | kBody | kBottom);
        clothes_.setSim(screen, {}, false);
    } else {
        return std::nullopt;
    }
    refresh(screen);
    showSimView(screen);
    return std::nullopt;
}

bool BusinessOutfitDialog::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (root_ < 0 || ask_.isOpen() || turning()) {
        return false;
    }
    return (tab_ == Tab::Hair && hair_.mouseEvent(screen, e, x, y)) || (tab_ == Tab::Clothes && clothes_.mouseEvent(screen, e, x, y));
}

bool BusinessOutfitDialog::overSimView(const ts2::ui::Screen& screen, int x, int y) const {
    const int view = root_ >= 0 && !ask_.isOpen() ? screen.find(root_, kSimView) : -1;
    if (view < 0) {
        return false;
    }
    const auto [vx, vy] = screen.position(view);
    return x >= vx && y >= vy && x < vx + screen.width(view) && y < vy + screen.height(view);
}

void BusinessOutfitDialog::startTurn(int x) {
    turnFrom_ = x;
}

void BusinessOutfitDialog::turnTo(int x) {
    constexpr float kTurnPerUnit = 0.01f;
    if (turnFrom_ && x != *turnFrom_) {
        turn_ += static_cast<float>(x - *turnFrom_) * kTurnPerUnit;
        turnFrom_ = x;
        moved_ = true;
    }
}

std::array<int, 2> BusinessOutfitDialog::endTurn(const ts2::ui::Screen& screen) {
    turnFrom_.reset();
    const int view = root_ >= 0 ? screen.find(root_, kSimView) : -1;
    if (view < 0) {
        return {0, 0};
    }
    const auto [vx, vy] = screen.position(view);
    return {vx + screen.width(view) / 2, vy + screen.height(view) / 2};
}

// The game moves the camera one step a tick of its window. How long that tick is isn't known yet, so a
// step here is a 60th of a second.
void BusinessOutfitDialog::moveCamera(ts2::ui::Screen& screen) {
    constexpr float kTurnStep = 0.01f, kZoomStep = 0.01f, kNearest = 0.2f, kFurthest = 1.25f;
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

void BusinessOutfitDialog::update(ts2::ui::Screen& screen, bool swings) {
    if (root_ < 0) {
        return;
    }
    hair_.tick(screen);
    clothes_.tick(screen);
    moveCamera(screen);
    if (moved_ || swings) {
        showSimView(screen);
    }
}

void BusinessOutfitDialog::showSimView(ts2::ui::Screen& screen) {
    moved_ = false;
    const int view = root_ >= 0 ? screen.find(root_, kSimView) : -1;
    if (view < 0 || !source_.simView || screen.width(view) <= 0 || screen.height(view) <= 0) {
        return;
    }
    if (auto picture = source_.simView(ts2::scene::wornOutfit(planned_, ts2::scene::kWorkOutfit), static_cast<unsigned>(screen.width(view)),
                                       static_cast<unsigned>(screen.height(view)), turn_, zoom_)) {
        screen.setImage(view, std::move(*picture), true);
    }
}

} // namespace app
