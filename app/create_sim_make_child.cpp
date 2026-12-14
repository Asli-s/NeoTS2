#include "create_sim_make_child.hpp"

#include "content/ui_meters.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kPanel = 0xCB980E87, kAnchor = 0x0D016E8A, kMarker = 0xAAAA;
constexpr std::uint32_t kFatherView = 0xCCB911B8, kMotherView = 0xCCB911A2, kChildView = 0xACB91188;
constexpr std::uint32_t kFirstAge = 0xCC6C0200, kFemale = 0x4C6C0000, kMale = 0x4C6C0001;
constexpr std::uint32_t kMake = 0x4C76BB8F, kCancel = 0x2C6CA64E, kAccept = 0x4C6CA66D;
constexpr std::uint32_t kFathers = 0x4CD98490, kMothers = 0x4CD98491;
constexpr std::uint32_t kTile = 0xCB980E66, kTilePicture = 0x6, kTileButton = 0x5, kTileShape = 0xA9200175;
constexpr std::array<std::uint32_t, 5> kAgeFlags{0x01, 0x02, 0x04, 0x08, 0x10};
constexpr std::size_t kColumns = 2, kMostParents = 6;

} // namespace

void CreateSimMakeChild::open(ts2::ui::Screen& screen, int root) {
    close(screen);
    const int anchor = screen.find(root, kAnchor);
    page_ = anchor >= 0 ? screen.load(kScripts, kPanel, 0, 0, root) : -1;
    if (page_ < 0) {
        return;
    }
    if (const int marker = screen.find(page_, kMarker); marker >= 0) {
        const auto from = screen.position(marker), to = screen.position(anchor);
        screen.move(page_, to[0] - from[0], to[1] - from[1]);
    }
    shape_ = screen.data().image(kImages, kTileShape);
}

void CreateSimMakeChild::close(ts2::ui::Screen& screen) {
    if (page_ >= 0) {
        screen.remove(page_);
    }
    page_ = -1;
    fathers_.clear();
    mothers_.clear();
}

void CreateSimMakeChild::setParents(ts2::ui::Screen& screen, const std::vector<Parent>& fathers, const std::vector<Parent>& mothers,
                                    std::size_t father, std::size_t mother) {
    if (page_ < 0) {
        return;
    }
    fillGrid(screen, kFathers, fathers, father, fathers_);
    fillGrid(screen, kMothers, mothers, mother, mothers_);
}

void CreateSimMakeChild::fillGrid(ts2::ui::Screen& screen, std::uint32_t id, const std::vector<Parent>& parents, std::size_t chosen,
                                  std::vector<std::pair<int, std::size_t>>& tiles) {
    for (const auto& [button, member] : tiles) {
        screen.remove(screen.parent(button));
    }
    tiles.clear();
    const int grid = screen.find(page_, id);
    if (grid < 0) {
        return;
    }
    for (std::size_t i = 0; i < std::min(parents.size(), kMostParents); ++i) {
        const int tile = screen.load(kScripts, kTile, 0, 0, grid);
        if (tile < 0) {
            continue;
        }
        screen.move(tile, static_cast<int>(i % kColumns) * screen.width(tile), static_cast<int>(i / kColumns) * screen.height(tile));
        if (const int picture = screen.find(tile, kTilePicture); picture >= 0 && parents[i].portrait != nullptr && shape_) {
            const auto face = ts2::content::portraitCrop(*parents[i].portrait);
            screen.setImage(picture, ts2::content::masked(ts2::content::scaled(face, shape_->width, shape_->height), *shape_));
        }
        if (const int button = screen.find(tile, kTileButton); button >= 0) {
            screen.setChecked(button, parents[i].member == chosen);
            screen.setTip(button, parents[i].name);
            tiles.emplace_back(button, parents[i].member);
        }
    }
}

void CreateSimMakeChild::setChild(ts2::ui::Screen& screen, std::uint32_t age, bool female) {
    if (page_ < 0) {
        return;
    }
    for (std::size_t i = 0; i < kAgeFlags.size(); ++i) {
        screen.setChecked(screen.find(page_, kFirstAge + static_cast<std::uint32_t>(i)), kAgeFlags[i] == age);
    }
    screen.setChecked(screen.find(page_, kFemale), female);
    screen.setChecked(screen.find(page_, kMale), !female);
}

int CreateSimMakeChild::view(const ts2::ui::Screen& screen, View which) const {
    if (page_ < 0) {
        return -1;
    }
    return screen.find(page_, which == View::Father ? kFatherView : which == View::Mother ? kMotherView : kChildView);
}

void CreateSimMakeChild::setView(ts2::ui::Screen& screen, View which, const ts2::tga::Pixels& picture) {
    if (const int window = view(screen, which); window >= 0) {
        screen.setImage(window, picture);
    }
}

std::array<int, 2> CreateSimMakeChild::viewSize(const ts2::ui::Screen& screen, View which) const {
    const int window = view(screen, which);
    return window >= 0 ? std::array<int, 2>{screen.width(window), screen.height(window)} : std::array<int, 2>{0, 0};
}

std::optional<CreateSimMakeChild::View> CreateSimMakeChild::viewAt(const ts2::ui::Screen& screen, int x, int y) const {
    for (const View which : {View::Father, View::Mother, View::Child}) {
        const int window = view(screen, which);
        if (window < 0) {
            continue;
        }
        const auto at = screen.position(window);
        if (x >= at[0] && y >= at[1] && x < at[0] + screen.width(window) && y < at[1] + screen.height(window)) {
            return which;
        }
    }
    return std::nullopt;
}

CreateSimMakeChild::Click CreateSimMakeChild::clicked(ts2::ui::Screen& screen, int window) {
    if (page_ < 0 || window < 0) {
        return {};
    }
    for (const auto& [button, member] : fathers_) {
        if (button == window) {
            return {Click::Kind::Father, static_cast<std::uint32_t>(member)};
        }
    }
    for (const auto& [button, member] : mothers_) {
        if (button == window) {
            return {Click::Kind::Mother, static_cast<std::uint32_t>(member)};
        }
    }
    const std::uint32_t id = screen.id(window);
    if (screen.find(page_, id) != window) {
        return {};
    }
    if (id >= kFirstAge && id < kFirstAge + kAgeFlags.size()) {
        return {Click::Kind::Age, kAgeFlags[id - kFirstAge]};
    }
    switch (id) {
    case kFemale: return {Click::Kind::Gender, 1};
    case kMale: return {Click::Kind::Gender, 0};
    case kMake: return {Click::Kind::Make, 0};
    case kAccept: return {Click::Kind::Accept, 0};
    case kCancel: return {Click::Kind::Cancel, 0};
    default: return {};
    }
}

} // namespace app
