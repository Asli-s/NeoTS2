#include "destination_dialog.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "dialog_fills.hpp"

#include <array>
#include <format>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xCAFE0090;
constexpr std::uint32_t kTitle = 0x7000, kGraveTitle = 0x8000, kMessage = 0xC000;
constexpr std::uint32_t kHoodList = 0x3000, kLotHeader = 0x9000, kLotList = 0x4000, kNoLots = 0xB000;
constexpr std::uint32_t kPickedName = 0xA000, kPickedDescription = 0x6000, kPicture = 0x5000, kMissingPicture = 0x500A;
constexpr std::uint32_t kOk = 0xAAAA, kCancel = 0xBBBB;
// The rows, from the script's constants table: row height and the normal and picked text colours.
constexpr int kRowHeight = 20, kRowTextX = 4;
constexpr std::uint32_t kFirstRowId = 0x00C20000, kHoodRowId = 0x00C2FFFF;  // window ids, leakcheck: ok
constexpr ListBoxRows::BarImages kBar{0x499DB772, 0xA9591035, 0xA9591040};
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1};

int addRow(ts2::ui::Screen& screen, int list, std::uint32_t id, int width, const std::string& text) {
    ts2::ui::Window row{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", id)},
                         {"area", std::format("(0,0,{},{})", width, kRowHeight)}, {"showcaption", "yes"}, {"font", "PhoneBooksListBox"},
                         {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(204,214,255)"}, {"gutters", std::format("({},0,0,0)", kRowTextX)},
                         {"align", "left"}},
                        {}};
    const int made = screen.addWindows({row}, 0, 0, list);
    screen.setText(made, text);
    return made;
}

} // namespace

bool DestinationDialog::open(ts2::ui::Screen& screen, int width, int height, const std::string& message, std::optional<Place> hood,
                             std::vector<Lot> lots, bool grave) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    lots_ = std::move(lots);
    hood_ = std::move(hood);
    paintFills(screen, root_, kScripts, kScript);
    screen.setVisible(screen.find(root_, kTitle), !grave);
    screen.setVisible(screen.find(root_, kGraveTitle), grave);
    screen.setText(screen.find(root_, kMessage), message);
    const int header = screen.find(root_, kLotHeader);
    screen.setText(header, ts2::content::formatted(screen.text(header), {hood_ ? hood_->name : std::string{}}));
    // Only the neighborhood being played is listed. Which others the game adds is not known yet.
    const int hoodList = screen.find(root_, kHoodList + 1);
    hoodList_.attach(screen, hoodList, kRowHeight, kBar);
    if (hood_) {
        hoodRow_ = addRow(screen, hoodList, kHoodRowId, hoodList_.width(), hood_->name);
        screen.setTextColor(hoodRow_, kPickedRowColor);
        hoodList_.setRows({hoodRow_});
    }
    screen.setVisible(screen.find(root_, kNoLots), lots_.empty());
    const int list = screen.find(root_, kLotList + 1);
    list_.attach(screen, list, kRowHeight, kBar);
    const int rowWidth = list_.width();
    for (std::size_t i = 0; i < lots_.size(); ++i) {
        rows_.push_back(addRow(screen, list, kFirstRowId + static_cast<std::uint32_t>(i), rowWidth, lots_[i].name));
    }
    list_.setRows(rows_);
    picked_.reset();
    showPicked(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void DestinationDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    lots_.clear();
    rows_.clear();
    hood_.reset();
    hoodRow_ = -1;
    picked_.reset();
}

void DestinationDialog::showPicked(ts2::ui::Screen& screen) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        screen.setTextColor(rows_[i], i == picked_ ? kPickedRowColor : kRowColor);
    }
    const Lot* lot = picked_ ? &lots_[*picked_] : nullptr;
    const Place* shown = lot ? lot : hood_ ? &*hood_ : nullptr;
    screen.setText(screen.find(root_, kPickedName), shown ? shown->name : std::string{});
    screen.setText(screen.find(root_, kPickedDescription), shown ? shown->description : std::string{});
    const int picture = screen.find(root_, kPicture);
    const bool hasPicture = shown && shown->picture.width > 0 && picture >= 0 && screen.width(picture) > 0 && screen.height(picture) > 0;
    if (hasPicture) {
        screen.setImage(picture, ts2::content::scaled(shown->picture, static_cast<std::uint32_t>(screen.width(picture)),
                                                      static_cast<std::uint32_t>(screen.height(picture))));
    }
    screen.setVisible(picture, hasPicture);
    screen.setVisible(screen.find(root_, kMissingPicture), !hasPicture);
    screen.setEnabled(screen.find(root_, kOk), lot != nullptr);
}

bool DestinationDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<std::int32_t>& answer) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk && picked_) {
        answer = lots_[*picked_].id;
        return true;
    }
    if (id == kCancel) {
        answer.reset();
        return true;
    }
    if (window == hoodRow_) {
        picked_.reset();
        showPicked(screen);
        return false;
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (window == rows_[i]) {
            picked_ = i;
            showPicked(screen);
            break;
        }
    }
    return false;
}

} // namespace app
