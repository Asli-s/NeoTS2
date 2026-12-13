#pragma once

#include "sim/create_sim_ties.hpp"
#include "ui/screen.hpp"

#include <optional>
#include <string>
#include <vector>

namespace app {

// The Family Tree page's chooser (UI script 0x2C054EF3): "Make <Sim> a" with a radio button for each
// tie offered, one under the other.
class CreateSimTieChooser {
public:
    // False when the script is missing.
    bool open(ts2::ui::Screen& screen, int over, const std::string& source, const std::string& target,
              const std::vector<ts2::sim::castie::Choice>& offered, ts2::sim::castie::Choice preselected);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button: the chosen tie on Accept, None on Cancel, nothing for any other window.
    std::optional<ts2::sim::castie::Choice> clicked(ts2::ui::Screen& screen, int window);
    ts2::sim::castie::Choice answer(bool accept) const { return accept ? chosen_ : ts2::sim::castie::Choice::None; }

private:
    void choose(ts2::ui::Screen& screen, ts2::sim::castie::Choice choice);

    int root_ = -1, modalBefore_ = -1;
    std::vector<ts2::sim::castie::Choice> offered_;
    ts2::sim::castie::Choice chosen_ = ts2::sim::castie::Choice::None;
};

} // namespace app
