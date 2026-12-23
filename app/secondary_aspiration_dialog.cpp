#include "secondary_aspiration_dialog.hpp"

#include "ui/edge_upscale.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x0BB40007;
constexpr std::uint32_t kImages = 0x499DB772, kShapeImage = 0xABBA5140;
constexpr std::uint32_t kQuestion = 0x2D9B8E78, kAccept = 0xA000, kCancel = 0xA001;
// The three benefits a pick opens: their pictures and their buttons.
constexpr std::uint32_t kBenefitPictures[] = {0x8003, 0x9003, 0xA003}, kBenefitButtons[] = {0x8002, 0x9002, 0xA002};
constexpr int kRomance = 1, kFamily = 2, kGrowUp = 0x40, kPleasure = 0x80;

int highestBit(int flags) {
    for (int bit = 8; bit >= 0; --bit) {
        if ((flags & (1 << bit)) != 0) {
            return bit;
        }
    }
    return -1;
}

// Cancel shares its id with the third benefit's holder: it is the button with that id.
int cancelButton(ts2::ui::Screen& screen, int root) {
    for (const int child : screen.children(root)) {
        if (screen.id(child) == kCancel && screen.children(child).empty()) {
            return child;
        }
    }
    return screen.find(root, kCancel);
}

} // namespace

bool SecondaryAspirationDialog::open(ts2::ui::Screen& screen, int width, int height, Inputs inputs,
                                     const std::function<const ts2::tga::Pixels*(int)>& pictureOf) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    inputs_ = std::move(inputs);
    pictureOf_ = pictureOf;
    shape_ = screen.data().image(kImages, kShapeImage).value_or(ts2::tga::Pixels{});
    screen.setText(screen.find(root_, kQuestion), inputs_.question);
    showAspirationPortrait(screen, root_, inputs_.portrait ? &*inputs_.portrait : nullptr);
    // The primary aspiration's button can't be picked, nor the ones the Sim isn't allowed.
    if (inputs_.primary != 0) {
        for (int n = 1; n <= kAspirationButtons; ++n) {
            const int button = aspirationButton(screen, root_, n);
            if (button < 0) {
                continue;
            }
            const int flag = 1 << (n - 1);
            bool enabled = flag != inputs_.primary;
            if (flag == kRomance || flag == kFamily) {
                enabled = enabled && !inputs_.romanceFamilyBlocked;
            } else if (flag == kPleasure) {
                enabled = enabled && !inputs_.romanceFamilyBlocked && inputs_.pleasureAvailable;
            }
            screen.setEnabled(button, enabled);
            screen.setChecked(button, flag == inputs_.secondary);
        }
    }
    panel_.attach(screen, root_, std::move(inputs_.lists));
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    popup_.attach(screen);
    showPick(screen);
    return true;
}

void SecondaryAspirationDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    popup_.remove(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    panel_.detach();
    pictureOf_ = nullptr;
}

int SecondaryAspirationDialog::benefitIndex(int n) const {
    const int entry = highestBit(inputs_.secondary) + 2;
    const int group = entry >= 2 && static_cast<std::size_t>(entry) < inputs_.translation.size() ? inputs_.translation[static_cast<std::size_t>(entry)] : 0;
    return group * 4 + n;
}

// Accept needs a pick other than Grow Up, and the three benefits show only with a pick.
void SecondaryAspirationDialog::showPick(ts2::ui::Screen& screen) {
    screen.setEnabled(screen.find(root_, kAccept), inputs_.secondary > 0 && inputs_.secondary != kGrowUp);
    if (inputs_.secondary <= 0) {
        return;
    }
    for (int n = 1; n <= 3; ++n) {
        const int window = screen.find(root_, kBenefitPictures[n - 1]);
        if (const ts2::tga::Pixels* picture = pictureOf_ ? pictureOf_(benefitIndex(n)) : nullptr) {
            screen.setImage(window, shape_.width != 0 ? ts2::ui::cutToShape(*picture, shape_, screen.uiSize()) : *picture);
        }
    }
}

bool SecondaryAspirationDialog::clicked(ts2::ui::Screen& screen, int window, bool& accepted) {
    if (root_ < 0) {
        return false;
    }
    if (window == screen.find(root_, kAccept) || window == cancelButton(screen, root_)) {
        accepted = window == screen.find(root_, kAccept);
        return true;
    }
    const int flag = aspirationOfButton(screen, window);
    if (flag == 0) {
        return false;
    }
    // Clicking the primary or the picked aspiration slides the panel in or out. Another one is
    // picked and the panel is filled for it.
    if (flag == inputs_.primary || flag == inputs_.secondary) {
        panel_.toggle();
    } else {
        inputs_.secondary = flag;
        panel_.show(flag);
    }
    checkAspiration(screen, root_, flag);
    showPick(screen);
    return false;
}

void SecondaryAspirationDialog::mouseAt(ts2::ui::Screen& screen, int x, int y) {
    if (root_ < 0) {
        return;
    }
    const int under = screen.mouseWindow(x, y);
    int button = -1, n = 0;
    for (int i = 0; i < 3 && button < 0; ++i) {
        const int w = screen.find(root_, kBenefitButtons[i]);
        for (int u = under; u >= 0 && button < 0; u = screen.parent(u)) {
            if (u == w) {
                button = w;
                n = i + 1;
            }
        }
    }
    if (button == popup_.button()) {
        return;
    }
    popup_.hide();
    // The benefits show their popups only once an aspiration is picked.
    if (button < 0 || inputs_.secondary <= 0) {
        return;
    }
    const int index = benefitIndex(n);
    const std::string line = index >= 1 && static_cast<std::size_t>(index) <= inputs_.benefits.size() ? inputs_.benefits[static_cast<std::size_t>(index - 1)] : "";
    popup_.show(screen, button, line, pictureOf_ ? pictureOf_(index) : nullptr, shape_);
}

void SecondaryAspirationDialog::tick(ts2::ui::Screen& screen) {
    popup_.tick();
    if (root_ >= 0 && inputs_.primary != 0) {
        panel_.tick(screen);
    }
}

} // namespace app
