#include "lifetime_benefits_dialog.hpp"

#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <string>

namespace app {

namespace {

namespace lb = ts2::sim::lifetime_benefits;

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x0BB40008, kCellScript = 0x0BB40016;
constexpr std::uint32_t kTrackAreas[] = {0, 0xAB01, 0xAB02, 0xAB03, 0xAB04};
constexpr std::uint32_t kAspirationHeader = 0x14063051, kSecondaryHeader = 0x14063052;
constexpr std::uint32_t kRemaining = 0xA6006, kPoints = 0xAB07, kAccept = 0xA6002, kCancel = 0xA6003;
// A cell's windows: the connections to the level below, the buttons and pictures for a level to
// choose and one bought, the overlay of a level that can't be chosen and the checkmarks of a chosen
// and a bought level.
constexpr std::uint32_t kSolidLink = 0xAA01, kDottedLink = 0xAA02;
constexpr std::uint32_t kImages = 0x499DB772, kShapeImage = 0xABBA5140;  // the shape window 0xAA0A's picture
constexpr std::uint32_t kChoiceButton = 0xAA03, kBoughtButton = 0xAA04, kChoicePicture = 0xAA0C, kBoughtPicture = 0xAA0D;
constexpr std::uint32_t kDisabled = 0xAA0B, kChosenMark = 0xAA10, kBoughtMark = 0xAA11;

std::string withName(const std::string& text, const std::string& name) {
    std::string out = text;
    if (const auto at = out.find("%s"); at != std::string::npos) {
        out.replace(at, 2, name);
    }
    return out;
}

} // namespace

bool LifetimeBenefitsDialog::open(ts2::ui::Screen& screen, int width, int height, lb::State state, lb::Tables tables,
                                  const Texts& texts, const std::function<const ts2::tga::Pixels*(int)>& pictureOf) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    state_ = state;
    tables_ = std::move(tables);
    pictureOf_ = pictureOf;
    benefits_ = texts.benefits;
    shape_ = screen.data().image(kImages, kShapeImage).value_or(ts2::tga::Pixels{});
    const int remaining = screen.find(root_, kRemaining);
    screen.setText(remaining, withName(screen.text(remaining), texts.name));
    screen.setText(screen.find(root_, kAspirationHeader), texts.aspiration);
    screen.setText(screen.find(root_, kSecondaryHeader), texts.secondary);
    // Each track stacks its cells from the top, level 4 first.
    for (int track = 1; track <= lb::kTracks; ++track) {
        const int area = screen.find(root_, kTrackAreas[track]);
        int y = 0;
        for (int level = lb::kLevels; level >= 1; --level) {
            const int cell = screen.load(kScripts, kCellScript, 0, y, area);
            cells_[static_cast<std::size_t>(track)][static_cast<std::size_t>(level)] = cell;
            if (cell >= 0) {
                y += screen.height(cell);
            }
        }
    }
    refresh(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    popup_.attach(screen);
    secondaryAsked_ = secondaryDropped_ = false;
    return true;
}

void LifetimeBenefitsDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    popup_.remove(screen);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    cells_ = {};
    pictureOf_ = nullptr;
    secondaryAsked_ = secondaryDropped_ = false;
}

void LifetimeBenefitsDialog::refresh(ts2::ui::Screen& screen) {
    for (int track = 1; track <= lb::kTracks; ++track) {
        for (int level = 1; level <= lb::kLevels; ++level) {
            const int cell = cells_[static_cast<std::size_t>(track)][static_cast<std::size_t>(level)];
            if (cell < 0) {
                continue;
            }
            const bool bought = level <= state_.saved[static_cast<std::size_t>(track)];
            const bool chosen = lb::chosen(state_, track, level);
            const bool can = lb::canChoose(state_, tables_, track, level);
            const int choice = screen.find(cell, kChoiceButton), boughtButton = screen.find(cell, kBoughtButton);
            screen.setVisible(choice, !bought);
            screen.setVisible(boughtButton, bought);
            const int button = bought ? boughtButton : choice;
            screen.setChecked(button, chosen);
            screen.setEnabled(button, can);
            // A blocked track and a level with no benefit show no picture.
            const int index = lb::benefitIndex(tables_, track, level, state_.primary, state_.secondary);
            const ts2::tga::Pixels* picture = (track >= 3 && state_.aspirationTracksBlocked()) || index <= 0 || !pictureOf_ ? nullptr : pictureOf_(index);
            const int choicePicture = screen.find(cell, kChoicePicture), boughtPicture = screen.find(cell, kBoughtPicture);
            const int shown = bought ? boughtPicture : choicePicture;
            screen.setVisible(bought ? choicePicture : boughtPicture, false);
            screen.setVisible(shown, picture != nullptr);
            if (picture != nullptr) {
                screen.setImage(shown, shape_.width != 0 ? ts2::ui::cutToShape(*picture, shape_, screen.uiSize()) : *picture);
            }
            screen.setVisible(screen.find(cell, kChosenMark), chosen && !bought);
            screen.setVisible(screen.find(cell, kBoughtMark), bought);
            screen.setVisible(screen.find(cell, kDisabled), !can && !bought);
            screen.setVisible(screen.find(cell, kSolidLink), (can || chosen) && level >= 2);
            screen.setVisible(screen.find(cell, kDottedLink), !(can || chosen) && level >= 2);
        }
    }
    screen.setText(screen.find(root_, kPoints), std::to_string(state_.points));
}

void LifetimeBenefitsDialog::mouseAt(ts2::ui::Screen& screen, int x, int y) {
    if (root_ < 0) {
        return;
    }
    // The button the mouse is over, with its track and level. A bought level's picture lies over
    // its button, so the button's area counts, not the window under the mouse.
    int button = -1, track = 0, level = 0;
    for (int t = 1; t <= lb::kTracks && button < 0; ++t) {
        for (int l = 1; l <= lb::kLevels && button < 0; ++l) {
            const int cell = cells_[static_cast<std::size_t>(t)][static_cast<std::size_t>(l)];
            if (cell < 0) {
                continue;
            }
            for (const std::uint32_t id : {kChoiceButton, kBoughtButton}) {
                const int w = screen.find(cell, id);
                if (w < 0 || !screen.visible(w) || button >= 0) {
                    continue;
                }
                const auto [left, top] = screen.position(w);
                if (x >= left && y >= top && x < left + screen.width(w) && y < top + screen.height(w)) {
                    button = w;
                    track = t;
                    level = l;
                }
            }
        }
    }
    if (button == popup_.button()) {
        return;
    }
    popup_.hide();
    // The aspiration tracks show none while blocked, nor does the secondary track above its first
    // level while there is no secondary aspiration.
    if (button < 0 || (track >= 3 && state_.aspirationTracksBlocked()) || (track == 4 && level >= 2 && state_.secondary < 0)) {
        return;
    }
    const int index = lb::benefitIndex(tables_, track, level, state_.primary, state_.secondary);
    if (index <= 0) {
        return;
    }
    // STR# 0x95 holds each benefit's line at its index - 1.
    const std::string line = static_cast<std::size_t>(index) <= benefits_.size() ? benefits_[static_cast<std::size_t>(index - 1)] : "";
    popup_.show(screen, button, line, pictureOf_ ? pictureOf_(index) : nullptr, shape_);
}

void LifetimeBenefitsDialog::secondaryChosen(ts2::ui::Screen& screen, int aspiration, const std::string& header) {
    if (root_ < 0) {
        return;
    }
    if (aspiration >= 0) {
        state_.secondary = aspiration;
        screen.setText(screen.find(root_, kSecondaryHeader), header);
        lb::choose(state_, tables_, 4, 1, true);
    }
    refresh(screen);
}

bool LifetimeBenefitsDialog::takeSecondaryDropped(ts2::ui::Screen& screen, const std::string& header) {
    if (!std::exchange(secondaryDropped_, false)) {
        return false;
    }
    state_.secondary = -1;
    screen.setText(screen.find(root_, kSecondaryHeader), header);
    refresh(screen);
    return true;
}

bool LifetimeBenefitsDialog::clicked(ts2::ui::Screen& screen, int window, bool& accepted) {
    if (root_ < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kAccept || id == kCancel) {
        accepted = id == kAccept;
        return true;
    }
    for (int track = 1; track <= lb::kTracks; ++track) {
        for (int level = 1; level <= lb::kLevels; ++level) {
            const int cell = cells_[static_cast<std::size_t>(track)][static_cast<std::size_t>(level)];
            if (cell < 0 || window != screen.find(cell, kChoiceButton) || !lb::canChoose(state_, tables_, track, level)) {
                continue;
            }
            const bool checked = !lb::chosen(state_, track, level);
            // The secondary track's first level is the secondary aspiration: choosing it asks the
            // chooser first, taking it back drops the aspiration.
            if (track == 4 && level == 1 && checked) {
                secondaryAsked_ = true;
                return false;
            }
            lb::choose(state_, tables_, track, level, checked);
            if (track == 4 && level == 1 && !checked && state_.secondary >= 0) {
                secondaryDropped_ = true;
            }
            refresh(screen);
            return false;
        }
    }
    return false;
}

} // namespace app
