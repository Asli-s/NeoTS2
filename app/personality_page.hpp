#pragma once

#include "bio_popup.hpp"
#include "meter_bar.hpp"
#include "reputation_popup.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace app {

// Simology's personality page: the five trait bars (each with a thin line for the trait the Sim was
// born with), the fitness bar with its body icon, the zodiac sign, and the Reputation and Sim Bio
// buttons that open their popups.
class PersonalityPage {
public:
    // `page` is the Simology script's personality window.
    void attach(ts2::ui::Screen& screen, int page);

    // The Sim the page shows besides its person data: its neighbor, first name and bio.
    struct Sim {
        std::int16_t neighbor = 0;
        std::string firstName, bio;
    };
    // Shows a Sim's person data.
    void show(std::span<const std::int16_t> personData, const Sim& sim);

    // Handles a click on the Reputation or Sim Bio button. Returns whether it was one.
    bool clicked(int window);
    void mouseAt(int x, int y) {
        reputation_.mouseAt(x, y);
        bio_.mouseAt(x, y);
    }
    void tickPopups() {
        reputation_.tick();
        bio_.tick();
    }
    void closeBio() { bio_.close(); }
    DescriptionBox* textBox() { return bio_.textBox(); }
    std::optional<std::pair<std::int16_t, std::string>> takeBioEdit() { return bio_.takeEdit(); }

private:
    ts2::ui::Screen* screen_ = nullptr;
    int page_ = -1;
    std::array<MeterBar, 5> traits_, born_;
    MeterBar fitness_;
    int zodiac_ = -1;  // the sign shown
    std::int16_t reputationValue_ = 0, species_ = 0;
    Sim sim_;
    ReputationPopup reputation_;
    BioPopup bio_;
};

} // namespace app
