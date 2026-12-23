#include "price_dialog.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <limits>
#include <string>

namespace app {

namespace {

namespace pf = ts2::platform;

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xABBA3900;
constexpr std::uint32_t kPricePanel = 0xA0000, kWagePanel = 0xB0000, kMarkupPanel = 0xC0000;
constexpr std::uint32_t kPicture = 0x30A3F2FA, kPriceText = 0xD06255DD, kPriceLabel = 0xA0002;
constexpr std::uint32_t kLevelButton = 0xA1000, kFace = 0xA2000, kLevelName = 0xA3000;  // plus the level
constexpr std::uint32_t kCustomPage = 0xAA000, kCustomBox = 0xAA002, kMore = 0xAA051, kLess = 0xAA052, kCustomButton = 0xA000A;
constexpr std::uint32_t kOk = 0xACB50208, kCancel = 0xACB50200;
constexpr std::size_t kMostDigits = 6;

std::uint32_t panelOf(PriceDialog::Kind kind) {
    return kind == PriceDialog::Kind::Price ? kPricePanel : kind == PriceDialog::Kind::Wage ? kWagePanel : kMarkupPanel;
}

} // namespace

bool PriceDialog::open(ts2::ui::Screen& screen, int width, int height, const Inputs& inputs) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    kind_ = inputs.kind;
    price_ = inputs.price;
    base_ = inputs.base;
    factors_ = inputs.factors;
    level_ = inputs.level;
    lastLevel_ = level_ == ts2::content::kCustomPrice ? 0 : level_;
    for (const std::uint32_t panel : {kPricePanel, kWagePanel, kMarkupPanel}) {
        screen.setVisible(screen.find(root_, panel), panel == panelOf(kind_));
    }
    panel_ = screen.find(root_, panelOf(kind_));
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    text_ = {};
    if (kind_ == Kind::Price) {
        text_.attach(screen, screen.find(panel_, kCustomBox), kMostDigits, true);
        text_.setText(screen, std::to_string(price_));
    }
    pictured_ = false;
    setPicture(screen, inputs.picture);
    if (const int priceText = screen.find(panel_, kPriceText); priceText >= 0) {
        screen.setText(priceText, ts2::content::moneyText(price_));
    }
    showLevel(screen);
    return true;
}

void PriceDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    text_.unfocus(screen);
    text_ = {};
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = panel_ = modalBefore_ = -1;
}

void PriceDialog::setPicture(ts2::ui::Screen& screen, const ts2::tga::Pixels* picture) {
    const int window = screen.find(panel_, kPicture);
    if (pictured_ || picture == nullptr || window < 0) {
        return;
    }
    pictured_ = true;
    screen.setImage(window, ts2::content::cubicScaled(*picture, static_cast<std::uint32_t>(screen.width(window)),
                                                      static_cast<std::uint32_t>(screen.height(window))));
}

// The buttons up to the level are lit, and its face and name show.
void PriceDialog::showLevel(ts2::ui::Screen& screen) {
    const bool custom = level_ == ts2::content::kCustomPrice;
    screen.setVisible(screen.find(panel_, kPriceText), !custom);
    screen.setVisible(screen.find(panel_, kPriceLabel), !custom);
    screen.setVisible(screen.find(panel_, kCustomPage), custom);
    screen.setVisible(screen.find(panel_, kLevelName + ts2::content::kCustomPrice), custom);
    screen.setChecked(screen.find(panel_, kCustomButton), custom);
    for (int level = 1; level <= ts2::content::kPriceLevels; ++level) {
        const auto n = static_cast<std::uint32_t>(level);
        screen.setVisible(screen.find(panel_, kLevelName + n), level == level_);
        screen.setVisible(screen.find(panel_, kFace + n), level == level_);
        screen.setChecked(screen.find(panel_, kLevelButton + n), !custom && level <= level_);
    }
}

void PriceDialog::step(ts2::ui::Screen& screen, std::int32_t by) {
    price_ = static_cast<std::int32_t>(std::clamp<std::int64_t>(std::int64_t{price_} + by, 0, std::numeric_limits<std::int32_t>::max()));
    text_.replaceText(screen, std::to_string(price_));
}

// Only digits are taken: anything else puts the last price back.
void PriceDialog::takeTyped(ts2::ui::Screen& screen) {
    const std::string& typed = text_.text();
    if (typed.empty()) {
        price_ = 0;
        return;
    }
    std::int32_t price = 0;
    const auto [end, error] = std::from_chars(typed.data(), typed.data() + typed.size(), price);
    if (error != std::errc{} || end != typed.data() + typed.size() || typed.front() == '-') {
        text_.replaceText(screen, std::to_string(price_));
        return;
    }
    price_ = price;
}

bool PriceDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<Answer>& answer) {
    if (root_ < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk || id == kCancel) {
        if (id == kOk && level_ == ts2::content::kCustomPrice) {
            takeTyped(screen);
        }
        answer = id == kOk ? std::optional(Answer{level_, price_}) : std::nullopt;
        return true;
    }
    if (id == kMore || id == kLess) {
        step(screen, id == kMore ? 1 : -1);
    } else if (id == kCustomButton) {
        level_ = level_ == ts2::content::kCustomPrice ? lastLevel_ : ts2::content::kCustomPrice;
        showLevel(screen);
    } else if (id > kLevelButton && id <= kLevelButton + ts2::content::kPriceLevels) {
        level_ = lastLevel_ = static_cast<int>(id - kLevelButton);
        price_ = ts2::content::priceAt(base_, factors_[static_cast<std::size_t>(level_ - 1)]);
        if (const int priceText = screen.find(panel_, kPriceText); priceText >= 0) {
            screen.setText(priceText, ts2::content::moneyText(price_));
        }
        showLevel(screen);
    }
    return false;
}

bool PriceDialog::event(ts2::ui::Screen& screen, const pf::Event& e, int x, int y) {
    using Type = pf::Event::Type;
    if (root_ < 0 || kind_ != Kind::Price || level_ != ts2::content::kCustomPrice) {
        return false;
    }
    const bool left = e.button == pf::MouseButton::Left;
    if (e.type == Type::MouseDown && left) {
        const bool inBox = text_.mouseDown(screen, x, y, pf::ticksNs() / 1'000'000, e.shift);
        if (inBox) {
            pf::startTextInput();
        }
        return inBox;
    }
    if (e.type == Type::MouseMotion || (e.type == Type::MouseUp && left)) {
        const bool held = text_.holdsMouse();
        if (e.type == Type::MouseUp) {
            text_.mouseUp(screen, x, y);
        } else {
            text_.mouseMove(screen, x, y);
        }
        return held;
    }
    if (!text_.focused() || (e.type != Type::Text && e.type != Type::KeyDown)) {
        return false;
    }
    if (e.type == Type::Text) {
        text_.type(screen, e.text);
    } else {
        text_.key(screen, e.key, e.shift, e.ctrl);
    }
    takeTyped(screen);
    return true;
}

void PriceDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (root_ >= 0 && kind_ == Kind::Price) {
        text_.tick(screen, ms);
    }
}

} // namespace app
