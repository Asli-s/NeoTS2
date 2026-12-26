#pragma once

#include "click_popup.hpp"
#include "description_box.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace app {

// Simology's bio popup, opened by the personality page's Sim Bio button: "<first name>'s Bio" over a
// text box holding the Sim's bio, which the player can edit. An empty bio shows a prompt instead,
// which goes as soon as the box is clicked.
class BioPopup {
public:
    // `page` is the Simology script's personality window.
    void attach(ts2::ui::Screen& screen, int page);

    // What the popup shows for a Sim.
    struct Content {
        std::int16_t neighbor = 0;  // whose bio it is
        std::string firstName, bio;
        bool pet = false;  // a pet's prompt differs
    };
    // `button` is the Sim Bio button.
    void show(int button, const Content& content);

    // The text box while the popup shows, for the mouse and the keyboard.
    DescriptionBox* textBox() { return popup_.shown() ? &box_ : nullptr; }
    // The bio as edited since the last call, with whose it is, once the player has changed it.
    std::optional<std::pair<std::int16_t, std::string>> takeEdit();

    void close();
    void mouseAt(int x, int y) { popup_.mouseAt(x, y); }
    // Hides the popup once the mouse leaves it and its button, moves the fade on and takes the prompt
    // away once the box has the keyboard. Call it every frame.
    void tick();

private:
    ts2::ui::Screen* screen_ = nullptr;
    ClickPopup popup_;
    DescriptionBox box_;
    bool boxMade_ = false;
    std::int16_t neighbor_ = 0;
    bool prompt_ = false;    // the box shows the prompt, not a bio
    std::string shownText_;  // the box's text when last looked at
};

} // namespace app
