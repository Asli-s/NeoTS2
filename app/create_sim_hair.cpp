#include "create_sim_hair.hpp"

#include <array>
#include <utility>

namespace app {

namespace {

// The part windows in the buttons' order: hair, brow, eyes, nose, mouth, jaw, full face.
constexpr std::uint32_t kFirstPartButton = 0x4CB80000;
constexpr std::array<std::uint32_t, 7> kPartWindows{0x6CB8A784, 0x8CB8A7A5, 0xACB8A7BB, 0x2CB8A844, 0x4CB8A856, 0x4CB8A868, 0xED2A53C1};
constexpr std::uint32_t kSliders = 0x4CA50588, kPresets = 0xACB8A9AE, kEyeColours = 0xACB8A9AF;
constexpr std::size_t kEyesPart = 2;
constexpr std::uint32_t kEyeKind = 3;
const OverlayRows::Kinds kEyeRow[] = {{kEyeColours, {kEyeKind}, {}, true}};

} // namespace

void CreateSimHair::attach(ts2::ui::Screen& screen, int page) {
    page_ = page;
    if (page_ < 0) {
        return;
    }
    hair_.attach(screen, page_, std::array<std::uint32_t, 2>{0xCA200405, 0xCA200400});
    for (std::size_t i = 1; i < kPartWindows.size(); ++i) {
        const int part = screen.find(page_, kPartWindows[i]);
        faces_[i - 1].attach(screen, part >= 0 ? screen.find(part, kSliders) : -1);
        presets_[i - 1].attach(screen, part >= 0 ? screen.find(part, kPresets) : -1);
    }
    eyes_.attach(screen, screen.find(page_, kPartWindows[kEyesPart]), kEyeRow, OverlayRows::kCreateSimBar);
    showPart(screen, 0);
}

void CreateSimHair::showPart(ts2::ui::Screen& screen, std::size_t part) {
    part_ = part;
    for (std::size_t i = 0; i < kPartWindows.size(); ++i) {
        const int button = screen.find(page_, kFirstPartButton + static_cast<std::uint32_t>(i));
        screen.setEnabled(button, true);
        screen.setChecked(button, i == part);
        screen.setVisible(screen.find(page_, kPartWindows[i]), i == part);
    }
}

FacePresetComponent* CreateSimHair::facePresets() {
    return page_ >= 0 && part_ > 0 && presets_[part_ - 1].attached() ? &presets_[part_ - 1] : nullptr;
}

FaceSliderComponent* CreateSimHair::faceSliders() {
    return page_ >= 0 && part_ > 0 && faces_[part_ - 1].attached() ? &faces_[part_ - 1] : nullptr;
}

bool CreateSimHair::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (page_ < 0 || !screen.visible(page_)) {
        return false;
    }
    if (part_ == 0 && hair_.mouseEvent(screen, e, x, y)) {
        return true;
    }
    if (part_ == kEyesPart && eyes_.mouseEvent(screen, e, x, y)) {
        return true;
    }
    if (auto* presets = facePresets(); presets != nullptr && presets->mouseEvent(e, x, y)) {
        return true;
    }
    auto* sliders = faceSliders();
    if (sliders == nullptr) {
        return false;
    }
    const bool held = sliders->mouseEvent(e, x, y);
    if (auto moved = sliders->takeMoved()) {
        dragged_ = moved;
        faceDrag_ = std::move(moved);
    }
    // A drag makes one change, as it is let go.
    if (sliders->takeReleased()) {
        faceChange_ = std::exchange(dragged_, std::nullopt);
        faceDrag_.reset();
    }
    return held;
}

void CreateSimHair::tick(ts2::ui::Screen& screen) {
    if (page_ < 0) {
        return;
    }
    hair_.tick(screen);
    eyes_.tick(screen);
    if (auto* presets = facePresets()) {
        presets->tick();
    }
}

void CreateSimHair::detach() {
    page_ = -1;
    hair_.clear();
    eyes_.clear();
    eyeColour_.reset();
    for (auto& face : faces_) {
        face.clear();
    }
    for (auto& presets : presets_) {
        presets.clear();
    }
    presetPick_.reset();
    faceChange_.reset();
    waiting_.reset();
    outfitShown_.reset();
}

void CreateSimHair::setHairs(ts2::ui::Screen& screen, const std::string& tone, const ts2::scene::HairSlots& slots,
                             HairComponent::Source source) {
    if (page_ < 0) {
        return;
    }
    if (screen.visible(page_)) {
        waiting_.reset();
        hair_.setHairs(screen, tone, slots, std::move(source));
    } else {
        waiting_ = Waiting{tone, slots, std::move(source)};
    }
}

void CreateSimHair::setEyes(ts2::ui::Screen& screen, OverlayRows::Source source, std::vector<std::string> worn, std::string faceTone,
                            bool rebuild) {
    if (page_ < 0) {
        return;
    }
    if (rebuild) {
        eyes_.setSource(std::move(source), std::move(worn), std::move(faceTone));
    }
    eyes_.fill(screen, 0);
}

std::optional<std::string> CreateSimHair::eyeToDelete(const ts2::ui::Screen& screen, int window) {
    return page_ >= 0 && screen.visible(page_) && part_ == kEyesPart ? eyes_.toDelete(screen, window) : std::nullopt;
}

std::optional<ts2::scenegraph::Link> CreateSimHair::hairToDelete(const ts2::ui::Screen& screen, int window) const {
    return page_ >= 0 && screen.visible(page_) && part_ == 0 ? hair_.toDelete(screen, window) : std::nullopt;
}

void CreateSimHair::open(ts2::ui::Screen& screen) {
    if (page_ >= 0 && waiting_) {
        auto waiting = std::move(*waiting_);
        waiting_.reset();
        hair_.setHairs(screen, waiting.tone, waiting.slots, std::move(waiting.source));
    }
}

bool CreateSimHair::clicked(ts2::ui::Screen& screen, int window) {
    if (page_ < 0 || !screen.visible(page_)) {
        return false;
    }
    const auto id = screen.id(window);
    if (id >= kFirstPartButton && id < kFirstPartButton + kPartWindows.size() && screen.find(page_, id) == window) {
        showPart(screen, id - kFirstPartButton);
        if (part_ > 0 && leave(screen)) {
            outfitShown_ = hair_.outfit();
        }
        return part_ > 0;
    }
    if (part_ == kEyesPart) {
        if (const auto picked = eyes_.clicked(screen, window)) {
            if (*picked) {
                eyeColour_ = EyeColour{eyes_.picked(), eyes_.worn()};
            }
            return *picked;
        }
    }
    if (auto* presets = facePresets()) {
        if (auto picked = presets->clicked(screen, window)) {
            presetPick_ = std::move(picked);
            return true;
        }
    }
    if (auto* sliders = faceSliders()) {
        faceChange_ = sliders->clicked(screen, window);
        return faceChange_.has_value();
    }
    const std::uint32_t outfit = hair_.outfit();
    const auto changed = hair_.clicked(screen, window);
    if (hair_.outfit() != outfit) {
        outfitShown_ = hair_.outfit();
    }
    return changed && *changed;
}

bool CreateSimHair::leave(ts2::ui::Screen& screen) {
    const bool other = page_ >= 0 && hair_.outfit() != JewelryPage::kOutfits[0];
    if (other) {
        hair_.openEveryday(screen);
    }
    return other;
}

} // namespace app
