#include "purchase_dialog.hpp"

#include "aspiration_panel.hpp"
#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"

#include <algorithm>
#include <cmath>

namespace app {

namespace {

namespace pf = ts2::platform;

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kGroceriesScript = 0x2CB242F8, kShopScript = 0xABBA9000, kResurrectionScript = 0x2CB242F9,
                        kMatchmakerScript = 0xCAFE0060;
constexpr std::uint32_t kMeter = 0xCCB5FD79, kStock = 0x507F4B5F, kStockText = 0x507F4B5E;
// In a meter: its arrows, the bar, and the gradient the bar's color comes from.
constexpr std::uint32_t kLess = 1, kMore = 2, kBar = 3, kGradient = 4;
constexpr std::uint32_t kUnits = 0x0CB613B4, kCost = 0x4DADF755, kFee = 0x4CB613E7, kTotal = 0x4CB613F8;
constexpr std::uint32_t kName = 0x0EB03F39, kPortraitHolder = 0x9000, kPortraitShape = 0xA9590995;
constexpr std::uint32_t kOk = 0xACB50208, kCancel = 0xACB50200;

std::uint32_t scriptOf(PurchaseDialog::Kind kind) {
    return kind == PurchaseDialog::Kind::ShopFood ? kShopScript
        : kind == PurchaseDialog::Kind::Resurrection ? kResurrectionScript
        : kind == PurchaseDialog::Kind::Matchmaking  ? kMatchmakerScript
                                                     : kGroceriesScript;
}

} // namespace

PurchaseDialog::Meter PurchaseDialog::meter(ts2::ui::Screen& screen, std::uint32_t control) const {
    const int window = screen.find(root_, control);
    Meter made;
    made.fill = window >= 0 ? screen.find(window, kBar) : -1;
    if (made.fill >= 0) {
        made.picture = screen.uiImageOf(made.fill).value_or(ts2::tga::Pixels{});
        made.gradient = screen.uiImageOf(screen.find(window, kGradient)).value_or(ts2::tga::Pixels{});
    }
    return made;
}

bool PurchaseDialog::open(ts2::ui::Screen& screen, int width, int height, const Inputs& inputs) {
    close(screen);
    root_ = screen.load(kScripts, scriptOf(inputs.kind), 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    amount_ = inputs.amount;
    stockMost_ = inputs.stockMost;
    funds_ = inputs.funds;
    flat_ = inputs.kind == Kind::Resurrection || inputs.kind == Kind::Matchmaking;
    held_ = false;
    bar_ = meter(screen, kMeter);
    stock_ = meter(screen, kStock);
    if (const int name = screen.find(root_, kName); name >= 0) {
        screen.setText(name, ts2::content::formatted(screen.text(name), {inputs.name}));
        showPortrait(screen, screen.find(root_, kPortraitHolder), kPortraitShape, inputs.portrait);
    }
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    take(screen, amount_.current);
    return true;
}

void PurchaseDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    held_ = false;
}

void PurchaseDialog::paint(ts2::ui::Screen& screen, const Meter& meter, std::int32_t value, std::int32_t most) const {
    if (meter.fill < 0 || meter.picture.width == 0 || meter.gradient.width == 0 || most <= 0) {
        return;
    }
    const auto side = flat_ ? meter.gradient.height : meter.gradient.width;
    const int line = ts2::content::meterRow(value, 0, most, static_cast<int>(side));
    screen.setImage(meter.fill, flat_ ? ts2::content::paintBar(meter.picture, meter.gradient, line)
                                      : ts2::content::paintColumns(meter.picture, meter.gradient, line));
}

void PurchaseDialog::take(ts2::ui::Screen& screen, std::int32_t value) {
    bought_ = ts2::content::purchasable(amount_, value - amount_.current, funds_);
    const std::int32_t shown = amount_.current + bought_;
    paint(screen, bar_, shown, amount_.capacity);
    const auto total = ts2::content::purchaseCost(amount_, bought_);
    screen.setText(screen.find(root_, kUnits), ts2::content::groupedNumber(bought_));
    screen.setText(screen.find(root_, kCost), ts2::content::moneyText(total - amount_.fee));
    screen.setText(screen.find(root_, kFee), ts2::content::moneyText(amount_.fee));
    screen.setText(screen.find(root_, kTotal), ts2::content::moneyText(total));
    if (amount_.stock >= 0) {
        paint(screen, stock_, amount_.stock - bought_, stockMost_);
        screen.setText(screen.find(root_, kStockText), ts2::content::groupedNumber(amount_.stock - bought_));
    }
    const int meter = screen.find(root_, kMeter);
    screen.setEnabled(screen.find(meter, kLess), bought_ > 0);
    screen.setEnabled(screen.find(meter, kMore), shown < amount_.capacity);
    screen.setEnabled(screen.find(root_, kOk), bought_ > 0);
}

void PurchaseDialog::dragTo(ts2::ui::Screen& screen, int x, int y) {
    const int length = flat_ ? screen.width(bar_.fill) : screen.height(bar_.fill);
    if (length <= 0) {
        return;
    }
    const auto [left, top] = screen.position(bar_.fill);
    const int along = std::clamp(flat_ ? x - left : top + length - y, 0, length);
    take(screen, static_cast<std::int32_t>(std::floor(static_cast<double>(along) * amount_.capacity / length)));
}

bool PurchaseDialog::event(ts2::ui::Screen& screen, const pf::Event& e, int x, int y) {
    using Type = pf::Event::Type;
    if (root_ < 0 || bar_.fill < 0) {
        return false;
    }
    const bool left = e.button == pf::MouseButton::Left;
    if (e.type == Type::MouseDown && left) {
        const auto [barX, barY] = screen.position(bar_.fill);
        held_ = x > barX && y > barY && x < barX + screen.width(bar_.fill) && y < barY + screen.height(bar_.fill);
        if (held_) {
            dragTo(screen, x, y);
        }
        return held_;
    }
    if (held_ && e.type == Type::MouseMotion) {
        dragTo(screen, x, y);
        return true;
    }
    if (held_ && e.type == Type::MouseUp && left) {
        held_ = false;
        return true;
    }
    return false;
}

bool PurchaseDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<std::int32_t>& answer) {
    if (root_ < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk || id == kCancel) {
        answer = id == kOk ? std::optional(bought_) : std::nullopt;
        return true;
    }
    if (screen.parent(window) == screen.find(root_, kMeter) && (id == kLess || id == kMore)) {
        const int rows = flat_ ? screen.width(bar_.fill) : screen.height(bar_.fill);
        take(screen, ts2::content::meterStep(amount_.current + bought_, amount_.capacity, rows, id == kMore ? 1 : -1));
    }
    return false;
}

} // namespace app
