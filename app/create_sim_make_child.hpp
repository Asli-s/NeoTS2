#pragma once

#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace app {

// Create a Sim's Make a Child panel (UI script 0xCB980E87).
class CreateSimMakeChild {
public:
    enum class View { Father, Mother, Child };
    struct Parent {
        std::size_t member = 0;  // its place in the household
        std::string name;
        const ts2::tga::Pixels* portrait = nullptr;
    };
    struct Click {
        enum class Kind { None, Make, Accept, Cancel, Age, Gender, Father, Mother } kind = Kind::None;
        // The age flag for Age, 1 for a girl for Gender, the household place for Father and Mother.
        std::uint32_t value = 0;
    };

    void open(ts2::ui::Screen& screen, int root);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return page_ >= 0; }

    void setParents(ts2::ui::Screen& screen, const std::vector<Parent>& fathers, const std::vector<Parent>& mothers, std::size_t father,
                    std::size_t mother);
    void setChild(ts2::ui::Screen& screen, std::uint32_t age, bool female);
    void setView(ts2::ui::Screen& screen, View view, const ts2::tga::Pixels& picture);
    std::array<int, 2> viewSize(const ts2::ui::Screen& screen, View view) const;
    std::optional<View> viewAt(const ts2::ui::Screen& screen, int x, int y) const;

    Click clicked(ts2::ui::Screen& screen, int window);

private:
    int view(const ts2::ui::Screen& screen, View which) const;
    void fillGrid(ts2::ui::Screen& screen, std::uint32_t grid, const std::vector<Parent>& parents, std::size_t chosen,
                  std::vector<std::pair<int, std::size_t>>& tiles);

    int page_ = -1;
    std::vector<std::pair<int, std::size_t>> fathers_, mothers_;
    std::optional<ts2::tga::Pixels> shape_;
};

} // namespace app
