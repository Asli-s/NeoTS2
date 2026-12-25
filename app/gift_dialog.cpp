#include "gift_dialog.hpp"

#include "dialog_fills.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <cstdint>
#include <numeric>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xFEEDEABD, kCell = 0xFEEDEABE;
constexpr std::uint32_t kOk = 0xAAAA, kCancel = 0xBBBB, kTakeBack = 0x1000, kChoose = 0x2000;
constexpr std::uint32_t kThings = 0x13000000, kGifts = 0x14000000, kBar = 0x1008;
constexpr std::uint32_t kPortrait = 0x9000, kPortraitPicture = 0x9002;
constexpr std::uint32_t kCellPicture = 0xA002, kCellButton = 0xA003;
constexpr std::uint32_t kImages = 0x499DB772, kBarTrack = 0xAC990555, kBarThumb = 0xAC990550;
constexpr std::uint32_t kPortraitShape = 0xA9590995, kCellShape = 0x000B0357;  // an image id, leakcheck: ok

} // namespace

bool GiftDialog::open(ts2::ui::Screen& screen, int width, int height, std::size_t things) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    portraitShape_ = screen.data().image(kImages, kPortraitShape).value_or(ts2::tga::Pixels{});
    cellShape_ = screen.data().image(kImages, kCellShape).value_or(ts2::tga::Pixels{});
    portraitShown_ = false;
    screen.setVisible(screen.find(root_, kPortrait), false);
    sides_ = {};
    sides_[0].things.resize(things);
    std::iota(sides_[0].things.begin(), sides_[0].things.end(), std::size_t{0});
    for (std::size_t i = 0; i < sides_.size(); ++i) {
        const int page = screen.find(root_, i == 0 ? kThings : kGifts);
        sides_[i].cells.attach(screen, page, kCell, CellList::Place::Centred);
        sides_[i].bar.attach(screen, screen.find(page, kBar), kImages, kBarTrack, kBarThumb);
        show(screen, sides_[i]);
    }
    screen.setEnabled(screen.find(root_, kOk), false);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void GiftDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    sides_ = {};
}

void GiftDialog::show(ts2::ui::Screen& screen, Side& side) {
    side.waiting.clear();
    side.cells.show(side.things.size(), [&](int cell, std::size_t index) {
        screen.setVisible(screen.find(cell, kCellPicture), false);
        screen.setChecked(screen.find(cell, kCellButton), side.marked == index);
        side.waiting.push_back({cell, side.things[index]});
    });
    side.bar.set(screen, static_cast<int>(side.cells.pages()), 1, static_cast<int>(side.cells.page()));
}

void GiftDialog::move(ts2::ui::Screen& screen, Side& from, Side& to) {
    to.things.push_back(from.things[*from.marked]);
    from.things.erase(from.things.begin() + static_cast<std::ptrdiff_t>(*from.marked));
    from.marked.reset();
    show(screen, from);
    show(screen, to);
    screen.setEnabled(screen.find(root_, kOk), !sides_[1].things.empty());
}

void GiftDialog::updatePictures(ts2::ui::Screen& screen, const ts2::tga::Pixels* portrait,
                                const std::function<const ts2::tga::Pixels*(std::size_t)>& pictureOf) {
    const auto cut = [&](const ts2::tga::Pixels& picture, const ts2::tga::Pixels& shape) {
        return shape.width > 0 ? ts2::ui::cutToShape(picture, shape, screen.uiSize()) : picture;
    };
    if (portrait != nullptr && !portraitShown_) {
        const int holder = screen.find(root_, kPortrait);
        screen.setImage(screen.find(holder, kPortraitPicture), cut(*portrait, portraitShape_));
        screen.setVisible(holder, true);
        portraitShown_ = true;
    }
    for (Side& side : sides_) {
        std::erase_if(side.waiting, [&](const Waiting& waiting) {
            const ts2::tga::Pixels* picture = pictureOf(waiting.thing);
            if (picture != nullptr) {
                const int window = screen.find(waiting.cell, kCellPicture);
                screen.setImage(window, cut(*picture, cellShape_));
                screen.setVisible(window, true);
            }
            return picture != nullptr;
        });
    }
}

std::optional<GiftDialog::Answer> GiftDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    auto& [things, gifts] = sides_;
    if (id == kOk || id == kCancel) {
        return Answer{id == kOk, gifts.things};
    }
    if (id == kChoose && things.marked) {
        move(screen, things, gifts);
    } else if (id == kTakeBack && gifts.marked) {
        move(screen, gifts, things);
    } else if (id == kCellButton) {
        for (Side& side : sides_) {
            if (const auto item = side.cells.itemAt(window)) {
                side.marked = *item;
                show(screen, side);
            }
        }
    }
    return std::nullopt;
}

void GiftDialog::turnToBar(ts2::ui::Screen& screen, Side& side) {
    side.cells.toPage(static_cast<std::size_t>(std::max(0, side.bar.value())));
    show(screen, side);
}

bool GiftDialog::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    bool took = false;
    for (Side& side : sides_) {
        const bool held = side.bar.holdsMouse();
        if (side.bar.mouseEvent(screen, e, x, y, ts2::platform::ticksNs() / 1'000'000)) {
            turnToBar(screen, side);
        }
        took = took || held || side.bar.holdsMouse();
    }
    return took;
}

void GiftDialog::tick(ts2::ui::Screen& screen) {
    for (Side& side : sides_) {
        if (isOpen() && side.bar.tick(screen, ts2::platform::ticksNs() / 1'000'000)) {
            turnToBar(screen, side);
        }
    }
}

} // namespace app
