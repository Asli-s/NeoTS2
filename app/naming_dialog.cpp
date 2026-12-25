#include "naming_dialog.hpp"

#include "place_lot_dialog.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x0BB40021;
constexpr std::uint32_t kProductScript = 0xABBA2000, kStrips[] = {0xA4000, 0xA5000}, kNoColours = 0x50CF8A61;
// The novel script's second panel is never shown. The product script's is the one with two strips.
constexpr std::uint32_t kPanel = 0x7068EC1A, kSecondPanel = 0x7068EC1B, kTitle = 0xA6001, kAccept = 0xA6002, kCancel = 0xA6003;
constexpr std::uint32_t kName = 0x2002, kDescription = 0x2003;
// The boxes' maxtext.
constexpr std::size_t kMostName = 20, kMostProductName = 48, kMostDescription = 575;
constexpr int kSwatchesShown = 5;

} // namespace

bool NamingDialog::open(ts2::ui::Screen& screen, int width, int height, const std::string& title, const Texts& texts,
                        const std::optional<Colours>& colours) {
    close(screen);
    product_ = colours.has_value();
    root_ = screen.load(kScripts, product_ ? kProductScript : kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    stripCount_ = product_ ? std::min(colours->strips.size(), strips_.size()) : 0;
    coloured_ = product_ && colours->coloured;
    picked_ = false;
    const bool second = stripCount_ > 1;
    panel_ = screen.find(root_, second ? kSecondPanel : kPanel);
    screen.setVisible(panel_, true);
    screen.setVisible(screen.find(root_, second ? kPanel : kSecondPanel), false);
    if (panel_ >= 0) {
        screen.resize(root_, screen.width(panel_), screen.height(panel_));
    }
    if (!title.empty()) {
        screen.setText(screen.find(root_, kTitle), title);
    }
    if (product_) {
        for (std::size_t k = 0; k < (second ? 2u : 1u); ++k) {
            const int strip = screen.find(panel_, kStrips[k]);
            screen.setVisible(strip, k < stripCount_);
            strips_[k].attach(screen, strip, kSwatchesShown);
            strips_[k].set(k < stripCount_ ? &colours->strips[k] : nullptr);
        }
        screen.setVisible(screen.find(root_, kNoColours), stripCount_ == 0);
    }
    // A longer name to start with stays whole.
    name_.attach(screen, screen.find(root_, kName), std::max(product_ ? kMostProductName : kMostName, texts.name.size()), true);
    name_.setText(screen, texts.name);
    description_.attach(screen, screen.find(root_, kDescription), std::max(kMostDescription, texts.description.size()));
    description_.takeLineBreaks(true);
    description_.setText(screen, texts.description);
    name_.selectAll(screen);
    updateAccept(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void NamingDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    name_.unfocus(screen);
    description_.unfocus(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = panel_ = -1;
    stripCount_ = 0;
}

void NamingDialog::updateAccept(ts2::ui::Screen& screen) {
    accepts_ = product_ ? stripCount_ < 2 || coloured_
                        : name_.text().find_first_not_of(' ') != std::string::npos && lotTypeNameAllowed(name_.text());
    screen.setEnabled(screen.find(panel_, kAccept), accepts_);
}

bool NamingDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<Texts>& answer) {
    const std::uint32_t id = root_ >= 0 && window >= 0 ? screen.id(window) : 0;
    if (id == kAccept && accepts_) {
        answer = Texts{name_.text(), description_.text()};
        return true;
    }
    for (std::size_t k = 0; k < stripCount_; ++k) {
        bool handled = false;
        if (strips_[k].clicked(window, handled)) {
            picked_ = coloured_ = true;
            updateAccept(screen);
        }
        if (handled) {
            return false;
        }
    }
    return id == kCancel;
}

std::vector<std::size_t> NamingDialog::chosen() const {
    std::vector<std::size_t> out;
    for (std::size_t k = 0; k < stripCount_; ++k) {
        out.push_back(strips_[k].choices()->chosen);
    }
    return out;
}

void NamingDialog::showPictures(const std::vector<SwatchStrip::Choices>& strips) {
    for (std::size_t k = 0; k < stripCount_ && k < strips.size(); ++k) {
        strips_[k].setPictures(strips[k]);
    }
}

bool NamingDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    if (root_ < 0) {
        return false;
    }
    DescriptionBox& typed = description_.focused() ? description_ : name_;
    switch (e.type) {
    case Type::MouseDown: {
        const std::uint64_t ms = ts2::platform::ticksNs() / 1'000'000;
        // Leaving a box stops the typing, so it starts again for the box that took over.
        const auto leaveOther = [&](DescriptionBox& other, const DescriptionBox& taken) {
            if (taken.focused() && other.focused()) {
                other.unfocus(screen);
                ts2::platform::startTextInput();
            }
        };
        if (name_.mouseDown(screen, x, y, ms, e.shift)) {
            leaveOther(description_, name_);
            return true;
        }
        if (description_.mouseDown(screen, x, y, ms, e.shift)) {
            leaveOther(name_, description_);
            return true;
        }
        return false;
    }
    case Type::MouseMotion:
        name_.mouseMove(screen, x, y);
        description_.mouseMove(screen, x, y);
        return name_.holdsMouse() || description_.holdsMouse();
    case Type::MouseUp: {
        const bool held = name_.holdsMouse() || description_.holdsMouse();
        name_.mouseUp(screen, x, y);
        description_.mouseUp(screen, x, y);
        return held;
    }
    case Type::Text:
        typed.type(screen, e.text);
        updateAccept(screen);
        return true;
    case Type::KeyDown:
        if (e.key == ts2::platform::Key::Tab) {
            DescriptionBox& next = description_.focused() ? name_ : description_;
            typed.unfocus(screen);
            next.selectAll(screen);
        } else {
            typed.key(screen, e.key, e.shift, e.ctrl);
            updateAccept(screen);
        }
        return true;
    default: return false;
    }
}

void NamingDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (root_ >= 0) {
        description_.tick(screen, ms);
    }
}

} // namespace app
