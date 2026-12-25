#include "custom_clothing_dialog.hpp"

#include "dialog_fills.hpp"
#include "plan_outfit_dialog.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x0BB40018, kImages = 0x499DB772;
constexpr std::uint32_t kOk = 0x6CC7318B, kCancel = 0x6CC73195;
constexpr std::uint32_t kPreviewBox = 0x0000CAEF, kPreview = 0x99;  // window id, leakcheck: ok
constexpr std::uint32_t kFabricShape = 0xCF090965;
constexpr std::size_t kTiles = 3;  // on a page
constexpr std::size_t kPages = ts2::sim::kSewnFabrics / kTiles;

// The windows of a part's row, whose ids count up from the first part's.
constexpr std::uint32_t partBox(std::size_t part) { return 0x0001CAEF + static_cast<std::uint32_t>(part) * 0x10000; }  // window id, leakcheck: ok
constexpr std::uint32_t tileBox(std::size_t tile) { return 0x1000CAEF + static_cast<std::uint32_t>(tile) * 0x10000000; }
constexpr std::uint32_t tilePicture(std::size_t tile) { return 0x61 + static_cast<std::uint32_t>(tile); }
constexpr std::uint32_t tileButton(std::size_t part, std::size_t tile) { return 0x1A + static_cast<std::uint32_t>(tile * 0x10 + part); }
constexpr std::uint32_t previousArrow(std::size_t part) { return 0x4004 + static_cast<std::uint32_t>(part) * 2; }
constexpr std::uint32_t nextArrow(std::size_t part) { return 0x4005 + static_cast<std::uint32_t>(part) * 2; }

// A pattern's drawing, and the first of its 18 fabric pictures, six for each part in turn.
struct Pictures {
    std::uint32_t preview = 0, fabrics = 0;
};

Pictures picturesOf(std::uint32_t age, std::uint32_t gender) {
    constexpr std::uint32_t kToddler = 1, kChild = 2, kTeen = 4, kElder = 0x10, kFemale = 1;
    const bool woman = (gender & kFemale) != 0;
    switch (age) {
    case kToddler: return {0x0BB40206, 0x0BB4A000};
    case kChild: return {0x0BB40207, 0x0BB4A030};
    case kTeen: return woman ? Pictures{0x0BB40204, 0x0BB4A050} : Pictures{0x0BB40205, 0x0BB4A080};
    case kElder: return woman ? Pictures{0x0BB40200, 0x0BB4A170} : Pictures{0x0BB40201, 0x0BB4A200};
    default: return woman ? Pictures{0x0BB40202, 0x0BB4A110} : Pictures{0x0BB40203, 0x0BB4A140};
    }
}

} // namespace

bool CustomClothingDialog::open(ts2::ui::Screen& screen, int width, int height, std::uint32_t age, std::uint32_t gender) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    clothes_ = {age, gender, {}};
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    if (const int preview = screen.find(screen.find(root_, kPreviewBox), kPreview); preview >= 0) {
        screen.setImage(preview, kImages, picturesOf(age, gender).preview);
    }
    for (std::size_t part = 0; part < ts2::sim::kSewnParts; ++part) {
        showPart(screen, part);
    }
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void CustomClothingDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    *this = {};
}

void CustomClothingDialog::showPart(ts2::ui::Screen& screen, std::size_t part) {
    const int box = screen.find(root_, partBox(part));
    const std::uint32_t fabrics = picturesOf(clothes_.age, clothes_.gender).fabrics;
    const auto shape = screen.data().image(kImages, kFabricShape);
    for (std::size_t tile = 0; tile < kTiles; ++tile) {
        const std::size_t fabric = pages_[part] * kTiles + tile;
        const int window = screen.find(box, tileBox(tile));
        const int picture = screen.find(window, tilePicture(tile));
        const auto id = fabrics + static_cast<std::uint32_t>(part * ts2::sim::kSewnFabrics + fabric);
        if (const auto image = picture >= 0 ? screen.data().image(kImages, id) : std::nullopt) {
            screen.setImage(picture, shape ? framedClothingPicture(*image, *shape) : *image);
        }
        if (const int button = screen.find(window, tileButton(part, tile)); button >= 0) {
            screen.setChecked(button, clothes_.fabrics[part] == fabric);
        }
    }
    if (const int previous = screen.find(box, previousArrow(part)); previous >= 0) {
        screen.setEnabled(previous, pages_[part] > 0);
    }
    if (const int next = screen.find(box, nextArrow(part)); next >= 0) {
        screen.setEnabled(next, pages_[part] + 1 < kPages);
    }
}

CustomClothingDialog::Click CustomClothingDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return Click::None;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk || id == kCancel) {
        return id == kOk ? Click::Ok : Click::Cancel;
    }
    for (std::size_t part = 0; part < ts2::sim::kSewnParts; ++part) {
        for (std::size_t tile = 0; tile < kTiles; ++tile) {
            if (id == tileButton(part, tile)) {
                clothes_.fabrics[part] = static_cast<std::uint8_t>(pages_[part] * kTiles + tile);
                showPart(screen, part);
            }
        }
        if (id == previousArrow(part) || id == nextArrow(part)) {
            pages_[part] = id == nextArrow(part) ? std::min(pages_[part] + 1, kPages - 1) : pages_[part] - std::min<std::size_t>(pages_[part], 1);
            showPart(screen, part);
        }
    }
    return Click::None;
}

} // namespace app
