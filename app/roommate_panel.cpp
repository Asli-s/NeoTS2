#include "roommate_panel.hpp"

#include "content/ui_meters.hpp"

#include <cstdint>

namespace app {

namespace {

constexpr std::uint32_t kBackgroundOpen = 0xA001, kBackgroundClosed = 0xA002;
constexpr std::uint32_t kScale = 0x14C80F8A;
constexpr int kNeedles = 11;
constexpr std::uint32_t kPopupScript = 0xC11F0010, kPopupText = 0x4000, kPopupAnchor = 0x1007;

} // namespace

void RoommatePanel::attach(ts2::ui::Screen& screen, int content) {
    screen_ = &screen;
    content_ = content;
    needle_ = -1;
    popup_ = HoverPopup{};
    popup_.attach(screen, content, kPopupScript, kPopupText);
    popup_.setPlace(0, kPopupAnchor);
    popup_.setHoverWindow(content);
}

void RoommatePanel::show(int satisfaction) {
    const int needle = ts2::content::satisfactionNeedle(satisfaction);
    if (screen_ == nullptr || needle == needle_) {
        return;
    }
    needle_ = needle;
    const int scale = screen_->find(content_, kScale);
    for (int i = 1; i <= kNeedles; ++i) {
        screen_->setVisible(screen_->find(scale, static_cast<std::uint32_t>(i)), i == needle);
    }
}

void RoommatePanel::setMaximized(bool maximized) {
    if (screen_ != nullptr) {
        screen_->setVisible(screen_->find(content_, kBackgroundOpen), maximized);
        screen_->setVisible(screen_->find(content_, kBackgroundClosed), !maximized);
    }
}

void RoommatePanel::tick() {
    popup_.update([this](int popup) {
        const int text = screen_->find(popup, kPopupText);
        screen_->setWrapped(text, true);
        return screen_->y(text) + screen_->height(text);
    });
    popup_.tick();
}

} // namespace app
