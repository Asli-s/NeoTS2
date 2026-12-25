#include "novel_dialog.hpp"

#include "dialog_fills.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x0BB40020, kPlotCell = 0x0BB40022, kCoverCell = 0x0BB40023;
constexpr std::uint32_t kAccept = 0xA6002, kCancel = 0xA6003, kPicked = 0x2001;
constexpr std::uint32_t kPreviousPlot = 0x1004, kNextPlot = 0x1005, kPlots = 0x1006;
constexpr std::uint32_t kPreviousCover = 0x1014, kNextCover = 0x1015, kCoverArea = 0x1016;
constexpr std::uint32_t kCellButton = 5, kCellPicture = 6;
constexpr int kRows = 3, kPlotGap = 5, kCoverGap = 25, kPickedGap = 28;

constexpr std::uint32_t lastPage(std::uint32_t count, std::uint32_t perPage) { return (count - 1) / perPage; }

} // namespace

int NovelDialog::addCell(ts2::ui::Screen& screen, std::uint32_t script, int area, int x, int y) {
    return area >= 0 ? screen.load(kScripts, script, x, y, area) : -1;
}

bool NovelDialog::open(ts2::ui::Screen& screen, int width, int height, PictureOf pictureOf) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    pictureOf_ = std::move(pictureOf);
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    previousPlot_ = screen.find(root_, kPreviousPlot);
    nextPlot_ = screen.find(root_, kNextPlot);
    previousCover_ = screen.find(root_, kPreviousCover);
    nextCover_ = screen.find(root_, kNextCover);
    // The plot pictures run down each column, then across.
    const int plots = screen.find(root_, kPlots), covers = screen.find(root_, kCoverArea), picked = screen.find(root_, kPicked);
    for (int i = 0, x = 0, y = 0; i < static_cast<int>(kPlotPage); ++i) {
        const int cell = plotCells_[i] = addCell(screen, kPlotCell, plots, x, y);
        y += screen.height(cell) + kPlotGap;
        if (i % kRows == kRows - 1) {
            x += screen.width(cell);
            y = 0;
        }
    }
    int at = 0;
    for (int& cell : coverCells_) {
        cell = addCell(screen, kCoverCell, covers, 0, at);
        at += screen.height(cell) + kCoverGap;
    }
    at = 0;
    for (int& cell : pickedCells_) {
        cell = addCell(screen, kPlotCell, picked, at, 0);
        at += screen.width(cell) + kPickedGap;
    }
    show(screen);
    return true;
}

void NovelDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    pictureOf_ = nullptr;
    picked_.clear();
    cover_.reset();
    plotPage_ = coverPage_ = 0;
}

void NovelDialog::showPicture(ts2::ui::Screen& screen, int cell, std::uint32_t picture) {
    const int image = screen.find(cell, kCellPicture);
    const auto* pixels = picture != 0 && pictureOf_ ? pictureOf_(picture, static_cast<std::uint32_t>(screen.width(image)), static_cast<std::uint32_t>(screen.height(image))) : nullptr;
    if (pixels != nullptr) {
        screen.setImage(image, *pixels);
    }
    screen.setVisible(image, pixels != nullptr);
}

void NovelDialog::show(ts2::ui::Screen& screen) {
    for (std::uint32_t i = 0; i < kPlotPage; ++i) {
        const std::uint32_t picture = plotPage_ * kPlotPage + i + 1;
        screen.setVisible(plotCells_[i], picture <= kPlotPictures);
        showPicture(screen, plotCells_[i], picture <= kPlotPictures ? picture : 0);
    }
    for (std::uint32_t i = 0; i < kCoverPage; ++i) {
        const std::uint32_t cover = coverPage_ * kCoverPage + i;
        screen.setVisible(coverCells_[i], cover < kCovers);
        showPicture(screen, coverCells_[i], cover < kCovers ? kFirstCover + cover : 0);
        screen.setChecked(screen.find(coverCells_[i], kCellButton), cover_ == cover);
    }
    for (std::size_t i = 0; i < kPlotLength; ++i) {
        showPicture(screen, pickedCells_[i], i < picked_.size() ? picked_[i] : 0);
    }
    screen.setEnabled(previousPlot_, plotPage_ > 0);
    screen.setEnabled(nextPlot_, plotPage_ < lastPage(kPlotPictures, kPlotPage));
    screen.setEnabled(previousCover_, coverPage_ > 0);
    screen.setEnabled(nextCover_, coverPage_ < lastPage(kCovers, kCoverPage));
    screen.setEnabled(screen.find(root_, kAccept), picked_.size() == kPlotLength && cover_.has_value());
}

bool NovelDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<Answer>& answer) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    if (window == screen.find(root_, kCancel)) {
        return true;
    }
    if (window == screen.find(root_, kAccept)) {
        if (picked_.size() != kPlotLength || !cover_) {
            return false;
        }
        answer.emplace();
        for (const std::uint32_t picture : picked_) {
            answer->plot.push_back(static_cast<std::int16_t>(picture));
        }
        answer->cover = static_cast<std::int16_t>(*cover_);
        return true;
    }
    if (window == previousPlot_ && plotPage_ > 0) {
        --plotPage_;
    } else if (window == nextPlot_ && plotPage_ < lastPage(kPlotPictures, kPlotPage)) {
        ++plotPage_;
    } else if (window == previousCover_ && coverPage_ > 0) {
        --coverPage_;
    } else if (window == nextCover_ && coverPage_ < lastPage(kCovers, kCoverPage)) {
        ++coverPage_;
    }
    const auto cellOf = [&](const auto& cells) {
        return static_cast<std::size_t>(std::find_if(cells.begin(), cells.end(), [&](int cell) { return window == screen.find(cell, kCellButton); }) - cells.begin());
    };
    if (const std::size_t i = cellOf(plotCells_); i < kPlotPage && picked_.size() < kPlotLength) {
        picked_.push_back(plotPage_ * kPlotPage + static_cast<std::uint32_t>(i) + 1);
    } else if (const std::size_t c = cellOf(coverCells_); c < kCoverPage) {
        cover_ = coverPage_ * kCoverPage + static_cast<std::uint32_t>(c);
    } else if (const std::size_t p = cellOf(pickedCells_); p < picked_.size()) {
        // A picked picture clicked goes, and the ones after it move up.
        picked_.erase(picked_.begin() + static_cast<std::ptrdiff_t>(p));
    }
    show(screen);
    return false;
}

} // namespace app
