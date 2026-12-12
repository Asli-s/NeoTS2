#include "create_sim_hair.hpp"

#include <utility>

namespace app {

namespace {

// Hair, then the whole face and the face's parts.
constexpr std::uint32_t kFirstPartButton = 0x4CB80000, kPartCount = 7;

} // namespace

void CreateSimHair::attach(ts2::ui::Screen& screen, int page) {
    page_ = page;
    if (page_ < 0) {
        return;
    }
    hair_.attach(screen, page_);
    for (std::uint32_t i = 0; i < kPartCount; ++i) {
        const int button = screen.find(page_, kFirstPartButton + i);
        screen.setEnabled(button, i == 0);  // the face parts aren't done yet
        screen.setChecked(button, i == 0);
    }
}

void CreateSimHair::detach() {
    page_ = -1;
    hair_.clear();
    waiting_.reset();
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
    const auto changed = hair_.clicked(screen, window);
    return changed && *changed;
}

} // namespace app
