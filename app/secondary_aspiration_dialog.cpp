#include "secondary_aspiration_dialog.hpp"

#include "content/ui_meters.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x0BB40007;
constexpr std::uint32_t kImages = 0x499DB772, kShapeImage = 0xABBA5140;
constexpr std::uint32_t kQuestion = 0x2D9B8E78, kAccept = 0xA000, kCancel = 0xA001;
// The portrait holder: the portrait and its shadow, both cut to the holder's round picture. The
// shadow is moved 25 and 5 portrait pixels (the holder's kShadowOffsetX and kShadowOffsetY).
constexpr std::uint32_t kPortraitHolder = 0x2D9C8C9E, kPortrait = 1, kShadow = 2, kPortraitShape = 0xA1230005;
constexpr int kShadowX = 25, kShadowY = 5;
// The panel sliding out of the clip window: its background, title, description and the lifetime
// wants' box with its icon area.
constexpr std::uint32_t kClip = 0x2000, kPanel = 0x0DA39A45, kPanelBackground = 1, kPanelTitle = 0x4D9B8E8F, kDescription = 0xCDA394CA;
constexpr std::uint32_t kWants = 0xCDA395BB, kWantArea = 0x1006;
// The wants box lists its wants as the game's thumbnail lists do: four columns and two rows (its
// kCollapsedColumns and kCollapsedRows), a pixel across and 3 down between items (its
// kCollapsedThumbMarginX and Y), centred across.
constexpr int kWantColumns = 4, kWantRows = 2, kWantMarginX = 1, kWantMarginY = 3;
// A want's item (UI script 0x49065095): the want or fear background, the burst behind a Power want,
// the icon cut to its window's picture and the badge.
constexpr std::uint32_t kWantIconShape = 0x000B2011;
constexpr std::uint32_t kWantItem = 0x49065095, kWantBackground = 1, kFearBackground = 2, kPowerBurst = 3, kWantIcon = 4, kWantBadge = 5;
// The three benefits a pick opens: their pictures and their buttons.
constexpr std::uint32_t kBenefitPictures[] = {0x8003, 0x9003, 0xA003}, kBenefitButtons[] = {0x8002, 0x9002, 0xA002};
// The aspiration buttons are 0x0CDC0000 + n for flag 1 << (n - 1).
constexpr std::uint32_t kAspirationButton = 0x0CDC0000;
constexpr int kAspirationButtons = 9;
constexpr int kRomance = 1, kFamily = 2, kGrowUp = 0x40, kPleasure = 0x80;

int highestBit(int flags) {
    for (int bit = 8; bit >= 0; --bit) {
        if ((flags & (1 << bit)) != 0) {
            return bit;
        }
    }
    return -1;
}

// The button window of an aspiration flag's button: the shown one, as a hidden twin can share its id.
int aspirationButton(ts2::ui::Screen& screen, int root, int n) {
    const std::uint32_t id = kAspirationButton + static_cast<std::uint32_t>(n);
    int hidden = -1;
    const std::function<int(int)> search = [&](int window) -> int {
        for (const int child : screen.children(window)) {
            if (screen.id(child) == id) {
                if (screen.visible(child)) {
                    return child;
                }
                hidden = hidden < 0 ? child : hidden;
            }
            if (const int found = search(child); found >= 0) {
                return found;
            }
        }
        return -1;
    };
    const int shown = search(root);
    return shown >= 0 ? shown : hidden;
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
    // The portrait and its shadow, cut to their windows' pictures.
    const int holder = screen.find(root_, kPortraitHolder);
    const int portrait = screen.find(holder, kPortrait), shadow = screen.find(holder, kShadow);
    screen.setVisible(holder, inputs_.portrait.has_value());
    if (inputs_.portrait) {
        const auto mask = screen.data().image(kImages, kPortraitShape);
        const auto cut = [&](const ts2::tga::Pixels& picture) { return mask ? ts2::ui::cutToShape(picture, *mask, screen.uiSize()) : picture; };
        // The Sim's drawn portrait, the one the live panel shows, is scaled whole to its round picture
        // and cut to it.
        screen.setImage(portrait, mask ? ts2::content::masked(ts2::content::cubicScaled(*inputs_.portrait, mask->width, mask->height), *mask)
                                       : *inputs_.portrait);
        const auto silhouette = ts2::content::portraitSilhouette(*inputs_.portrait);
        screen.setVisible(shadow, silhouette.width > 0);
        if (silhouette.width > 0) {
            screen.setImage(shadow, cut(ts2::content::placed(silhouette, silhouette.width, silhouette.height, kShadowX, kShadowY)));
        }
    }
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
    rootWidth_ = screen.width(root_);
    panel_ = Panel::In;
    panelX_ = panelTarget_ = 0;
    lastTick_ = std::chrono::steady_clock::now();
    screen.move(root_, (width - rootWidth_) / 2, (height - screen.height(root_)) / 2);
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
    wantItems_.clear();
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

void SecondaryAspirationDialog::fillPanel(ts2::ui::Screen& screen) {
    const int panel = screen.find(root_, kPanel);
    if (panel < 0) {
        return;
    }
    const auto it = inputs_.descriptions.find(inputs_.secondary);
    const auto& [title, text] = it != inputs_.descriptions.end() ? it->second : std::pair<std::string, std::string>{};
    // Stacked from the top: the title, the description fitted to its text, then the wants.
    const int titleWindow = screen.find(panel, kPanelTitle);
    screen.setText(titleWindow, title);
    int y = screen.y(titleWindow) + screen.height(titleWindow);
    const int description = screen.find(panel, kDescription);
    screen.move(description, screen.x(description), y);
    screen.setWrapped(description, true);
    screen.setText(description, text);
    screen.fitHeightToText(description);
    y = screen.y(description) + screen.height(description);
    const int wants = screen.find(panel, kWants);
    const int room = screen.height(panel) - (screen.y(wants) + screen.height(wants));
    screen.move(wants, screen.x(wants), y);
    y = screen.y(wants) + screen.height(wants);
    for (const int item : wantItems_) {
        screen.remove(item);
    }
    wantItems_.clear();
    const int area = screen.find(wants, kWantArea);
    const auto list = inputs_.wants.find(inputs_.secondary);
    if (area >= 0 && list != inputs_.wants.end()) {
        int stepX = 0, stepY = 0, left = 0;
        for (std::size_t i = 0; i < list->second.size() && i < static_cast<std::size_t>(kWantColumns * kWantRows); ++i) {
            const auto& want = list->second[i];
            const int item = screen.load(kScripts, kWantItem, 0, 0, area);
            if (item < 0) {
                break;
            }
            if (stepX == 0) {
                stepX = screen.width(item) + kWantMarginX;
                stepY = screen.height(item) + kWantMarginY;
                left = std::max(0, (screen.width(area) - kWantColumns * stepX + kWantMarginX) / 2);
            }
            const int column = static_cast<int>(i) % kWantColumns, row = static_cast<int>(i) / kWantColumns;
            screen.move(item, left + column * stepX, row * stepY);
            screen.setVisible(screen.find(item, kWantBackground), !want.fear);
            screen.setVisible(screen.find(item, kFearBackground), want.fear);
            screen.setVisible(screen.find(item, kPowerBurst), want.power);
            const int icon = screen.find(item, kWantIcon), badge = screen.find(item, kWantBadge);
            const auto picture = want.icon != 0 ? screen.data().image(kImages, want.icon) : std::nullopt;
            screen.setVisible(icon, picture.has_value());
            if (picture) {
                // The icon is cut to its window's own picture, which is its size.
                const auto shape = screen.data().image(kImages, kWantIconShape);
                screen.setImage(icon, shape ? ts2::content::masked(*picture, *shape) : *picture);
            }
            const auto badgePicture = want.badge != 0 ? screen.data().image(kImages, want.badge) : std::nullopt;
            screen.setVisible(badge, badgePicture.has_value());
            if (badgePicture) {
                screen.setImage(badge, *badgePicture);
            }
            wantItems_.push_back(item);
        }
    }
    // The panel keeps its room under the wants, its background is as high, and the clip grows to
    // hold it.
    const int height = y + room;
    screen.resize(panel, screen.width(panel), height);
    const int background = screen.find(panel, kPanelBackground);
    screen.resize(background, screen.width(background), height);
    const int clip = screen.find(root_, kClip);
    if (screen.height(clip) < screen.y(panel) + height) {
        screen.resize(clip, screen.width(clip), screen.y(panel) + height);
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
    const std::uint32_t id = screen.id(window);
    if (id <= kAspirationButton || id > kAspirationButton + kAspirationButtons) {
        return false;
    }
    const int n = static_cast<int>(id - kAspirationButton);
    const int flag = 1 << (n - 1);
    // Clicking the primary or the picked aspiration slides the panel in or out. Another one is
    // picked and the panel is filled for it.
    if (flag == inputs_.primary || flag == inputs_.secondary) {
        panel_ = panel_ == Panel::Out ? Panel::In : Panel::Out;
    } else {
        inputs_.secondary = flag;
        panel_ = Panel::Fill;
    }
    for (int other = 1; other <= kAspirationButtons; ++other) {
        if (const int button = aspirationButton(screen, root_, other); button >= 0) {
            screen.setChecked(button, other == n);
        }
    }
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
    if (root_ < 0) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    const float dt = std::chrono::duration<float, std::milli>(now - lastTick_).count();
    lastTick_ = now;
    const int clip = screen.find(root_, kClip), panel = screen.find(root_, kPanel);
    if (inputs_.primary == 0 || clip < 0 || panel < 0) {
        return;
    }
    if (panel_ == Panel::Fill) {
        fillPanel(screen);
        panel_ = Panel::Out;
    }
    panelTarget_ = panel_ == Panel::Out ? static_cast<float>(screen.width(clip) - screen.width(panel)) : 0.0f;
    // Each frame the panel moves a part of the way left, at least a pixel, and stops on the spot.
    const float diff = panelTarget_ - panelX_;
    const float step = dt * diff * 0.02f / 4;
    if (step * step < 1) {
        panelX_ = diff * diff <= 1 ? panelTarget_ : panelX_ + (diff > 0 ? 1.0f : -1.0f);
    } else {
        panelX_ = diff * diff < step * step ? panelTarget_ : panelX_ + step;
    }
    const int x = static_cast<int>(std::lround(panelX_));
    if (x != screen.x(panel)) {
        screen.move(panel, x, screen.y(panel));
        // The dialog grows to the right to hold the panel.
        const int right = screen.x(clip) + x + screen.width(panel);
        screen.resize(root_, std::max(rootWidth_, right), screen.height(root_));
    }
}

} // namespace app
