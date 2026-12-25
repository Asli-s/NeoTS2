#include "surgery_dialog.hpp"

#include "dialog_fills.hpp"
#include "face_edit.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x8C159286;
constexpr std::uint32_t kOk = 0xA000, kCancel = 0xA001, kSimView = 0xACB91188;
constexpr std::uint32_t kTurnLeft = 0x2CAFB772, kTurnRight = 0x4CAFB7AA, kZoomIn = 0x2D486AC2, kZoomOut = 0x2D486ACD;
constexpr std::uint32_t kSliders = 0x4CA50588, kPresets = 0xACB8A9AE;
// Each face part's button and page: full face, brow, eyes, nose, mouth, jaw.
constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 6> kParts{{{0x4CB80006, 0xED2A53C1},
                                                                         {0x4CB80001, 0x8CB8A7A5},
                                                                         {0x4CB80002, 0xACB8A7BB},
                                                                         {0x4CB80003, 0x2CB8A844},
                                                                         {0x4CB80004, 0x4CB8A856},
                                                                         {0x4CB80005, 0x4CB8A868}}};

} // namespace

bool SurgeryDialog::open(ts2::ui::Screen& screen, int width, int height, Source source, Shape start) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    source_ = std::move(source);
    face_ = std::move(start);
    for (std::size_t i = 0; i < kPartCount; ++i) {
        const int page = screen.find(root_, kParts[i].second);
        sliders_[i].attach(screen, page >= 0 ? screen.find(page, kSliders) : -1);
        presets_[i].attach(screen, page >= 0 ? screen.find(page, kPresets) : -1);
    }
    showPart(screen, 0);
    showSimView(screen);
    return true;
}

void SurgeryDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    for (std::size_t i = 0; i < kPartCount; ++i) {
        sliders_[i].clear();
        presets_[i].clear();
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    source_ = {};
    face_.reset();
    steps_.clear();
    dragged_.reset();
    turn_ = 0;
    away_ = 1;
    turnFrom_.reset();
    heldSince_.reset();
    moved_ = false;
}

void SurgeryDialog::showPart(ts2::ui::Screen& screen, std::size_t part) {
    part_ = part;
    for (std::size_t i = 0; i < kPartCount; ++i) {
        if (const int button = screen.find(root_, kParts[i].first); button >= 0) {
            screen.setChecked(button, i == part);
        }
        if (const int page = screen.find(root_, kParts[i].second); page >= 0) {
            screen.setVisible(page, i == part);
        }
    }
    fillPart(screen);
}

void SurgeryDialog::fillPart(ts2::ui::Screen& screen) {
    if (auto& sliders = sliders_[part_]; sliders.attached() && source_.sliders) {
        auto items = source_.sliders(sliders.part());
        for (auto& item : items) {
            item.value = ts2::scene::sliderValueOf(steps_, item.family);
        }
        sliders.setItems(screen, std::move(items));
    }
    if (auto& presets = presets_[part_]; presets.attached() && source_.presets) {
        std::vector<FacePresetComponent::Item> items;
        for (auto& family : source_.presets(presets.list())) {
            const float weight = presetWeight(steps_, family, presets.regions());
            items.push_back({std::move(family), weight});
        }
        presets.setItems(screen, std::move(items), [picture = source_.presetPicture, region = presets.pictureRegion()](const std::string& family) {
            return picture ? picture(family, region) : std::nullopt;
        });
    }
}

// A face that can't be made leaves the last one.
void SurgeryDialog::change(ts2::ui::Screen& screen, Steps steps) {
    if (Shape made = source_.reshaped ? source_.reshaped(steps) : nullptr) {
        face_ = std::move(made);
        steps_ = std::move(steps);
        showSimView(screen);
    }
    fillPart(screen);
}

void SurgeryDialog::slide(ts2::ui::Screen& screen, const FaceSliderComponent::Change& wanted) {
    Steps steps = steps_;
    const float delta = wanted.value - ts2::scene::sliderValueOf(steps, wanted.family);
    if (delta != 0) {
        ts2::scene::addSliderStep(steps, wanted.family, delta);
        change(screen, std::move(steps));
    } else {
        // A drag back to where it began still moved the drawn face.
        moved_ = true;
    }
}

void SurgeryDialog::pickPreset(ts2::ui::Screen& screen, const std::string& family, bool nudge) {
    Steps steps = steps_;
    if (addPresetPick(steps, family, presets_[part_].regions(), nudge)) {
        change(screen, std::move(steps));
    }
}

std::optional<bool> SurgeryDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk || id == kCancel) {
        return id == kOk;
    }
    for (std::size_t i = 0; i < kPartCount; ++i) {
        if (id == kParts[i].first) {
            showPart(screen, i);
            return std::nullopt;
        }
    }
    if (auto& presets = presets_[part_]; presets.attached()) {
        if (const auto family = presets.clicked(screen, window)) {
            pickPreset(screen, *family, false);
            return std::nullopt;
        }
    }
    if (auto& sliders = sliders_[part_]; sliders.attached()) {
        if (const auto stepped = sliders.clicked(screen, window)) {
            slide(screen, *stepped);
        }
    }
    return std::nullopt;
}

bool SurgeryDialog::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (root_ < 0 || turning()) {
        return false;
    }
    if (auto& presets = presets_[part_]; presets.attached()) {
        const bool took = presets.mouseEvent(e, x, y);
        if (const auto family = presets.takeNudge()) {
            pickPreset(screen, *family, true);
        }
        if (took) {
            return true;
        }
    }
    auto& sliders = sliders_[part_];
    if (!sliders.attached()) {
        return false;
    }
    const bool held = sliders.mouseEvent(e, x, y);
    if (auto to = sliders.takeMoved()) {
        Steps steps = steps_;
        ts2::scene::addSliderStep(steps, to->family, to->value - ts2::scene::sliderValueOf(steps, to->family));
        if (source_.drag) {
            source_.drag(steps);
            moved_ = true;
        }
        dragged_ = std::move(to);
    }
    // The Sim is built again once, as the slider is let go.
    if (sliders.takeReleased() && dragged_) {
        slide(screen, *std::exchange(dragged_, std::nullopt));
    }
    return held;
}

bool SurgeryDialog::overSimView(const ts2::ui::Screen& screen, int x, int y) const {
    const int view = root_ >= 0 ? screen.find(root_, kSimView) : -1;
    if (view < 0) {
        return false;
    }
    const auto [vx, vy] = screen.position(view);
    return x >= vx && y >= vy && x < vx + screen.width(view) && y < vy + screen.height(view);
}

void SurgeryDialog::turnTo(int x) {
    constexpr float kTurnPerUnit = 0.01f;
    if (turnFrom_ && x != *turnFrom_) {
        turn_ += static_cast<float>(x - *turnFrom_) * kTurnPerUnit;
        turnFrom_ = x;
        moved_ = true;
    }
}

std::array<int, 2> SurgeryDialog::endTurn(const ts2::ui::Screen& screen) {
    turnFrom_.reset();
    const int view = root_ >= 0 ? screen.find(root_, kSimView) : -1;
    if (view < 0) {
        return {0, 0};
    }
    const auto [vx, vy] = screen.position(view);
    return {vx + screen.width(view) / 2, vy + screen.height(view) / 2};
}

// The steps and limits are the script's kUpAxisRotationSpeedButtons, kZoomSpeed, kZoomMin and kZoomMax.
// How long the game's step is isn't known yet, so one here is a 60th of a second.
void SurgeryDialog::moveCamera(ts2::ui::Screen& screen) {
    constexpr float kTurnStep = 0.02f, kZoomStep = 0.01f, kNearest = 0.36f, kFurthest = 1.25f;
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
    const float by = static_cast<float>(std::min(steps, kMostSteps));
    turn_ += turn * kTurnStep * by;
    if (zoom != 0) {
        away_ = std::clamp(away_ + zoom * kZoomStep * by, kNearest, kFurthest);
    }
    moved_ = true;
}

void SurgeryDialog::update(ts2::ui::Screen& screen, bool swings) {
    if (root_ < 0) {
        return;
    }
    if (auto& presets = presets_[part_]; presets.attached()) {
        presets.tick();
    }
    moveCamera(screen);
    if (moved_ || swings) {
        showSimView(screen);
    }
}

void SurgeryDialog::showSimView(ts2::ui::Screen& screen) {
    moved_ = false;
    const int view = root_ >= 0 ? screen.find(root_, kSimView) : -1;
    if (view < 0 || !source_.simView || screen.width(view) <= 0 || screen.height(view) <= 0) {
        return;
    }
    if (auto picture = source_.simView(face_, static_cast<unsigned>(screen.width(view)), static_cast<unsigned>(screen.height(view)), turn_, away_)) {
        screen.setImage(view, std::move(*picture));
    }
}

} // namespace app
