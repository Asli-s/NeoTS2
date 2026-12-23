#include "gift_codes_dialog.hpp"

#include "content/ui_data.hpp"
#include "dialog_fills.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace pf = ts2::platform;

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kListScript = 0xFEED3200, kCellScript = 0xFEED3201, kNameScript = 0xFEED3202, kCodeScript = 0xFEED3204;
constexpr std::uint32_t kPrevious = 0x1004, kNext = 0x1005, kCells = 0x1006, kNothingYet = 0x55551002, kConstants = 0x3000;
constexpr std::uint32_t kEnterCode = 0x2000, kAccept = 0x11111111, kClose = 0x22222222;
constexpr std::uint32_t kCellPicture = 0x55550001, kCellName = 0x100A, kCellCode = 0x100B, kCellNameButton = 0x55551112;
constexpr std::uint32_t kText = 1;
// Capped so a broken script can't load an unbounded page of cells.
constexpr int kMostRows = 16;

// String ids, leakcheck: ok
constexpr std::uint32_t kPetsText = 0x7F96C284, kNeighborhoodText = 0x7F3A262A, kUiText = 0x7FA7DC7C;
constexpr std::uint32_t kWrongCode = 0xE6 << 16 | 0x0C, kWrongLetters = 0xD7 << 16 | 0x0E, kGeneratedCode = 0xD7 << 16 | 0x0D;
constexpr std::uint32_t kOkText = 0x8E << 16 | 0x01, kMessageOk = 2;

} // namespace

bool GiftCodesDialog::open(ts2::ui::Screen& screen, int width, int height, ts2::content::GiftRewards& rewards) {
    close(screen);
    list_ = screen.load(kScripts, kListScript, 0, 0);
    if (list_ < 0) {
        return false;
    }
    rewards_ = &rewards;
    width_ = width;
    height_ = height;
    page_ = 0;
    rows_ = static_cast<std::size_t>(
        std::clamp(ts2::ui::Screen::constantOf(screen.childTexts(screen.find(list_, kConstants)), "kCollapsedRows", 6), 1, kMostRows));
    modalBefore_ = screen.modal();
    paintFills(screen, list_, kScripts, kListScript);
    screen.move(list_, (width - screen.width(list_)) / 2, (height - screen.height(list_)) / 2);
    screen.raise(list_);
    screen.setModal(list_);
    showPage(screen);
    return true;
}

void GiftCodesDialog::close(ts2::ui::Screen& screen) {
    closeEntry(screen);
    if (list_ < 0) {
        return;
    }
    screen.remove(list_);
    screen.setModal(modalBefore_);
    list_ = modalBefore_ = -1;
    cells_.clear();
    shown_.clear();
    rewards_ = nullptr;
}

void GiftCodesDialog::showPage(ts2::ui::Screen& screen) {
    for (const int cell : cells_) {
        screen.remove(cell);
    }
    cells_.clear();
    shown_.clear();
    std::vector<const ts2::content::GiftRewards::State*> unlocked;
    for (const auto& state : rewards_->states()) {
        if (state.unlocked) {
            unlocked.push_back(&state);
        }
    }
    const int area = screen.find(list_, kCells);
    const std::size_t first = page_ * rows_, last = std::min(unlocked.size(), first + rows_);
    for (std::size_t i = first; area >= 0 && i < last; ++i) {
        const auto& state = *unlocked[i];
        const int cell = screen.load(kScripts, kCellScript, 0, 0, area);
        if (cell < 0) {
            break;
        }
        screen.move(cell, (screen.width(area) - screen.width(cell)) / 2, static_cast<int>(i - first) * screen.height(cell));
        if (auto picture = screen.data().image(kImages, state.reward.icon)) {
            screen.setImage(screen.find(cell, kCellPicture), std::move(*picture));
        }
        const std::string kind = screen.data().text(state.reward.textGroup, std::uint32_t{state.reward.textSet} << 16 | state.reward.textNumber);
        screen.setText(screen.find(cell, kCellName), state.name.empty() ? kind : state.name + " " + kind);
        std::string line = screen.data().text(kNeighborhoodText, kGeneratedCode);
        if (const std::size_t at = line.find("%s"); at != std::string::npos) {
            line.replace(at, 2, ts2::content::makeGiftCode(state.reward.id, state.name));
        }
        screen.setText(screen.find(cell, kCellCode), line);
        cells_.push_back(cell);
        shown_.push_back(state.reward.id);
    }
    screen.setVisible(screen.find(list_, kNothingYet), unlocked.empty());
    screen.setVisible(screen.find(list_, kPrevious), page_ > 0);
    screen.setVisible(screen.find(list_, kNext), last < unlocked.size());
}

void GiftCodesDialog::openEntry(ts2::ui::Screen& screen, std::uint32_t script, std::size_t mostCharacters) {
    entry_ = screen.load(kScripts, script, 0, 0);
    if (entry_ < 0) {
        return;
    }
    paintFills(screen, entry_, kScripts, script);
    screen.move(entry_, (width_ - screen.width(entry_)) / 2, (height_ - screen.height(entry_)) / 2);
    const int box = screen.find(entry_, kText);
    const std::string hint = screen.text(box);
    text_.attach(screen, box, mostCharacters, true);
    text_.setText(screen, hint);
    screen.raise(entry_);
    screen.setModal(entry_);
    text_.selectAll(screen);
}

void GiftCodesDialog::closeEntry(ts2::ui::Screen& screen) {
    message_.close(screen);
    if (entry_ < 0) {
        return;
    }
    text_.unfocus(screen);
    screen.remove(entry_);
    entry_ = named_ = -1;
    screen.setModal(list_);
}

void GiftCodesDialog::acceptEntry(ts2::ui::Screen& screen) {
    const bool taken = named_ >= 0 ? rewards_->rename(named_, text_.text()) : rewards_->unlockCode(text_.text());
    if (!taken) {
        const std::string why = named_ >= 0 ? screen.data().text(kNeighborhoodText, kWrongLetters) : screen.data().text(kPetsText, kWrongCode);
        message_.open(screen, width_, height_, {}, why, {{kMessageOk, screen.data().text(kUiText, kOkText)}});
        return;
    }
    closeEntry(screen);
    showPage(screen);
}

void GiftCodesDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (list_ < 0 || window < 0) {
        return;
    }
    if (message_.isOpen()) {
        if (message_.clicked(screen, window)) {
            message_.close(screen);
        }
        return;
    }
    const std::uint32_t id = screen.id(window);
    if (entry_ >= 0) {
        if (id == kAccept) {
            acceptEntry(screen);
        } else if (id == kClose) {
            closeEntry(screen);
        }
        return;
    }
    if (const auto cell = std::find(cells_.begin(), cells_.end(), screen.parent(window)); id == kCellNameButton && cell != cells_.end()) {
        named_ = shown_[static_cast<std::size_t>(cell - cells_.begin())];
        openEntry(screen, kNameScript, ts2::content::kGiftNameLength);
    } else if (id == kEnterCode) {
        openEntry(screen, kCodeScript, ts2::content::kGiftCodeLength);
    } else if (id == kClose) {
        close(screen);
    } else if (id == kPrevious && page_ > 0) {
        --page_;
        showPage(screen);
    } else if (id == kNext) {
        ++page_;
        showPage(screen);
    }
}

bool GiftCodesDialog::event(ts2::ui::Screen& screen, const pf::Event& e, int x, int y) {
    using Type = pf::Event::Type;
    if (list_ < 0) {
        return false;
    }
    const bool key = e.type == Type::KeyDown, left = e.button == pf::MouseButton::Left;
    const bool enter = key && !e.repeat && e.key == pf::Key::Return, escape = key && !e.repeat && e.key == pf::Key::Escape;
    if (message_.isOpen()) {
        if (enter || escape) {
            message_.close(screen);
        }
        return key || e.type == Type::Text;
    }
    if (entry_ < 0) {
        if (escape) {
            close(screen);
        }
        return key || e.type == Type::Text;
    }
    if (escape) {
        closeEntry(screen);
    } else if (enter) {
        acceptEntry(screen);
    } else if (key) {
        text_.key(screen, e.key, e.shift, e.ctrl);
    } else if (e.type == Type::Text) {
        text_.type(screen, e.text);
    } else if (e.type == Type::MouseDown && left) {
        const bool inBox = text_.mouseDown(screen, x, y, pf::ticksNs() / 1'000'000, e.shift);
        if (inBox) {
            pf::startTextInput();
        }
        return inBox;
    } else if (e.type == Type::MouseMotion || (e.type == Type::MouseUp && left)) {
        const bool held = text_.holdsMouse();
        if (e.type == Type::MouseUp) {
            text_.mouseUp(screen, x, y);
        } else {
            text_.mouseMove(screen, x, y);
        }
        return held;
    } else {
        return false;
    }
    return true;
}

void GiftCodesDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (entry_ >= 0) {
        text_.tick(screen, ms);
    }
}

} // namespace app
