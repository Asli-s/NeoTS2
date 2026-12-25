#pragma once

#include "list_box_rows.hpp"
#include "meter_bar.hpp"
#include "platform/platform.hpp"
#include "trait_slider.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The apartments' "Roommate postings for the day" (UI script 0xC11F0006): the Sims who would move in,
// with the picked one's portrait, job, personality and skills.
class RoommateDialog {
public:
    // The person data the bars show, 0 to 1000: neat, outgoing, active, playful and nice, then
    // cooking, mechanical, charisma, body, logic, creativity and cleaning.
    static constexpr std::array<std::size_t, 5> kTraits{7, 6, 3, 5, 2};
    static constexpr std::array<std::size_t, 7> kSkills{0x0A, 0x0C, 0x0B, 0x11, 0x12, 0x0F, 0x09};

    struct Candidate {
        std::int16_t neighbor = 0;
        std::string name, job;
        std::array<std::int16_t, kTraits.size()> traits{};
        std::array<std::int16_t, kSkills.size()> skills{};
    };
    using Picture = std::function<const ts2::tga::Pixels*(std::int16_t)>;  // a neighbor's portrait, null while loading

    // False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, std::vector<Candidate> candidates, Picture picture);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    // True when OK or Cancel was clicked. `answer` is then the Sim picked, or nothing for Cancel.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<std::int16_t>& answer);
    // True when the list took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

private:
    void showPicked(ts2::ui::Screen& screen);
    void showPortrait(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1;
    std::vector<Candidate> candidates_;
    Picture picture_;
    ListBoxRows list_;
    std::vector<int> rows_;
    std::size_t picked_ = 0;
    std::string jobFormat_;
    std::array<TraitSlider, kTraits.size()> traits_;
    std::array<MeterBar, kSkills.size()> skills_;
    const ts2::tga::Pixels* portrait_ = nullptr;
};

} // namespace app
