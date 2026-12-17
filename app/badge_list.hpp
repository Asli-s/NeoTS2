#pragma once

#include "formats/tga.hpp"
#include "sim/talent_badges.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace app {

// The list of a Sim's talent badges on the job panel and on the business panel's employees page. It
// shows a page of badge pictures at a time, each with the badge's name and level as its tip.
class BadgeList {
public:
    // `page` is the window with the list's place, page buttons and constants. `cellScript` is the UI
    // script of one badge.
    void attach(ts2::ui::Screen& screen, int page, std::uint32_t cellScript);
    // A badge's picture. Null when it has none.
    using Picture = std::function<const ts2::tga::Pixels*(const ts2::sim::TalentBadge&)>;
    // Shows a Sim's badges. Call it every frame while the list can be seen: a page turned shows then.
    void show(const std::vector<ts2::sim::TalentBadge>& badges, const Picture& picture);
    // Turns the page when `window` is one of the list's page buttons. Returns whether it was one.
    bool clicked(int window);

private:
    ts2::ui::Screen* screen_ = nullptr;
    int page_ = -1;
    std::vector<int> cells_;
    std::vector<ts2::sim::TalentBadge> badges_;
    std::size_t first_ = 0;  // the first badge shown
    bool stale_ = true;      // the cells don't show the badges of this page yet
    ts2::tga::Pixels shape_;  // the shape the pictures are cut to
};

} // namespace app
