#pragma once

#include "name_box.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <string>

namespace app {

// "Register a Breed" (Dialog type 0x3D, UI script 0xFEEDA013): the price, and the name of the breed a
// pet is registered as.
class RegisterBreedDialog {
public:
    enum class Click { None, Ok, Cancel };

    // False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, int price);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    // The name without the spaces around it.
    std::string name() const { return name_.name(); }
    Click clicked(const ts2::ui::Screen& screen, int window) const;
    // The mouse and keys of the name box. True when it took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    // OK is off while there is no name.
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

private:
    int root_ = -1, modalBefore_ = -1;
    NameBox name_;
};

} // namespace app
