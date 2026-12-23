#include "aspiration_panel.hpp"

#include "content/ui_meters.hpp"
#include "ui/edge_upscale.hpp"

#include <functional>

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772;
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
// The aspiration buttons are 0x0CDC0000 + n for flag 1 << (n - 1).
constexpr std::uint32_t kAspirationButton = 0x0CDC0000;

} // namespace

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

int aspirationOfButton(ts2::ui::Screen& screen, int window) {
    const std::uint32_t id = screen.id(window);
    return id > kAspirationButton && id <= kAspirationButton + kAspirationButtons ? 1 << (id - kAspirationButton - 1) : 0;
}

void checkAspiration(ts2::ui::Screen& screen, int root, int flag) {
    for (int n = 1; n <= kAspirationButtons; ++n) {
        if (const int button = aspirationButton(screen, root, n); button >= 0) {
            screen.setChecked(button, flag == 1 << (n - 1));
        }
    }
}

void showAspirationPortrait(ts2::ui::Screen& screen, int root, const ts2::tga::Pixels* picture) {
    showPortrait(screen, screen.find(root, kPortraitHolder), kPortraitShape, picture);
}

void showPortrait(ts2::ui::Screen& screen, int holder, std::uint32_t shape, const ts2::tga::Pixels* picture) {
    const int portrait = screen.find(holder, kPortrait), shadow = screen.find(holder, kShadow);
    screen.setVisible(holder, picture != nullptr);
    if (picture == nullptr) {
        return;
    }
    const auto mask = screen.data().image(kImages, shape);
    // The Sim's drawn portrait, the one the live panel shows, is scaled whole to its round picture
    // and cut to it.
    screen.setImage(portrait, mask ? ts2::content::masked(ts2::content::cubicScaled(*picture, mask->width, mask->height), *mask) : *picture);
    const auto silhouette = ts2::content::portraitSilhouette(*picture);
    screen.setVisible(shadow, silhouette.width > 0);
    if (silhouette.width > 0) {
        const auto placed = ts2::content::placed(silhouette, silhouette.width, silhouette.height, kShadowX, kShadowY);
        screen.setImage(shadow, mask ? ts2::ui::cutToShape(placed, *mask, screen.uiSize()) : placed);
    }
}

void AspirationPanel::attach(ts2::ui::Screen& screen, int root, AspirationLists lists) {
    root_ = root;
    lists_ = std::move(lists);
    stale_ = false;
    slide_.attach(screen, root, kClip, kPanel);
}

void AspirationPanel::detach() {
    root_ = -1;
    slide_.detach();
    items_.clear();
    lists_ = {};
}

void AspirationPanel::show(int flag) {
    flag_ = flag;
    stale_ = true;
}

void AspirationPanel::fill(ts2::ui::Screen& screen, int flag) {
    flag_ = flag;
    const int panel = screen.find(root_, kPanel);
    if (panel < 0) {
        return;
    }
    const auto it = lists_.descriptions.find(flag);
    const auto& [title, text] = it != lists_.descriptions.end() ? it->second : std::pair<std::string, std::string>{};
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
    for (const int item : items_) {
        screen.remove(item);
    }
    items_.clear();
    const int area = screen.find(wants, kWantArea);
    const auto list = lists_.wants.find(flag);
    if (area >= 0 && list != lists_.wants.end()) {
        showLifetimeWants(screen, area, list->second, kWantColumns, kWantRows, kWantMarginX, kWantMarginY, items_);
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

void AspirationPanel::tick(ts2::ui::Screen& screen) {
    if (stale_) {
        fill(screen, flag_);
        slide_.slideOut();
        stale_ = false;
    }
    slide_.tick(screen);
}

} // namespace app
