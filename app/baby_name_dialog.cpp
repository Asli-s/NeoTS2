#include "baby_name_dialog.hpp"

#include "content/ui_text.hpp"
#include "edit_text.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScriptGroup = 0xA99D8A11, kScript = 0x2D91050A;
constexpr std::uint32_t kOk = 0xA000, kCancel = 0xA001;
// The text some languages write the family's name in.
constexpr std::uint32_t kArrivalText = 0x8DC2D562;
constexpr std::uint32_t kFirstBox = 0x01, kFirstGirlIcon = 0x1A, kFirstBoyIcon = 0x2A;
// The script's boxes hold at most 18 characters (maxtext).
constexpr std::size_t kMaxCharacters = 18;
// The panels the game hides before it shows one. The script hides the others itself.
constexpr std::array<std::uint32_t, 13> kPanels{0xCDC2CAA4, 0xCDC2CAA5, 0xCDC2CAA6, 0xCDC2CAA7, 0xCDC2CAA8, 0xCDC2CAA9, 0xCDC2CAAA,
                                                0xCDC2CAAB, 0xCDC2CAAC, 0xCDC2CAAD, 0xCDC2CAAE, 0xCDC2CAAF, 0xCDC2CAB0};

using edit_text::next;
using edit_text::previous;

// A window's top left on the screen.
std::array<int, 2> screenCorner(const ts2::ui::Screen& screen, int window) {
    std::array<int, 2> at{0, 0};
    for (int w = window; w >= 0; w = screen.parent(w)) {
        at[0] += screen.x(w);
        at[1] += screen.y(w);
    }
    return at;
}

} // namespace

bool BabyNameDialog::open(ts2::ui::Screen& screen, int width, int height, const Naming& naming) {
    close(screen);
    root_ = screen.load(kScriptGroup, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    const int panel = screen.find(root_, naming.panel.id);
    if (panel < 0) {
        screen.remove(root_);
        root_ = -1;
        return false;
    }
    modalBefore_ = screen.modal();
    for (const std::uint32_t id : kPanels) {
        screen.setVisible(screen.find(root_, id), false);
    }
    screen.setVisible(panel, true);
    ok_ = screen.find(panel, kOk);
    if (const int arrival = screen.find(panel, kArrivalText); arrival >= 0) {
        screen.setText(arrival, ts2::content::formatted(screen.text(arrival), {naming.surname}));
    }
    boxes_.clear();
    for (std::size_t i = 0; i < naming.sims.size(); ++i) {
        Box box;
        if (!naming.sims[i]) {
            boxes_.push_back(std::move(box));
            continue;
        }
        const Sim& sim = *naming.sims[i];
        const auto n = static_cast<std::uint32_t>(i);
        box.window = screen.find(panel, kFirstBox + n);
        // A rename leaves the icons alone, so a spectral cat's window shows both, as in the game.
        if (!naming.panel.renames) {
            screen.setVisible(screen.find(panel, kFirstGirlIcon + n), sim.female);
            screen.setVisible(screen.find(panel, kFirstBoyIcon + n), !sim.female);
        }
        box.name = naming.panel.keepsText ? screen.text(box.window) : sim.firstName;
        box.anchor = 0;
        box.caret = box.name.size();
        screen.setText(box.window, box.name);
        boxes_.push_back(std::move(box));
    }
    // The root takes the shown panel's size, as the game sizes it, so the mouse reaches the panel's
    // OK button below the script's smaller root area.
    screen.resize(root_, screen.width(panel), screen.height(panel));
    screen.move(root_, (width - screen.width(panel)) / 2, (height - screen.height(panel)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    focus(screen, 0);
    ts2::platform::startTextInput();
    return true;
}

void BabyNameDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    ts2::platform::stopTextInput();
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    ok_ = -1;
    modalBefore_ = -1;
    boxes_.clear();
    dragging_ = false;
}

std::optional<bool> BabyNameDialog::clicked(const ts2::ui::Screen& screen, int window) const {
    if (root_ < 0 || window < 0 || !screen.visible(window)) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    return id == kOk || id == kCancel ? std::optional(id == kOk) : std::nullopt;
}

bool BabyNameDialog::takesNames() const {
    return std::ranges::all_of(boxes_, [](const Box& box) { return box.window < 0 || ts2::sim::takesName(box.name); });
}

std::vector<std::string> BabyNameDialog::names() const {
    // Sims past the panel's boxes keep their names.
    std::size_t count = boxes_.size();
    while (count > 0 && boxes_[count - 1].window < 0) {
        --count;
    }
    std::vector<std::string> out;
    for (std::size_t i = 0; i < count; ++i) {
        out.push_back(boxes_[i].name);
    }
    return out;
}

void BabyNameDialog::mouseDown(ts2::ui::Screen& screen, int x, int y) {
    for (std::size_t i = 0; i < boxes_.size(); ++i) {
        const int window = boxes_[i].window;
        if (window < 0) {
            continue;
        }
        const auto [bx, by] = screenCorner(screen, window);
        if (x >= bx && y >= by && x < bx + screen.width(window) && y < by + screen.height(window)) {
            boxes_[i].caret = boxes_[i].anchor = screen.textIndexAt(window, x);
            dragging_ = true;
            focus(screen, i);
            return;
        }
    }
}

void BabyNameDialog::mouseMoved(ts2::ui::Screen& screen, int x, int) {
    if (dragging_ && focus_ < boxes_.size()) {
        boxes_[focus_].caret = screen.textIndexAt(boxes_[focus_].window, x);
        show(screen, focus_);
    }
}

void BabyNameDialog::text(ts2::ui::Screen& screen, const std::string& typed) {
    if (focus_ >= boxes_.size() || boxes_[focus_].window < 0) {
        return;
    }
    Box& box = boxes_[focus_];
    const std::size_t begin = std::min(box.anchor, box.caret);
    const std::size_t end = box.caret == box.anchor && box.overwrite ? next(box.name, box.caret) : std::max(box.anchor, box.caret);
    const std::string nameBefore = box.name;
    box.replace(begin, end, edit_text::typedPart(typed, edit_text::roomFor(box.name, begin, end, kMaxCharacters)));
    showEdited(screen, focus_, nameBefore);
}

void BabyNameDialog::key(ts2::ui::Screen& screen, ts2::platform::Key key, bool ctrl) {
    using ts2::platform::Key;
    if (focus_ >= boxes_.size() || boxes_[focus_].window < 0) {
        return;
    }
    Box& box = boxes_[focus_];
    const std::pair before(box.anchor, box.caret);
    const std::string nameBefore = box.name;
    switch (key) {
    case Key::Backspace:
        if (!eraseSelection() && box.caret > 0) {
            box.replace(previous(box.name, box.caret), box.caret, {});
        }
        break;
    case Key::Delete:
        if (!eraseSelection() && box.caret < box.name.size()) {
            box.replace(box.caret, next(box.name, box.caret), {});
        }
        break;
    case Key::Insert: box.overwrite = !box.overwrite; return;
    case Key::Z:
    case Key::Y:
        if (!ctrl || ts2::platform::altHeld() ||
            !(key == Key::Z ? box.edits.undo(box.name, box.caret, box.anchor) : box.edits.redo(box.name, box.caret, box.anchor))) {
            return;
        }
        break;
    case Key::Left: box.caret = box.anchor = previous(box.name, box.caret); break;
    case Key::Right: box.caret = box.anchor = next(box.name, box.caret); break;
    case Key::Home: box.caret = box.anchor = 0; break;
    case Key::End: box.caret = box.anchor = box.name.size(); break;
    default: return;
    }
    const bool moves = key == Key::Left || key == Key::Right || key == Key::Home || key == Key::End;
    if (moves && before != std::pair(box.anchor, box.caret)) {
        screen.showCaret(box.window);
    }
    showEdited(screen, focus_, nameBefore);
}

void BabyNameDialog::showEdited(ts2::ui::Screen& screen, std::size_t box, const std::string& before) {
    if (boxes_[box].name != before) {
        screen.setEnabled(ok_, takesNames());
    }
    show(screen, box);
}

bool BabyNameDialog::eraseSelection() {
    Box& box = boxes_[focus_];
    const std::size_t begin = std::min(box.anchor, box.caret), end = std::max(box.anchor, box.caret);
    if (begin == end) {
        return false;
    }
    box.replace(begin, end, {});
    return true;
}

void BabyNameDialog::focus(ts2::ui::Screen& screen, std::size_t box) {
    focus_ = box;
    for (std::size_t i = 0; i < boxes_.size(); ++i) {
        show(screen, i);
    }
}

void BabyNameDialog::show(ts2::ui::Screen& screen, std::size_t box) {
    const Box& b = boxes_[box];
    screen.setText(b.window, b.name);
    if (box == focus_) {
        screen.setSelection(b.window, b.anchor, b.caret);
        screen.setCaret(b.window, b.caret);
    } else {
        screen.setSelection(b.window, 0, 0);
        screen.setCaret(b.window, std::nullopt);
    }
}

} // namespace app
