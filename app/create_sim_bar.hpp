#pragma once

#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The household's Sims in Create a Sim: a bar over the puck, the empty tile that adds a Sim first.
class CreateSimBar {
public:
    struct Member {
        std::string name;
        const ts2::tga::Pixels* portrait = nullptr;
        // An adult man or woman, not a young adult or an elder.
        bool man = false, woman = false;
        int species = 0;
    };
    struct Click {
        enum class Kind { None, NewSim, MakeChild, NewDog, NewCat, Edit, Delete } kind = Kind::None;
        std::size_t member = 0;
    };

    void attach(ts2::ui::Screen& screen, int root, bool college, bool pets);
    void showMembers(ts2::ui::Screen& screen, const std::vector<Member>& members);
    void setVisible(ts2::ui::Screen& screen, bool visible);
    Click clicked(ts2::ui::Screen& screen, int window);

private:
    int addTile(ts2::ui::Screen& screen, bool empty);
    void fillTile(ts2::ui::Screen& screen, int tile, const Member& member);
    void layOut(ts2::ui::Screen& screen);
    void closeMenus(ts2::ui::Screen& screen, int tile);

    int bar_ = -1, anchor_ = -1;
    bool college_ = false, pets_ = false;
    std::vector<int> tiles_;
    bool emptyTile_ = false;
    std::optional<ts2::tga::Pixels> shape_;
};

} // namespace app
