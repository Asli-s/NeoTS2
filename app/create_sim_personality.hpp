#pragma once

#include "click_popup.hpp"
#include "content/wants.hpp"
#include "platform/platform.hpp"
#include "sim/made_person.hpp"
#include "trait_slider.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace app {

// Create a Sim's personality page (UI script 0xCB980E83). A toddler or child has only the Grow Up
// aspiration and no turn-ons half.
class CreateSimPersonality {
public:
    enum class Half { Aspiration, TurnOns };
    enum class Action { None, Aspiration, Zodiac, TurnOnSlot };
    struct Click {
        Action action = Action::None;
        int value = 0;  // an aspiration's flag, a sign from 1, or a slot from 0
    };

    // `pleasure` is whether the Pleasure aspiration's pack is installed. `wants` may be null.
    void attach(ts2::ui::Screen& screen, int page, bool pleasure, const ts2::content::WantDefinitions* wants);
    void close();

    void show(const ts2::sim::MadePerson& person, bool grown);
    void openHalf(Half half);

    Click clicked(int window);
    struct Moved {
        std::size_t trait = 0;
        std::int16_t value = 0;
    };
    bool mouseEvent(const ts2::platform::Event& e, int x, int y);
    std::optional<Moved> takeMoved() { return std::exchange(moved_, std::nullopt); }
    bool takeReleased() { return std::exchange(released_, false); }
    void tick() { popup_.tick(); }

private:
    void showAspiration(int flag);
    void showZodiac(std::int16_t sign);
    void showSlot(std::size_t slot, int number);
    void openAspirationPopup(int flag);
    void fillAspirationPopup(int popup, int flag);

    ts2::ui::Screen* screen_ = nullptr;
    const ts2::content::WantDefinitions* wants_ = nullptr;
    int page_ = -1;
    bool grown_ = true;
    std::array<TraitSlider, 5> sliders_;
    MeterBar pointsLeft_;
    std::optional<Moved> moved_;
    bool released_ = false;

    ClickPopup popup_;
    std::vector<int> popupWants_;
    int popupHeight_ = 0, popupRoom_ = 0;  // the popup's height in the script, and its room under the wants
};

} // namespace app
