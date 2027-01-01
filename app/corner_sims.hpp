#pragma once

namespace ts2::ui {
class Screen;
}
namespace ts2::content {
class UiData;
}

namespace app {

// Picks the two Sims in the corners of the main menu or a college chooser from the lists in the window's
// constants table. One time in five both are the last of their list, else each is one of the others.
void showCornerSims(ts2::ui::Screen& screen, ts2::content::UiData& data, int root);

} // namespace app
