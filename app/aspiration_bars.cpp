#include "aspiration_bars.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

// Each bar's window and its platinum picture's window.
struct BarWindows {
    std::uint32_t bar, platinum;
};
constexpr BarWindows kAspirationBar{0x4BDEFFA1, 0x4BDEFFA2};
// The influence bar's five windows, one per influence level (capacity 1 to 5).
constexpr std::uint32_t kFirstCapacity = 0xCE9375A1;
// Each capacity's animations. The level coming up to it and going down from it end and start with a
// glow of their own, and so do the level going up from it and coming down to it.
constexpr std::uint32_t kReachedGlow = 0x0A, kLosingGlow = 0x0B, kGainingGlow = 0x0C, kLostGlow = 0x0D;
constexpr std::uint32_t kUpStrip = 0x0E, kDownStrip = 0x0F;
constexpr std::uint32_t kConstantsTable = 0x8D9DF6D4;
constexpr BarWindows kLifetimeBar{0x4BDEFFB1, 0x4BDEFFB2};
// A bar's fill and gradient windows. Their pictures differ between packs, so they come from the script.
constexpr std::uint32_t kFill = 3, kGradient = 4;
// The lifetime aspiration is platinum at its top, 30000.
constexpr int kLifetimeTop = 30000;
// The stripes that run over a moving bar: the aspiration bar's by its level, and the lifetime
// aspiration bar's above and up to what it was when the Sim was selected.
constexpr std::uint32_t kImages = 0x499DB772;
constexpr std::uint32_t kStripes = 0x000B0141, kPlatinumStripes = 0x000B0142, kGoldStripes = 0x000B0143;
constexpr std::uint32_t kLifetimeRaisedStripes = 0x0BB41093, kLifetimeStripes = 0x0BB41092;
constexpr int kGoldScore = 50;

} // namespace

void AspirationBars::attach(ts2::ui::Screen& screen, int panel) {
    screen_ = &screen;
    for (const auto& [w, bar] : {std::pair{kAspirationBar, &aspiration_}, std::pair{kLifetimeBar, &lifetime_}}) {
        const int window = screen.find(panel, w.bar);
        bar->fill = screen.find(window, kFill);
        bar->picture = screen.uiImageOf(bar->fill).value_or(ts2::tga::Pixels{});
        bar->gradient = screen.uiImageOf(screen.find(window, kGradient)).value_or(ts2::tga::Pixels{});
        bar->platinum = screen.find(panel, w.platinum);
        // The painted fill shows at its own size, as the script's picture did (the window is a pixel smaller).
        if (bar->picture.width > 0) {
            screen.resize(bar->fill, static_cast<int>(bar->picture.width), static_cast<int>(bar->picture.height));
        }
        screen.setVisible(window, true);
    }
    for (std::size_t i = 0; i < influence_.size(); ++i) {
        const int capacity = screen.find(panel, kFirstCapacity + static_cast<std::uint32_t>(i));
        capacities_[i] = capacity;
        influence_[i].fill = screen.find(capacity, kFill);
        influence_[i].picture = screen.uiImageOf(influence_[i].fill).value_or(ts2::tga::Pixels{});
        influence_[i].gradient = screen.uiImageOf(screen.find(capacity, kGradient)).value_or(ts2::tga::Pixels{});
        for (std::uint32_t animation = kReachedGlow; animation <= kDownStrip; ++animation) {
            screen.setVisible(screen.find(capacity, animation), false);
        }
    }
    if (capacities_[0] >= 0) {
        screen.setVisible(screen.parent(capacities_[0]), true);
    }
}

void AspirationBars::show(int sim, int aspirationScore, int lifetimeHappiness, int influence, int influenceLevel, std::uint64_t nowMs) {
    if (screen_ == nullptr) {
        return;
    }
    const auto happiness = static_cast<std::int16_t>(lifetimeHappiness);
    const bool animate = sim == sim_;
    if (!animate) {
        sim_ = sim;
        happinessAtFirst_ = happiness;
    }
    const bool platinum = ts2::content::isPlatinum(aspirationScore);
    if (animate && aspiration_.platinumShown >= 0 && (aspiration_.platinumShown != 0) != platinum) {
        screen_->queueSound(platinum ? "ui_aspiration_powerup" : "ui_aspiration_powerdown");
    }
    paint(aspiration_, aspirationScore, -100, 100, platinum,
          platinum ? kPlatinumStripes : aspirationScore >= kGoldScore ? kGoldStripes : kStripes, animate, nowMs);
    paint(lifetime_, happiness * 100 / kLifetimeTop, 0, 100, happiness == kLifetimeTop,
          happiness > happinessAtFirst_ ? kLifetimeRaisedStripes : kLifetimeStripes, animate, nowMs);
    for (Bar& bar : influence_) {
        paint(bar, influence, 0, 100, false, 0, animate, nowMs);
    }
    if (animate) {
        stepLevel(influenceLevel, nowMs);
    } else if (influenceLevel != influenceLevel_) {
        for (const std::uint32_t first : {kReachedGlow, kGainingGlow, kUpStrip}) {
            hideLevelAnimations(first);
        }
        step_ = LevelStep::None;
        animation_.reset();
        showLevel(influenceLevel);
    }
}

void AspirationBars::showLevel(int level) {
    influenceLevel_ = level;
    for (std::size_t i = 0; i < capacities_.size(); ++i) {
        screen_->setVisible(capacities_[i], static_cast<int>(i) == level);
    }
}

void AspirationBars::hideLevelAnimations(std::uint32_t first) {
    if (influenceLevel_ < 0 || influenceLevel_ >= static_cast<int>(capacities_.size())) {
        return;
    }
    const int capacity = capacities_[static_cast<std::size_t>(influenceLevel_)];
    for (const std::uint32_t animation : {first, first + 1}) {
        screen_->setVisible(screen_->find(capacity, animation), false);
    }
}

void AspirationBars::playLevel(LevelStep step, std::uint32_t animation, std::uint64_t nowMs) {
    step_ = step;
    animation_.reset();
    auto& s = *screen_;
    const int window = s.find(capacities_[static_cast<std::size_t>(influenceLevel_)], animation);
    if (window < 0) {
        return;
    }
    // A strip's settings are beside it, and the glows' are beside the capacities.
    const bool strip = animation == kUpStrip || animation == kDownStrip;
    const int table = s.find(strip ? s.parent(window) : s.parent(capacities_[0]), kConstantsTable);
    ts2::ui::AnimatedBitmap bitmap(s.childTexts(table), s.imageSize(window)[0], s.width(window));
    if (!bitmap.play(0)) {
        return;
    }
    if (!bitmap.startSound().empty()) {
        sound_ = bitmap.startSound();
    }
    animation_ = std::move(bitmap);
    animationWindow_ = window;
    animationStarted_ = nowMs;
    s.setVisible(window, true);
}

void AspirationBars::stepLevel(int level, std::uint64_t nowMs) {
    if (step_ == LevelStep::None) {
        if (level == influenceLevel_ || level < 0 || level >= static_cast<int>(capacities_.size())) {
            return;
        }
        const bool up = level > influenceLevel_;
        playLevel(up ? LevelStep::GlowUp : LevelStep::GlowDown, up ? kGainingGlow : kLosingGlow, nowMs);
    }
    if (animation_) {
        const auto elapsed = nowMs > animationStarted_ ? nowMs - animationStarted_ : 0;
        const auto state = animation_->at(static_cast<std::uint32_t>(std::min<std::uint64_t>(elapsed, UINT32_MAX)));
        if (animation_->type() == ts2::ui::AnimatedBitmap::Type::AlphaFade) {
            // The last glow is played backwards, so it fades away.
            const bool backwards = step_ == LevelStep::EndUp || step_ == LevelStep::EndDown;
            const int frame = backwards ? animation_->frames() - 1 - state.frame : state.frame;
            screen_->setImageColor(animationWindow_, {1, 1, 1, static_cast<float>(animation_->alpha(frame)) / 255.0f});
        } else {
            const int width = screen_->width(animationWindow_);
            screen_->setImagePart(animationWindow_, {width * state.frame, 0, width * (state.frame + 1), screen_->imageSize(animationWindow_)[1]});
        }
        if (!state.done) {
            return;
        }
        animation_.reset();
    }
    switch (step_) {
    case LevelStep::None: break;
    case LevelStep::GlowUp:
        hideLevelAnimations(kLosingGlow);
        showLevel(influenceLevel_ + 1);
        playLevel(LevelStep::StripUp, kUpStrip, nowMs);
        break;
    case LevelStep::GlowDown:
        hideLevelAnimations(kLosingGlow);
        playLevel(LevelStep::StripDown, kDownStrip, nowMs);
        break;
    case LevelStep::StripUp:
        hideLevelAnimations(kUpStrip);
        playLevel(LevelStep::EndUp, kReachedGlow, nowMs);
        break;
    case LevelStep::StripDown:
        hideLevelAnimations(kUpStrip);
        showLevel(influenceLevel_ - 1);
        playLevel(LevelStep::EndDown, kLostGlow, nowMs);
        break;
    case LevelStep::EndUp:
    case LevelStep::EndDown:
        hideLevelAnimations(step_ == LevelStep::EndUp ? kReachedGlow : kGainingGlow);
        step_ = LevelStep::None;
        break;
    }
}

const ts2::tga::Pixels& AspirationBars::stripesOf(std::uint32_t picture) {
    const auto found = stripes_.find(picture);
    return found != stripes_.end()
               ? found->second
               : stripes_.emplace(picture, screen_->data().image(kImages, picture).value_or(ts2::tga::Pixels{})).first->second;
}

void AspirationBars::paint(Bar& bar, int value, int min, int max, bool platinum, std::uint32_t stripes, bool animate, std::uint64_t nowMs) {
    bar.move.set(value, animate, nowMs);
    const auto frame = bar.move.at(nowMs, stripes != 0 ? static_cast<int>(stripesOf(stripes).width) : 0);
    const int column = ts2::content::meterRowBetween(frame.from, frame.to, frame.t, min, max, static_cast<int>(bar.gradient.width));
    const bool changed = column != bar.column || frame.stripe != bar.stripe || (frame.stripe && stripes != bar.stripes);
    if (changed && bar.fill >= 0 && bar.picture.width > 0 && bar.gradient.width > 0) {
        auto picture = ts2::content::paintColumns(bar.picture, bar.gradient, column);
        if (frame.stripe) {
            picture = ts2::content::paintColumns(picture, stripesOf(stripes), *frame.stripe);
        }
        screen_->setImage(bar.fill, std::move(picture), frame.stripe.has_value());
        bar.column = column;
        bar.stripe = frame.stripe;
        bar.stripes = stripes;
    }
    if (bar.platinum >= 0 && static_cast<int>(platinum) != bar.platinumShown) {
        screen_->setVisible(bar.platinum, platinum);
        bar.platinumShown = platinum ? 1 : 0;
    }
}

} // namespace app
