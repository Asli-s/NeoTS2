#pragma once

#include "formats/tga.hpp"
#include "lifetime_wants.hpp"
#include "sliding_panel.hpp"
#include "ui/screen.hpp"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace app {

// By aspiration flag: the title and description, and the lifetime wants.
struct AspirationLists {
    std::map<int, std::pair<std::string, std::string>> descriptions;
    std::map<int, std::vector<LifetimeWant>> wants;
};

// The panel both aspiration windows slide out on the right, with an aspiration's description and its
// lifetime wants.
class AspirationPanel {
public:
    void attach(ts2::ui::Screen& screen, int root, AspirationLists lists);
    void detach();
    // Shows an aspiration's texts and wants.
    void fill(ts2::ui::Screen& screen, int flag);
    // Fills the panel for a new pick and slides it out.
    void show(int flag);
    // Slides the panel in, or out when it is in.
    void toggle() { slide_.toggle(); }
    // Moves the slide on. Call it every frame.
    void tick(ts2::ui::Screen& screen);

private:
    int root_ = -1, flag_ = 0;
    AspirationLists lists_;
    bool stale_ = false;  // the pick's texts are still to be filled in
    SlidingPanel slide_;
    std::vector<int> items_;
};

constexpr int kAspirationButtons = 9;
// The button of aspiration flag 1 << (n - 1), n from 1 to 9: the shown one, as a hidden twin can
// share its id. -1 for none.
int aspirationButton(ts2::ui::Screen& screen, int root, int n);
// The flag of an aspiration button, 0 for another window.
int aspirationOfButton(ts2::ui::Screen& screen, int window);
void checkAspiration(ts2::ui::Screen& screen, int root, int flag);

// The Sim's portrait and its shadow in a round holder window, cut to the UI image `shape`. The holder is
// hidden without a portrait.
void showPortrait(ts2::ui::Screen& screen, int holder, std::uint32_t shape, const ts2::tga::Pixels* portrait);
void showAspirationPortrait(ts2::ui::Screen& screen, int root, const ts2::tga::Pixels* portrait);

} // namespace app
