#include "place_lot_dialog.hpp"

#include <algorithm>
#include <string_view>

namespace app {

namespace {

constexpr std::uint32_t kScriptGroup = 0xA99D8A11, kRenameScript = 0x49001035, kLotTypeScript = 0x49001002;
constexpr std::uint32_t kResidential = 0x1, kCommunity = 0x2, kNameBox = 0x3, kOk = 0xA000, kCancel = 0xA001;
// Both scripts' name boxes hold at most 30 characters (maxtext). Rename takes a longer name it
// starts with.
constexpr std::size_t kMaxCharacters = 30, kMaxOfQuestion = 36;
constexpr int kHouseWidth = 32;

std::string_view trimmed(std::string_view s) {
    const auto first = s.find_first_not_of(' ');
    if (first == std::string_view::npos) {
        return {};
    }
    return s.substr(first, s.find_last_not_of(' ') - first + 1);
}

bool holdsAny(std::string_view s, std::string_view characters) { return s.find_first_of(characters) != std::string_view::npos; }

std::size_t characters(const std::string& text) {
    std::size_t n = 0;
    for (const char c : text) {
        n += (static_cast<unsigned char>(c) & 0xC0) != 0x80 ? 1 : 0;
    }
    return n;
}

} // namespace

bool renameAllowed(const std::string& name) { return !trimmed(name).empty() && !holdsAny(name, "<>:\\/\"|*?[];"); }

bool lotTypeNameAllowed(const std::string& name) { return !holdsAny(name, "\\/:*?<>|;"); }

bool PlaceLotDialog::open(ts2::ui::Screen& screen, int width, int height, Kind kind, const std::string& text, const std::string& question) {
    close(screen);
    root_ = screen.load(kScriptGroup, kind == Kind::Rename ? kRenameScript : kLotTypeScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    if (!question.empty()) {
        for (const int child : screen.children(root_)) {
            const bool house = screen.width(child) == kHouseWidth && screen.text(child).empty();
            if (screen.id(child) == 0 && house) {
                screen.setVisible(child, false);
            } else if (screen.id(child) == 0 && !screen.text(child).empty()) {
                screen.setText(child, question);
            }
        }
    }
    kind_ = kind;
    modalBefore_ = screen.modal();
    community_ = false;
    screen.setChecked(screen.find(root_, kResidential), true);
    screen.setChecked(screen.find(root_, kCommunity), false);
    box_.attach(screen, screen.find(root_, kNameBox), std::max(question.empty() ? kMaxCharacters : kMaxOfQuestion, characters(text)), true);
    box_.setText(screen, text);
    box_.selectAll(screen);
    prompt_ = kind == Kind::ChooseLotType;
    // Choose Lot Type opens with OK closed, Rename with it open.
    okOpen_ = kind == Kind::Rename;
    screen.setEnabled(screen.find(root_, kOk), okOpen_);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void PlaceLotDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    box_.unfocus(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
}

PlaceLotDialog::Answer PlaceLotDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return Answer::None;
    }
    bool inside = false;
    for (int w = window; w >= 0 && !inside; w = screen.parent(w)) {
        inside = w == root_;
    }
    if (!inside) {
        return Answer::None;
    }
    switch (screen.id(window)) {
    case kResidential:
    case kCommunity:
        if (kind_ == Kind::ChooseLotType) {
            community_ = screen.id(window) == kCommunity;
            screen.setChecked(screen.find(root_, kResidential), !community_);
            screen.setChecked(screen.find(root_, kCommunity), community_);
        }
        return Answer::None;
    case kOk: return okOpen_ ? Answer::Ok : Answer::None;
    case kCancel: return Answer::Cancel;
    default: return Answer::None;
    }
}

bool PlaceLotDialog::mouseDown(ts2::ui::Screen& screen, int x, int y, std::uint64_t ms, bool shift) {
    if (root_ < 0 || !box_.mouseDown(screen, x, y, ms, shift)) {
        return false;
    }
    clearPrompt(screen);
    return true;
}

PlaceLotDialog::Answer PlaceLotDialog::type(ts2::ui::Screen& screen, const std::string& typed) {
    if (root_ < 0) {
        return Answer::None;
    }
    clearPrompt(screen);
    box_.type(screen, typed);
    updateOk(screen);
    return Answer::None;
}

PlaceLotDialog::Answer PlaceLotDialog::key(ts2::ui::Screen& screen, const ts2::platform::Event& e) {
    using ts2::platform::Key;
    if (root_ < 0) {
        return Answer::None;
    }
    if (e.key == Key::Escape) {
        return Answer::Cancel;
    }
    if (e.key == Key::Return) {
        return okOpen_ ? Answer::Ok : Answer::None;
    }
    // Any key but Shift, Ctrl and Alt themselves (Windows keys 0x10 to 0x12) clears the starting text first.
    constexpr std::uint16_t kShiftKey = 0x10, kAltKey = 0x12;
    if (e.key != Key::Shift && (e.systemKey < kShiftKey || e.systemKey > kAltKey)) {
        clearPrompt(screen);
    }
    box_.key(screen, e.key, e.shift, e.ctrl);
    updateOk(screen);
    return Answer::None;
}

void PlaceLotDialog::refuseOk(ts2::ui::Screen& screen) {
    okOpen_ = false;
    screen.setEnabled(screen.find(root_, kOk), false);
}

void PlaceLotDialog::updateOk(ts2::ui::Screen& screen) {
    okOpen_ = kind_ == Kind::Rename ? renameAllowed(box_.text()) : !trimmed(box_.text()).empty();
    screen.setEnabled(screen.find(root_, kOk), okOpen_);
}

void PlaceLotDialog::clearPrompt(ts2::ui::Screen& screen) {
    if (prompt_) {
        prompt_ = false;
        box_.replaceText(screen, {});
        updateOk(screen);
    }
}

} // namespace app
