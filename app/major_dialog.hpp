#pragma once

#include "major_popup.hpp"
#include "sliding_panel.hpp"
#include "ui/screen.hpp"

#include <array>
#include <optional>
#include <string>

namespace app {

// "What major will they choose to study?" (UI script 0xCC16A50A), opened by a college phone call or a
// computer. The eleven majors stand round the Sim's portrait, and a panel with the picked one's
// description, ideal careers and focused skills slides out on the right.
class MajorDialog {
public:
    static constexpr int kMajors = 11;
    struct Major {
        std::uint32_t guid = 0;  // 0 when the game has no such major
        std::string name;
        MajorPopup::Content content;
    };
    struct Inputs {
        std::string question;
        std::uint32_t major = 0;  // the one the Sim has, 0 for none
        const ts2::tga::Pixels* portrait = nullptr;
        std::array<Major, kMajors> majors;  // by major ID less 1
    };
    // Shows the window in the middle of a `width` x `height` screen. False when its script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Inputs inputs);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button. True when it answers: then `answer` is the major picked, empty for Cancel.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<std::uint32_t>& answer);
    void tick(ts2::ui::Screen& screen);

private:
    void fill(ts2::ui::Screen& screen);
    void check(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1;
    int picked_ = 0;  // a major ID, 0 for none
    int shown_ = 0;   // the major the panel was last filled for
    std::array<Major, kMajors> majors_;
    SlidingPanel panel_;
};

} // namespace app
