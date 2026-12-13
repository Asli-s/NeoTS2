#pragma once

#include "create_sim_tie_chooser.hpp"
#include "platform/platform.hpp"
#include "sim/create_sim_ties.hpp"
#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace app {

// Create a Sim's Family Tree page (UI script 0x2C054EF0), opened by Family Relationships. Dropping one
// Sim's portrait onto another's asks what the first should be to the second. The page works on a copy
// of the ties, which Accept keeps.
class CreateSimFamilyTree {
public:
    struct Sim {
        std::int16_t neighbor = 0;
        std::string name;
        const ts2::tga::Pixels* portrait = nullptr;
        ts2::sim::castie::Member member;
    };
    enum class Result { None, Accept, Cancel };

    void open(ts2::ui::Screen& screen, int width, int height, const std::vector<Sim>& sims, bool college);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    const ts2::sim::castie::Household& household() const { return household_; }

    // True when the page took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    Result clicked(ts2::ui::Screen& screen, int window);
    // Return or Esc: the chooser takes them first.
    Result key(ts2::ui::Screen& screen, bool accept);

private:
    void rebuild(ts2::ui::Screen& screen);
    void drop(ts2::ui::Screen& screen, std::int16_t source, std::int16_t target);
    void answer(ts2::ui::Screen& screen, ts2::sim::castie::Choice choice);
    std::optional<std::int16_t> nodeAt(ts2::ui::Screen& screen, int x, int y) const;
    void endDrag(ts2::ui::Screen& screen);

    int root_ = -1, area_ = -1, modalBefore_ = -1;
    bool college_ = false;
    std::vector<Sim> sims_;
    ts2::sim::castie::Household household_;
    std::map<std::int16_t, int> nodes_;  // by neighbor id
    std::vector<int> pieces_;
    std::optional<ts2::tga::Pixels> shape_;

    std::optional<std::int16_t> pressed_;
    int pressX_ = 0, pressY_ = 0, dragPicture_ = -1;
    bool dragging_ = false;
    CreateSimTieChooser chooser_;
    std::int16_t source_ = 0, target_ = 0;
};

} // namespace app
