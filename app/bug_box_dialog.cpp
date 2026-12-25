#include "bug_box_dialog.hpp"

#include "content/ui_meters.hpp"
#include "dialog_fills.hpp"

#include <cstddef>
#include <string>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x0BB40019, kImages = 0x499DB772;
constexpr std::uint32_t kPrevious = 0x1004, kNext = 0x1005, kAccept = 0xAAAA, kTitle = 0x1000, kCount = 0x2000;
constexpr std::uint32_t kPages[] = {0xA001, 0xA002, 0xA003};
constexpr std::uint32_t kMeter = 0x3000, kMeterBar = 0x3, kMeterFill = 0x8E900155, kMeterGradient = 0x8E900165;
constexpr std::uint32_t kUiText = 0x7FA7DC7C, kCountText = 0x00C00001;  // string ids, leakcheck: ok
constexpr int kBugsPerPage = 10;

void replaceNumber(std::string& text, int number) {
    if (const auto at = text.find("%u"); at != std::string::npos) {
        text.replace(at, 2, std::to_string(number));
    }
}

} // namespace

bool BugBoxDialog::isCaught(const Caught& caught, int bug) {
    if (bug < 10) {
        return (caught.beetlesAndButterflies >> (bug + 5) & 1) != 0;
    }
    if (bug < 15) {
        return (caught.butterfliesAndSpiders >> bug & 1) != 0;
    }
    if (bug < 20) {
        return (caught.beetlesAndButterflies >> (bug - 15) & 1) != 0;
    }
    return bug < kBugs && (caught.butterfliesAndSpiders >> (bug - 20) & 1) != 0;
}

bool BugBoxDialog::open(ts2::ui::Screen& screen, int width, int height, const std::string& title, const Caught& caught) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    for (std::size_t i = 0; i < pages_.size(); ++i) {
        pages_[i] = screen.find(root_, kPages[i]);
    }
    int count = 0;
    for (int bug = 0; bug < kBugs; ++bug) {
        const int page = pages_[static_cast<std::size_t>(bug / kBugsPerPage)];
        const bool has = isCaught(caught, bug);
        count += has ? 1 : 0;
        // Each bug has two pictures, the outline and then the bug.
        const auto outline = static_cast<std::uint32_t>(2 * bug + 1);
        screen.setVisible(screen.find(page, outline), !has);
        screen.setVisible(screen.find(page, outline + 1), has);
    }
    screen.setText(screen.find(root_, kTitle), title);
    std::string line = screen.data().text(kUiText, kCountText);
    replaceNumber(line, count);
    replaceNumber(line, kBugs);
    screen.setText(screen.find(root_, kCount), line);
    const auto fill = screen.data().image(kImages, kMeterFill), gradient = screen.data().image(kImages, kMeterGradient);
    if (const int bar = screen.find(screen.find(root_, kMeter), kMeterBar); bar >= 0 && fill && gradient && gradient->height > 0) {
        const int row = ts2::content::meterRow(count, 0, kBugs, static_cast<int>(gradient->height));
        screen.setImage(bar, ts2::content::paintBar(*fill, *gradient, row));
    }
    page_ = 0;
    showPage(screen);
    return true;
}

void BugBoxDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
}

void BugBoxDialog::showPage(ts2::ui::Screen& screen) {
    const int last = static_cast<int>(pages_.size()) - 1;
    for (int i = 0; i <= last; ++i) {
        screen.setVisible(pages_[static_cast<std::size_t>(i)], i == page_);
    }
    screen.setEnabled(screen.find(root_, kPrevious), page_ > 0);
    screen.setEnabled(screen.find(root_, kNext), page_ < last);
}

bool BugBoxDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    if (window == screen.find(root_, kPrevious) && page_ > 0) {
        --page_;
        showPage(screen);
    } else if (window == screen.find(root_, kNext) && page_ + 1 < static_cast<int>(pages_.size())) {
        ++page_;
        showPage(screen);
    }
    return window == screen.find(root_, kAccept);
}

} // namespace app
