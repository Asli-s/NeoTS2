#pragma once

#include "hair_component.hpp"
#include "ui/screen.hpp"

#include <optional>
#include <string>

namespace app {

// Create a Sim's face and hair page (UI script 0xCB980E82). The face parts are not done yet.
class CreateSimHair {
public:
    void attach(ts2::ui::Screen& screen, int page);
    void detach();
    // While the page is hidden this waits until it is shown, so the pictures are drawn only then.
    void setHairs(ts2::ui::Screen& screen, const std::string& tone, const ts2::scene::HairSlots& slots, HairComponent::Source source);
    void open(ts2::ui::Screen& screen);
    bool clicked(ts2::ui::Screen& screen, int window);
    const std::string& hairTone() const { return hair_.hairTone(); }
    const ts2::scene::HairSlots& hairSlots() const { return hair_.hairSlots(); }

private:
    struct Waiting {
        std::string tone;
        ts2::scene::HairSlots slots;
        HairComponent::Source source;
    };
    int page_ = -1;
    HairComponent hair_;
    std::optional<Waiting> waiting_;
};

} // namespace app
