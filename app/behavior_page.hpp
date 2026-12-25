#pragma once

#include "cell_list.hpp"
#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace app {

// Petology's learned behaviors page: a picture for each behavior beside a bar of how far the pet is
// trained, from its opposite to the behavior itself.
class BehaviorPage {
public:
    struct Behavior {
        std::uint32_t type = 0;  // the behavior object's GUID
        int value = 0;           // -1000..1000
        std::string name, description;
        std::string opposite, oppositeDescription;

        bool operator==(const Behavior&) const = default;
    };

    // `content` is the loaded Petology script's root window.
    void attach(ts2::ui::Screen& screen, int content);
    // The same in `page`, the window with the empty list's text, whose cells and buttons are in `list`.
    void attach(ts2::ui::Screen& screen, int page, int list);
    // A behavior's picture by its GUID, `side` pixels wide and high. Null when it has none.
    using Picture = std::function<const ts2::tga::Pixels*(std::uint32_t type, std::uint32_t side)>;
    void show(const std::vector<Behavior>& behaviors, const std::string& petName, const Picture& picture);
    bool clicked(int window) { return cells_.clicked(window); }

private:
    ts2::ui::Screen* screen_ = nullptr;
    int emptyText_ = -1;
    std::string emptyFormat_;
    CellList cells_;
    std::vector<Behavior> behaviors_;
    std::string petName_;
    ts2::tga::Pixels fill_, gradient_;
};

} // namespace app
