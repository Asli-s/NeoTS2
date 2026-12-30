#include "custom_picture_dialog.hpp"

#include "dialog_fills.hpp"

#include "content/pencil_sketch.hpp"
#include "content/ui_text.hpp"
#include "paths/names.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>

namespace app {

namespace {

using ts2::content::PictureFormat;

constexpr std::uint32_t kScripts = 0xA99D8A11, kPainting = 0xFEED1000, kDraft = 0x0BB4001B, kCell = 0xFEED1001, kImages = 0x499DB772;
constexpr std::uint32_t kList = 0xA000, kPrevious = 0x1004, kNext = 0x1005, kArea = 0x1006, kNone = 0x1007, kBar = 0x1008, kListConstants = 0x3000;
constexpr std::uint32_t kCancel = 0xA1, kAccept = 0xA2, kRefresh = 0xA3, kInfo = 0x55550001, kTooLarge = 0xA4, kPreview = 0xB000, kConstants = 0x3001;
constexpr std::array<std::uint32_t, 3> kFormats{0xB1, 0xB2, 0xB3};  // in the order of PictureFormat
constexpr std::uint32_t kCellPicture = 2, kCellButton = 3, kCellBroken = 6, kCellShape = 0xA9200865;
constexpr std::uint32_t kBarTrack = 0xCA200405, kBarThumb = 0xCA200400;
// Capped so a broken script can't ask for an unbounded page or picture.
constexpr int kMostCells = 16, kMostSide = 2048, kMostMargin = 64, kMostKilobytes = 65536;

std::uint64_t milliseconds() {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::uint32_t larger(const ts2::ui::Screen& screen) {
    return static_cast<std::uint32_t>(std::clamp(std::ceil(screen.uiSize()), 1.0f, 4.0f));
}

} // namespace

bool CustomPictureDialog::open(ts2::ui::Screen& screen, int width, int height, const std::filesystem::path& folder, bool draft) {
    close(screen);
    const std::uint32_t script = draft ? kDraft : kPainting;
    root_ = screen.load(kScripts, script, 0, 0);
    if (root_ < 0) {
        return false;
    }
    draft_ = draft;
    folder_ = folder;
    list_ = screen.find(root_, kList);
    const auto constant = [&](const auto& texts, const char* name, int normal, int least, int most) {
        return std::clamp(ts2::ui::Screen::constantOf(texts, name, normal), least, most);
    };
    const auto own = screen.childTexts(screen.find(root_, kConstants));
    limits_.bytes = static_cast<std::uint64_t>(constant(own, "kMaxFileSizeInKB", 600, 1, kMostKilobytes)) * 1024;
    limits_.width = static_cast<std::uint32_t>(constant(own, "kMaxImageWidth", 1200, 1, kMostSide));
    limits_.height = static_cast<std::uint32_t>(constant(own, "kMaxImageHeight", 1200, 1, kMostSide));
    canvasWidth_ = static_cast<std::uint32_t>(constant(own, "kPaintingWidth", 340, 1, kMostSide));
    const int preview = screen.find(root_, kPreview);
    const int previewWidth = std::max(1, screen.width(preview)), previewHeight = std::max(1, screen.height(preview));
    canvasHeight_ = std::clamp(canvasWidth_ * static_cast<std::uint32_t>(previewHeight) / static_cast<std::uint32_t>(previewWidth), 1u,
                               static_cast<std::uint32_t>(kMostSide));
    background_ = 0xFFF5DFD0;  // kPaintingBg

    const auto list = screen.childTexts(screen.find(list_, kListConstants));
    rows_ = static_cast<std::size_t>(constant(list, "kCollapsedRows", 2, 1, kMostCells));
    columns_ = static_cast<std::size_t>(constant(list, "kCollapsedColumns", 5, 1, kMostCells));
    marginX_ = constant(list, "kCollapsedThumbMarginX", 2, 0, kMostMargin);
    marginY_ = constant(list, "kCollapsedThumbMarginY", 6, 0, kMostMargin);
    const int none = screen.find(root_, kNone);
    noneText_ = none >= 0 ? screen.text(none) : std::string();
    bar_ = GameScrollBar();
    bar_.attach(screen, screen.find(list_, kBar), kImages, kBarTrack, kBarThumb, true);

    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, script);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    format_ = PictureFormat::Fill;
    readFolder(screen);
    return true;
}

void CustomPictureDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = list_ = -1;
    cells_.clear();
    files_.clear();
    picture_ = {};
    canvas_ = {};
}

void CustomPictureDialog::readFolder(ts2::ui::Screen& screen) {
    files_ = ts2::content::pictureFiles(folder_);
    chosen_.reset();
    picture_ = {};
    page_ = 0;
    const int none = screen.find(root_, kNone);
    screen.setText(none, ts2::content::formatted(noneText_, {ts2::paths::utf8Text(folder_)}));
    screen.setVisible(none, files_.empty());
    showPage(screen);
    showCanvas(screen);
}

void CustomPictureDialog::toPage(ts2::ui::Screen& screen, std::size_t page) {
    if (page != page_ && page * perPage() < files_.size()) {
        page_ = page;
        showPage(screen);
    }
}

void CustomPictureDialog::showPage(ts2::ui::Screen& screen) {
    for (const Cell& cell : cells_) {
        screen.remove(cell.window);
    }
    cells_.clear();
    const int area = screen.find(root_, kArea);
    for (std::size_t i = 0; list_ >= 0 && area >= 0 && i < perPage() && page_ * perPage() + i < files_.size(); ++i) {
        const int cell = screen.load(kScripts, kCell, 0, 0, list_);
        if (cell < 0) {
            break;
        }
        const int stepX = screen.width(cell) + marginX_, stepY = screen.height(cell) + marginY_;
        if (stepX > 0) {
            columns_ = std::clamp<std::size_t>(static_cast<std::size_t>((screen.width(area) + marginX_) / stepX), 1, columns_);
        }
        const int left = screen.x(area) + (screen.width(area) - (static_cast<int>(columns_) * stepX - marginX_)) / 2;
        const int top = screen.y(area) + (screen.height(area) - (static_cast<int>(rows_) * stepY - marginY_)) / 2;
        screen.move(cell, left + static_cast<int>(i % columns_) * stepX, top + static_cast<int>(i / columns_) * stepY);
        screen.setVisible(screen.find(cell, kCellPicture), false);
        const int button = screen.find(cell, kCellButton);
        screen.setChecked(button, chosen_ == page_ * perPage() + i);
        screen.setTip(button, ts2::paths::utf8Text(files_[page_ * perPage() + i].filename()));
        cells_.push_back({cell});
    }
    const std::size_t pages = (files_.size() + perPage() - 1) / perPage();
    screen.setVisible(screen.find(list_, kPrevious), page_ > 0);
    screen.setVisible(screen.find(list_, kNext), page_ + 1 < pages);
    bar_.set(screen, static_cast<int>(pages), 1, static_cast<int>(page_));
}

void CustomPictureDialog::update(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    if (bar_.tick(screen, milliseconds())) {
        toPage(screen, static_cast<std::size_t>(std::max(0, bar_.value())));
    }
    const auto next = std::ranges::find(cells_, false, &Cell::shown);
    const std::size_t index = page_ * perPage() + static_cast<std::size_t>(next - cells_.begin());
    if (next == cells_.end() || index >= files_.size()) {
        return;
    }
    next->shown = true;
    const auto read = ts2::content::readPictureFile(files_[index], limits_, false);
    screen.setVisible(screen.find(next->window, kCellBroken), read.tooLarge);
    const int window = screen.find(next->window, kCellPicture);
    if (window < 0 || read.picture.width == 0) {
        return;
    }
    const auto width = static_cast<std::uint32_t>(std::max(1, screen.width(window))), height = static_cast<std::uint32_t>(std::max(1, screen.height(window)));
    const std::uint32_t most = larger(screen);
    const bool shrinks = read.picture.width > width * most || read.picture.height > height * most;
    const std::uint32_t scale = shrinks ? most : 1;
    auto thumbnail = ts2::content::pictureOnCanvas(read.picture, width * scale, height * scale, PictureFormat::Fit, 0);
    if (const auto shape = screen.data().image(kImages, kCellShape); shape && shape->width > 0) {
        thumbnail = ts2::ui::cutToShape(thumbnail, *shape, screen.uiSize());
    }
    screen.setImage(window, std::move(thumbnail));
    screen.setVisible(window, true);
}

void CustomPictureDialog::showCanvas(ts2::ui::Screen& screen) {
    canvas_ = ts2::content::pictureOnCanvas(picture_.picture, canvasWidth_, canvasHeight_, format_, background_);
    if (draft_ && picture_.picture.width > 0) {
        canvas_ = ts2::content::pencilSketch(canvas_);
    }
    const int preview = screen.find(root_, kPreview);
    screen.setImage(preview, ts2::content::pictureOnCanvas(canvas_, static_cast<std::uint32_t>(std::max(1, screen.width(preview))) * larger(screen),
                                                           static_cast<std::uint32_t>(std::max(1, screen.height(preview))) * larger(screen), PictureFormat::Fill, 0));
    screen.setVisible(screen.find(root_, kTooLarge), picture_.tooLarge);
    screen.setEnabled(screen.find(root_, kAccept), chosen_.has_value() && !picture_.tooLarge);
    for (std::size_t i = 0; i < kFormats.size(); ++i) {
        screen.setChecked(screen.find(root_, kFormats[i]), static_cast<std::size_t>(format_) == i);
    }
}

bool CustomPictureDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    const bool held = bar_.holdsMouse();
    if (bar_.mouseEvent(screen, e, x, y, milliseconds())) {
        toPage(screen, static_cast<std::size_t>(std::max(0, bar_.value())));
        return true;
    }
    return held || bar_.holdsMouse();
}

CustomPictureDialog::Click CustomPictureDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return Click::None;
    }
    const std::uint32_t id = screen.id(window);
    const auto cell = std::ranges::find(cells_, screen.parent(window), &Cell::window);
    if (cell != cells_.end()) {
        const std::size_t index = page_ * perPage() + static_cast<std::size_t>(cell - cells_.begin());
        if (id == kCellButton && index < files_.size()) {
            chosen_ = index;
            picture_ = ts2::content::readPictureFile(files_[index], limits_);
            for (const Cell& other : cells_) {
                screen.setChecked(screen.find(other.window, kCellButton), other.window == cell->window);
            }
            showCanvas(screen);
        }
        return Click::None;
    }
    if (const auto format = std::ranges::find(kFormats, id); format != kFormats.end()) {
        format_ = static_cast<PictureFormat>(format - kFormats.begin());
        showCanvas(screen);
        return Click::None;
    }
    switch (id) {
    case kAccept:   return chosen_ && !picture_.tooLarge ? Click::Accept : Click::None;
    case kCancel:   return Click::Cancel;
    case kInfo:     return Click::Info;
    case kRefresh:  readFolder(screen); break;
    case kNext:     toPage(screen, page_ + 1); break;
    case kPrevious: toPage(screen, page_ > 0 ? page_ - 1 : 0); break;
    default:        break;
    }
    return Click::None;
}

} // namespace app
