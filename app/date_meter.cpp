#include "date_meter.hpp"

#include "content/date_meter.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <cmath>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kDateScript = 0xCAFE0065, kOutingScript = 0xCAFE0070, kWantsScript = 0x49064900;
constexpr std::uint32_t kConstantsTable = 0x8D9DF6D4;

constexpr std::uint32_t kPanel = 0xCA, kPanelHorrible = 0xCC, kMeterBack = 0xDA, kMeterBackHorrible = 0xDC;
constexpr std::uint32_t kMeterArea = 0x1000, kThermometer = 0x2000, kFill = 3;
constexpr std::uint32_t kGlow = 0xB, kBlack = 0xC, kDream = 0xE;
// The level names count down from the best one, plain and bold.
constexpr std::uint32_t kLowestName = 0x3007, kLowestNameBold = 0x4007;
constexpr std::uint32_t kTime = 0x5000, kTimeBold = 0x5001;
constexpr std::uint32_t kThumbnail = 0x9000, kPortraitShape = 0x9001, kPortrait = 0x9002, kPortraitButton = 0x900E;
constexpr std::uint32_t kPortraitShapeImage = 0xA9590995;
constexpr std::uint32_t kFillImage = 0xCCA50830, kGradientImage = 0xCCA50855, kRisingImage = 0xCCA50860, kFallingImage = 0xCCA50865;
constexpr std::uint32_t kWantsSmall = 0xF001, kWantsFull = 0xF002, kWantsSmallHorrible = 0xF003, kWantsFullHorrible = 0xF004,
                        kWantsHolder = 0xF0FF;
// Four wants or fewer fit the small background.
constexpr std::size_t kSmallWants = 4;
constexpr std::uint32_t kAspirations = 0xD000;
struct AspirationButton {
    std::uint32_t id;
    int flag;
};
constexpr AspirationButton kAspirationButtons[] = {{0xD001, 2},    {0xD002, 4}, {0xD003, 0x10}, {0xD004, 0x20},
                                                   {0xD005, 1},    {0xD006, 0x80}, {0xD007, 0x100}};
constexpr std::uint32_t kParts[] = {kPanel,       kPanelHorrible,  kMeterBack,     kMeterBackHorrible, kMeterArea,         kThermometer,
                                    kGlow,        kBlack,          kDream,         kTime,              kTimeBold,          kThumbnail,
                                    kPortraitShape, kPortrait,     kPortraitButton, kWantsSmall,       kWantsFull,         kWantsSmallHorrible,
                                    kWantsFullHorrible, kWantsHolder, kAspirations};
constexpr int kMargin = 20, kFull = 1000;
constexpr int kBlinkFrames = 30;

} // namespace

void DateMeter::Backgrounds::attach(ts2::ui::Screen& screen, int normalWindow, int horribleWindow) {
    normal.attach(screen, normalWindow);
    horrible.attach(screen, horribleWindow);
}

void DateMeter::Backgrounds::show(bool shown, bool bad, bool atOnce) {
    normal.show(shown && !bad);
    horrible.show(shown && bad);
    if (atOnce) {
        normal.jump();
        horrible.jump();
    }
}

void DateMeter::Backgrounds::tick() {
    normal.tick();
    horrible.tick();
}

int DateMeter::part(std::uint32_t id) const {
    const auto found = parts_.find(id);
    return found != parts_.end() ? found->second : -1;
}

bool DateMeter::load(ts2::ui::Screen& screen, Kind kind) {
    hide();
    screen_ = &screen;
    root_ = screen.load(kScripts, kind == Kind::Date ? kDateScript : kOutingScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    kind_ = kind;
    for (const std::uint32_t id : kParts) {
        parts_[id] = screen.find(root_, id);
    }
    for (int i = 0; i < ts2::content::kDateLevels; ++i) {
        for (const std::uint32_t name : {kLowestName, kLowestNameBold}) {
            const std::uint32_t id = name - static_cast<std::uint32_t>(i);
            parts_[id] = screen.find(root_, id);
        }
    }
    for (const auto& button : kAspirationButtons) {
        parts_[button.id] = screen.find(root_, button.id);
    }
    fill_ = screen.find(part(kThermometer), kFill);
    auto picture = [&](std::uint32_t id) { return screen.data().image(kImages, id).value_or(ts2::tga::Pixels{}); };
    fillPicture_ = picture(kFillImage);
    gradient_ = picture(kGradientImage);
    stripes_ = {picture(kRisingImage), picture(kFallingImage)};
    panel_.attach(screen, part(kPanel), part(kPanelHorrible));
    meter_.attach(screen, part(kMeterBack), part(kMeterBackHorrible));
    if (kind == Kind::Date) {
        smallWants_.attach(screen, part(kWantsSmall), part(kWantsSmallHorrible));
        fullWants_.attach(screen, part(kWantsFull), part(kWantsFullHorrible));
        wantsWindow_ = part(kWantsHolder);
        wants_.attach(screen, screen.load(kScripts, kWantsScript, 0, 0, wantsWindow_));
        wants_.setPopupBelow(true);
    }
    return true;
}

void DateMeter::hide() {
    if (root_ >= 0) {
        screen_->remove(root_);
    }
    const bool wished = wantsWished_;
    auto sounds = std::move(sounds_);
    *this = DateMeter{};
    wantsWished_ = wished;
    sounds_ = std::move(sounds);
}

void DateMeter::show(ts2::ui::Screen& screen, const Shown& shown, int width, int under, std::uint64_t nowMs) {
    if (shown.kind == Kind::None) {
        if (root_ >= 0) {
            hide();
        }
        return;
    }
    if (kind_ != shown.kind && !load(screen, shown.kind)) {
        return;
    }
    const bool atOnce = level_ < 0 || shown.sim != sim_;
    if (atOnce) {
        level_ = -1;
        sim_ = shown.sim;
    }
    screen.move(root_, width - screen.width(root_) - kMargin, kMargin + under);
    fewWants_ = shown.wantSlots <= kSmallWants;
    if (kind_ == Kind::Date) {
        showPartner(shown);
    }
    showValue(shown.value, atOnce, nowMs);
    showTime(shown.minutes, shown.blinkMinutes);
    for (Animation* animation : {&glow_, &black_, &dream_}) {
        tick(*animation, nowMs);
    }
    for (Backgrounds* backgrounds : {&panel_, &meter_, &smallWants_, &fullWants_}) {
        backgrounds->tick();
    }
    wants_.tickPopup();
}

void DateMeter::showValue(float value, bool atOnce, std::uint64_t nowMs) {
    const int filled = std::clamp(static_cast<int>(value * static_cast<float>(kFull)), 0, kFull);
    move_.set(filled, !atOnce, nowMs);
    auto frame = move_.at(nowMs, static_cast<int>(stripes_[0].width));
    if (frame.stripe) {
        falling_ = frame.to < frame.from;
    }
    const int column = ts2::content::meterRowBetween(frame.from, frame.to, frame.t, 0, kFull, static_cast<int>(gradient_.width));
    if ((column != column_ || frame.stripe != stripe_) && fill_ >= 0 && fillPicture_.width > 0 && gradient_.width > 0) {
        auto picture = ts2::content::paintColumns(fillPicture_, gradient_, column);
        if (frame.stripe) {
            picture = ts2::content::paintColumns(picture, stripes_[falling_ ? 1 : 0], *frame.stripe);
        }
        screen_->setImage(fill_, std::move(picture), frame.stripe.has_value());
        column_ = column;
        stripe_ = frame.stripe;
    }

    const int level = ts2::content::dateLevel(value);
    if (level == level_) {
        return;
    }
    for (int i = 0; i < ts2::content::kDateLevels; ++i) {
        const auto down = static_cast<std::uint32_t>(i);
        screen_->setVisible(part(kLowestName - down), i != level);
        screen_->setVisible(part(kLowestNameBold - down), i == level);
    }
    const bool best = level == ts2::content::kDateLevels - 1;
    if (atOnce) {
        for (Animation* animation : {&glow_, &black_, &dream_}) {
            stop(*animation);
        }
    } else if (level > level_) {
        sounds_.emplace_back("sting_datemeter_good");
        if (!best) {
            play(glow_, kGlow, kMeterArea, false, nowMs);
        }
    } else {
        sounds_.emplace_back("sting_datemeter_bad");
        // The dream heart ends with the beat it is in.
        if (dream_.bitmap && !dream_.endMs && dream_.bitmap->loopMs() > 0) {
            const std::uint64_t beat = dream_.bitmap->loopMs();
            dream_.endMs = ((nowMs - dream_.started) / beat + 1) * beat;
        }
        play(black_, kBlack, kMeterArea, false, nowMs);
    }
    if (best) {
        play(dream_, kDream, kDream, true, nowMs);
    }
    level_ = level;
    if (const bool horrible = level < 1; atOnce || horrible != horrible_) {
        horrible_ = horrible;
        showBackgrounds(atOnce);
        wants_.setHorrible(horrible);
    }
}

void DateMeter::showBackgrounds(bool atOnce) {
    panel_.show(true, horrible_, atOnce);
    meter_.show(true, horrible_, atOnce);
    smallWants_.show(wantsOpen_ && fewWants_, horrible_, atOnce);
    fullWants_.show(wantsOpen_ && !fewWants_, horrible_, atOnce);
}

void DateMeter::showTime(int minutes, int blinkMinutes) {
    const std::string text = ts2::content::dateTimeLeft(minutes);
    screen_->setText(part(kTime), text);
    screen_->setText(part(kTimeBold), text);
    // Near the end the plain and the bold time take turns, 30 frames each.
    bool bold = false;
    if (minutes <= blinkMinutes) {
        ++frames_;
        bold = frames_ / kBlinkFrames % 2 != 0;
    }
    screen_->setVisible(part(kTime), !bold);
    screen_->setVisible(part(kTimeBold), bold);
}

void DateMeter::showPartner(const Shown& shown) {
    auto& s = *screen_;
    if (shown.partner != partner_ || shown.aspiration != aspiration_ || shown.partnerName != partnerName_) {
        if (shown.partner != partner_) {
            portrait_ = nullptr;
        }
        partner_ = shown.partner;
        aspiration_ = shown.aspiration;
        partnerName_ = shown.partnerName;
        s.setTip(part(kPortraitButton), partnerName_);
        s.setVisible(part(kAspirations), partner_ != 0);
        for (const auto& [id, flag] : kAspirationButtons) {
            s.setVisible(part(id), flag == aspiration_);
        }
        openWants(partner_ != 0 && wantsWished_);
    }
    if (shown.portrait != portrait_ && shown.portrait != nullptr) {
        portrait_ = shown.portrait;
        if (const auto shape = s.data().image(kImages, kPortraitShapeImage)) {
            s.setImage(part(kPortrait), ts2::ui::cutToShape(*portrait_, *shape, s.uiSize()));
        }
    }
    s.setVisible(part(kPortraitShape), false);
    s.setVisible(part(kThumbnail), partner_ != 0 && portrait_ != nullptr);
}

void DateMeter::openWants(bool open) {
    if (open != wantsOpen_) {
        sounds_.emplace_back(open ? "ui_panel_open" : "ui_panel_close");
    }
    wantsOpen_ = open;
    if (!open) {
        wants_.hidePopup();
    }
    smallWants_.show(open && fewWants_, horrible_, false);
    fullWants_.show(open && !fewWants_, horrible_, false);
    screen_->setVisible(wantsWindow_, open);
    for (const auto& button : kAspirationButtons) {
        screen_->setChecked(part(button.id), open);
    }
}

bool DateMeter::isAspiration(int window) const {
    if (root_ < 0 || window < 0 || kind_ != Kind::Date || screen_->parent(window) != part(kAspirations)) {
        return false;
    }
    const std::uint32_t id = screen_->id(window);
    return id > kAspirations && id <= kAspirations + std::size(kAspirationButtons);
}

bool DateMeter::clicked(int window) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    bool inside = false;
    for (int w = window; w >= 0 && !inside; w = screen_->parent(w)) {
        inside = w == root_;
    }
    if (!inside) {
        return false;
    }
    if (isAspiration(window)) {
        openWants(!wantsOpen_);
        wantsWished_ = wantsOpen_;
    } else if (wantsOpen_) {
        (void)wants_.clicked(window);
    }
    return true;
}

void DateMeter::mouseAt(int x, int y) {
    if (wantsOpen()) {
        wants_.mouseAt(x, y);
    }
}

void DateMeter::play(Animation& animation, std::uint32_t id, std::uint32_t tableParent, bool endless, std::uint64_t nowMs) {
    stop(animation);
    auto& s = *screen_;
    const int window = part(id);
    if (window < 0) {
        return;
    }
    auto constants = s.childTexts(s.find(part(tableParent), kConstantsTable));
    if (endless) {
        constants.emplace_back("kLoopCount=0");
    }
    ts2::ui::AnimatedBitmap bitmap(constants, s.imageSize(window)[0], s.width(window));
    if (!bitmap.play(0)) {
        return;
    }
    if (!bitmap.startSound().empty()) {
        sounds_.push_back(bitmap.startSound());
    }
    animation = {window, std::move(bitmap), nowMs, std::nullopt};
    s.setVisible(window, true);
}

void DateMeter::stop(Animation& animation) {
    if (animation.window >= 0) {
        screen_->setVisible(animation.window, false);
    }
    animation = Animation{};
}

void DateMeter::tick(Animation& animation, std::uint64_t nowMs) {
    if (!animation.bitmap) {
        return;
    }
    const std::uint64_t elapsed = nowMs > animation.started ? nowMs - animation.started : 0;
    const auto state = animation.bitmap->at(static_cast<std::uint32_t>(std::min<std::uint64_t>(elapsed, UINT32_MAX)));
    if (state.done || (animation.endMs && elapsed >= *animation.endMs)) {
        stop(animation);
        return;
    }
    screen_->setImageColor(animation.window, {1, 1, 1, static_cast<float>(animation.bitmap->alpha(state.frame)) / 255.0f});
}

} // namespace app
