#include "bio_popup.hpp"

#include "content/ui_text.hpp"
#include "platform/platform.hpp"

#include <limits>

namespace app {

namespace {

constexpr std::uint32_t kScript = 0x4906502C;
constexpr std::uint32_t kTitle = 0xA1, kText = 0xA2;
// The title is Live text 0x83 entry 0x24 ("%s's Bio"). An empty bio shows Live text 0x83 entry 0x25
// for a Sim and entry 5 of table 0x97 in group 0x7F549C7F for a pet.
constexpr std::uint32_t kLiveText = 0x7F96C284, kPanelTexts = 0x83, kTitleLine = 0x24, kSimPrompt = 0x25;
constexpr std::uint32_t kPetTexts = 0x7F549C7F, kPetTable = 0x97, kPetPrompt = 5;

} // namespace

void BioPopup::attach(ts2::ui::Screen& screen, int page) {
    screen_ = &screen;
    popup_.attach(screen, page, kScript);
}

void BioPopup::show(int button, const Content& content) {
    auto& s = *screen_;
    popup_.show(button, [&](int popup) {
        if (!boxMade_) {
            boxMade_ = true;
            box_.attach(s, s.find(popup, kText), std::numeric_limits<std::size_t>::max());
            box_.takeLineBreaks(true);
        }
        s.setText(s.find(popup, kTitle), ts2::content::formatted(s.data().text(kLiveText, kPanelTexts << 16 | kTitleLine), {content.firstName}));
        neighbor_ = content.neighbor;
        prompt_ = content.bio.empty();
        const std::string text = !prompt_       ? content.bio
                                 : content.pet ? s.data().text(kPetTexts, kPetTable << 16 | kPetPrompt)
                                               : s.data().text(kLiveText, kPanelTexts << 16 | kSimPrompt);
        box_.setText(s, text);
        shownText_ = box_.text();
    });
}

void BioPopup::close() {
    popup_.close();
    if (box_.focused()) {
        box_.unfocus(*screen_);
    }
}

void BioPopup::tick() {
    popup_.tick();
    if (popup_.shown()) {
        box_.tick(*screen_, ts2::platform::ticksNs() / 1'000'000);
    } else if (box_.focused()) {
        box_.unfocus(*screen_);
    }
    // The prompt goes once the box takes the keyboard.
    if (prompt_ && box_.focused()) {
        prompt_ = false;
        box_.replaceText(*screen_, {});
        shownText_.clear();
    }
}

// The game keeps each change as it is typed, never the prompt.
std::optional<std::pair<std::int16_t, std::string>> BioPopup::takeEdit() {
    if (prompt_ || box_.text() == shownText_) {
        return std::nullopt;
    }
    shownText_ = box_.text();
    return std::pair{neighbor_, shownText_};
}

} // namespace app
