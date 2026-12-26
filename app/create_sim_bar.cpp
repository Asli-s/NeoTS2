#include "create_sim_bar.hpp"

#include "sim/made_pet.hpp"
#include "skewer.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kTile = 0xCB980E56, kImages = 0x499DB772, kPortraitShape = 0xA9300115;
constexpr std::uint32_t kBar = 0x4BDEFFAB, kAnchor = 0x4BDEFFAC, kTop = 1, kMiddle = 2, kBottom = 3;
constexpr std::uint32_t kPortrait = 0x1000, kSelect = 4, kAdd = 5;
constexpr std::uint32_t kNewMenu = 0x2DE6B57C, kNewHuman = 0xCDE6B91F, kMakeChild = 0xEDE6B92F, kNewDog = 0xB101B6E6, kNewCat = 0xF101B722;
constexpr std::uint32_t kNoDogs = 0xB21CEC7F, kNoCats = 0xD21CECB7;
constexpr std::uint32_t kSimMenu = 0xADE6B8F0, kEdit = 0xEDE6B942, kEditDog = 0xEDE6B943, kEditCat = 0xEDE6B944, kDelete = 0x0DE6B957;
constexpr std::uint32_t kTexts = 0x7F549C7F, kEditText = 0x00800010, kDeleteText = 0x00830010;  // string ids, leakcheck: ok

std::string withName(std::string text, const std::string& name) {
    const auto at = text.find("%s");
    return at != std::string::npos ? text.replace(at, 2, name) : text;
}

// The portrait inside the tile has a window with the same id as a button.
int tileButton(const ts2::ui::Screen& screen, int tile, std::uint32_t id) {
    const auto& children = screen.children(tile);
    const auto at = std::ranges::find_if(children, [&](int c) { return screen.id(c) == id; });
    return at != children.end() ? *at : -1;
}

} // namespace

void CreateSimBar::attach(ts2::ui::Screen& screen, int root, bool college, bool pets) {
    *this = {};
    college_ = college;
    pets_ = pets && !college;
    bar_ = screen.find(root, kBar);
    anchor_ = screen.find(root, kAnchor);
    shape_ = screen.data().image(kImages, kPortraitShape);
    showMembers(screen, {});
}

void CreateSimBar::showMembers(ts2::ui::Screen& screen, const std::vector<Member>& members) {
    if (bar_ < 0 || anchor_ < 0) {
        return;
    }
    const std::size_t count = members.size();
    const auto pets = static_cast<std::size_t>(std::ranges::count_if(members, [](const Member& m) { return m.species != 0; }));
    const bool room = count < ts2::sim::kMostMembers;
    const std::size_t first = room ? 1 : 0;
    if (tiles_.size() != first + count || emptyTile_ != room) {
        for (const int tile : std::exchange(tiles_, {})) {
            screen.remove(tile);
        }
        emptyTile_ = room;
        for (std::size_t i = 0; i < first + count; ++i) {
            tiles_.push_back(addTile(screen, i < first));
        }
        layOut(screen);
    }
    for (std::size_t i = 0; i < count; ++i) {
        fillTile(screen, tiles_[first + i], members[i]);
    }
    if (emptyTile_) {
        const bool man = std::ranges::any_of(members, [](const Member& m) { return m.man; });
        const bool woman = std::ranges::any_of(members, [](const Member& m) { return m.woman; });
        const int menu = screen.find(tiles_.front(), kNewMenu);
        screen.setEnabled(screen.find(menu, kNewHuman), true);
        screen.setEnabled(screen.find(menu, kMakeChild), man && woman);
        for (const std::uint32_t id : {kNewDog, kNewCat}) {
            screen.setEnabled(screen.find(menu, id), pets < ts2::sim::kMostPets);
        }
    }
}

int CreateSimBar::addTile(ts2::ui::Screen& screen, bool empty) {
    const int tile = screen.load(kScripts, kTile, 0, 0, bar_);
    screen.setVisible(tileButton(screen, tile, kSelect), !empty);
    screen.setVisible(tileButton(screen, tile, kAdd), empty);
    closeMenus(screen, tile);
    for (const std::uint32_t id : {kNewDog, kNewCat}) {
        screen.setVisible(screen.find(tile, id), pets_);
    }
    for (const std::uint32_t id : {kNoDogs, kNoCats}) {
        screen.setVisible(screen.find(tile, id), !pets_);
        screen.setEnabled(screen.find(tile, id), false);
    }
    return tile;
}

void CreateSimBar::fillTile(ts2::ui::Screen& screen, int tile, const Member& member) {
    const std::string edit = withName(screen.data().text(kTexts, kEditText), member.name);
    screen.setTip(tileButton(screen, tile, kSelect), edit);
    constexpr int kCat = 3;
    const std::uint32_t shown = member.species == 0 ? kEdit : member.species == kCat ? kEditCat : kEditDog;
    for (const std::uint32_t id : {kEdit, kEditDog, kEditCat}) {
        const int button = screen.find(tile, id);
        screen.setVisible(button, id == shown);
        screen.setTip(button, edit);
    }
    screen.setTip(screen.find(tile, kDelete), withName(screen.data().text(kTexts, kDeleteText), member.name));
    if (member.portrait != nullptr && shape_) {
        showThumbnail(screen, screen.find(tile, kPortrait), *member.portrait, *shape_);
    }
}

void CreateSimBar::layOut(ts2::ui::Screen& screen) {
    constexpr int kTileLeft = 2;
    const int top = screen.find(bar_, kTop), middle = screen.find(bar_, kMiddle), bottom = screen.find(bar_, kBottom);
    const int tilesTop = screen.height(top);
    int y = tilesTop, right = screen.width(bar_);
    for (const int tile : tiles_) {
        screen.move(tile, kTileLeft, y);
        y += screen.height(tile);
        right = std::max(right, kTileLeft + screen.width(tile));
    }
    screen.move(top, 0, 0);
    screen.move(middle, 0, tilesTop);
    screen.resize(middle, screen.width(middle), y - tilesTop);
    screen.setTiled(middle, true);
    screen.move(bottom, 0, y);
    const int height = y + screen.height(bottom);
    screen.resize(bar_, right, height);
    screen.move(bar_, screen.x(anchor_), screen.y(anchor_) - height);
}

void CreateSimBar::setVisible(ts2::ui::Screen& screen, bool visible) {
    screen.setVisible(bar_, visible);
    if (!visible) {
        for (const int tile : tiles_) {
            closeMenus(screen, tile);
        }
    }
}

void CreateSimBar::closeMenus(ts2::ui::Screen& screen, int tile) {
    for (const std::uint32_t menu : {kNewMenu, kSimMenu}) {
        screen.setVisible(screen.find(tile, menu), false);
    }
    for (const std::uint32_t button : {kSelect, kAdd}) {
        screen.setChecked(tileButton(screen, tile, button), false);
    }
}

CreateSimBar::Click CreateSimBar::clicked(ts2::ui::Screen& screen, int window) {
    const std::uint32_t id = screen.id(window);
    for (std::size_t i = 0; i < tiles_.size(); ++i) {
        const int tile = tiles_[i];
        if (tileButton(screen, tile, id) != window && screen.parent(screen.parent(window)) != tile) {
            continue;
        }
        const std::size_t member = emptyTile_ ? i - 1 : i;  // not used for the empty tile
        if (id == kSelect || (id == kAdd && !college_)) {
            const int menu = screen.find(tile, id == kSelect ? kSimMenu : kNewMenu);
            const bool open = !screen.visible(menu);
            for (const int other : tiles_) {
                if (other != tile) {
                    closeMenus(screen, other);
                }
            }
            screen.setVisible(menu, open);
            screen.setChecked(window, open);
            return {};
        }
        closeMenus(screen, tile);
        switch (id) {
        case kAdd:
        case kNewHuman: return {Click::Kind::NewSim, 0};
        case kMakeChild: return {Click::Kind::MakeChild, 0};
        case kNewDog: return {Click::Kind::NewDog, 0};
        case kNewCat: return {Click::Kind::NewCat, 0};
        case kEdit:
        case kEditDog:
        case kEditCat: return {Click::Kind::Edit, member};
        case kDelete: return {Click::Kind::Delete, member};
        default: return {};
        }
    }
    return {};
}

} // namespace app
