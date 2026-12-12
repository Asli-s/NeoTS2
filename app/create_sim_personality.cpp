#include "create_sim_personality.hpp"

#include "content/turn_ons.hpp"
#include "content/ui_meters.hpp"
#include "lifetime_wants.hpp"

#include <algorithm>

namespace app {

namespace {

using ts2::sim::MadePerson;

constexpr std::uint32_t kImages = 0x499DB772, kUiText = 0x7FA7DC7C;
constexpr std::uint32_t kAspirationTab = 0x6FA06348, kTurnOnsTab = 0x6FA0634E, kAspirationHalf = 0x2FA06310, kTurnOnsHalf = 0x2FA06311;
constexpr std::uint32_t kGrownAspirations = 0x2DA3D170, kYoungAspirations = 0x4DA3D18B;
// The aspiration with flag 1 << (n - 1) has button kAspiration + n.
constexpr std::uint32_t kAspiration = 0x0CDC0000, kPleasure = 0x0CDC0008;
constexpr int kAspirationCount = 9, kGrowUp = 0x40;
constexpr std::uint32_t kSignButton = 0xACDC0000, kSignPicture = 0x4CDC0000, kSignName = 0x2BE35D53;
constexpr int kSignCount = 12;
constexpr std::uint32_t kSignTexts = 0x7F549C7F, kSignNames = 0x8A;
constexpr std::array<std::uint32_t, 5> kSliders{0x4BDEFF00, 0x4BDEFF01, 0x4BDEFF02, 0x4BDEFF03, 0x4BDEFF04};
constexpr std::uint32_t kPointsLeft = 0x4BDEFF05, kFill = 3, kPointsPicture = 0xCA100110;
constexpr std::array<std::uint32_t, 3> kSlots{0x8001, 0x9001, 0xA001};
constexpr std::uint32_t kEmptyButton = 1, kSlotPicture = 2, kFilledButton = 3;

constexpr std::uint32_t kPopup = 0xCB980E91, kPopupBackground = 1, kPopupTitle = 0xA4, kPopupText = 0xA5, kPopupWants = 0xA3, kWantArea = 0x1006,
                        kWantConstants = 0x3000;
// Limits against a broken script.
constexpr int kMostWantCells = 16, kMostWantMargin = 64;

} // namespace

void CreateSimPersonality::attach(ts2::ui::Screen& screen, int page, bool pleasure, const ts2::content::WantDefinitions* wants) {
    close();
    if (page < 0) {
        return;
    }
    screen_ = &screen;
    page_ = page;
    wants_ = wants;
    // Pleasure comes twice: the one with Nightlife installed, then one that asks for it.
    int version = 0;
    for (const int c : screen.children(screen.find(page, kGrownAspirations))) {
        if (screen.id(c) == kPleasure) {
            screen.setVisible(c, version++ == (pleasure ? 0 : 1));
        }
    }
    for (std::size_t i = 0; i < sliders_.size(); ++i) {
        sliders_[i].attach(screen, screen.find(page, kSliders[i]));
    }
    const int points = screen.find(page, kPointsLeft);
    pointsLeft_ = MeterBar(screen, points >= 0 ? screen.find(points, kFill) : -1, kPointsPicture, true, MadePerson::kPoints);
    popup_.attach(screen, page, kPopup);
    openHalf(Half::Aspiration);
}

void CreateSimPersonality::close() {
    if (screen_ != nullptr && popup_.window() >= 0) {
        screen_->remove(popup_.window());
    }
    *this = {};
}

void CreateSimPersonality::openHalf(Half half) {
    if (screen_ == nullptr) {
        return;
    }
    const bool first = half == Half::Aspiration || !grown_;
    screen_->setVisible(screen_->find(page_, kAspirationHalf), first);
    screen_->setVisible(screen_->find(page_, kTurnOnsHalf), !first);
    screen_->setChecked(screen_->find(page_, kAspirationTab), first);
    screen_->setChecked(screen_->find(page_, kTurnOnsTab), !first);
}

void CreateSimPersonality::show(const MadePerson& person, bool grown) {
    if (screen_ == nullptr) {
        return;
    }
    grown_ = grown;
    screen_->setEnabled(screen_->find(page_, kTurnOnsTab), grown);
    if (!grown) {
        openHalf(Half::Aspiration);
    }
    screen_->setVisible(screen_->find(page_, kGrownAspirations), grown);
    screen_->setVisible(screen_->find(page_, kYoungAspirations), !grown);
    showAspiration(grown ? person.aspiration : kGrowUp);
    showZodiac(person.sign);
    const int left = std::max(0, person.pointsLeft());
    for (std::size_t i = 0; i < sliders_.size(); ++i) {
        sliders_[i].show(person.traits[i], person.traits[i] + left);
    }
    pointsLeft_.show(left, MadePerson::kPoints);
    for (std::size_t i = 0; i < kSlots.size(); ++i) {
        showSlot(i, person.turnOns[i]);
    }
}

void CreateSimPersonality::showAspiration(int flag) {
    for (const std::uint32_t parent : {kGrownAspirations, kYoungAspirations}) {
        for (const int button : screen_->children(screen_->find(page_, parent))) {
            const std::uint32_t n = screen_->id(button) - kAspiration;
            screen_->setChecked(button, n >= 1 && n <= static_cast<std::uint32_t>(kAspirationCount) && flag == 1 << (n - 1));
        }
    }
}

void CreateSimPersonality::showZodiac(std::int16_t sign) {
    for (int i = 1; i <= kSignCount; ++i) {
        screen_->setChecked(screen_->find(page_, kSignButton + static_cast<std::uint32_t>(i)), i == sign);
        screen_->setVisible(screen_->find(page_, kSignPicture + static_cast<std::uint32_t>(i)), i == sign);
    }
    const bool known = sign >= 1 && sign <= kSignCount;
    screen_->setText(screen_->find(page_, kSignName),
                     known ? screen_->data().text(kSignTexts, kSignNames << 16 | static_cast<std::uint32_t>(sign)) : std::string());
}

void CreateSimPersonality::showSlot(std::size_t slot, int number) {
    const int window = screen_->find(page_, kSlots[slot]);
    const int filled = screen_->find(window, kSlots[slot] + kFilledButton), picture = screen_->find(window, kSlots[slot] + kSlotPicture);
    screen_->setVisible(screen_->find(window, kSlots[slot] + kEmptyButton), number == 0);
    screen_->setVisible(filled, number != 0);
    screen_->setTip(filled, number != 0 ? screen_->data().text(kUiText, ts2::content::turnOnName(number)) : std::string());
    const auto icon = number != 0 ? screen_->data().image(kImages, ts2::content::turnOnIcon(number)) : std::nullopt;
    screen_->setVisible(picture, icon.has_value());
    if (icon && picture >= 0) {
        screen_->setImage(picture, ts2::content::scaled(*icon, static_cast<std::uint32_t>(screen_->width(picture)),
                                                        static_cast<std::uint32_t>(screen_->height(picture))));
    }
}

CreateSimPersonality::Click CreateSimPersonality::clicked(int window) {
    if (screen_ == nullptr || window < 0) {
        return {};
    }
    const std::uint32_t id = screen_->id(window);
    if (id == kAspirationTab || id == kTurnOnsTab) {
        openHalf(id == kAspirationTab ? Half::Aspiration : Half::TurnOns);
        return {};
    }
    if (id > kAspiration && id <= kAspiration + static_cast<std::uint32_t>(kAspirationCount)) {
        const int flag = 1 << (id - kAspiration - 1);
        openAspirationPopup(flag);
        return {Action::Aspiration, flag};
    }
    if (id > kSignButton && id <= kSignButton + static_cast<std::uint32_t>(kSignCount)) {
        return {Action::Zodiac, static_cast<int>(id - kSignButton)};
    }
    for (std::size_t i = 0; i < kSlots.size(); ++i) {
        if (id == kSlots[i] + kEmptyButton || id == kSlots[i] + kFilledButton) {
            return {Action::TurnOnSlot, static_cast<int>(i)};
        }
    }
    return {};
}

bool CreateSimPersonality::mouseEvent(const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    if (screen_ == nullptr) {
        return false;
    }
    const bool left = e.button == ts2::platform::MouseButton::Left;
    if (e.type == Type::MouseMotion) {
        popup_.mouseAt(x, y);
    }
    for (std::size_t i = 0; i < sliders_.size(); ++i) {
        auto& slider = sliders_[i];
        const int before = slider.value();
        const bool wasHeld = slider.held();
        if (e.type == Type::MouseMotion) {
            slider.mouseMove(x, y);
        } else if (e.type == Type::MouseDown && left && slider.under(x, y)) {
            slider.mouseDown(x);
        } else if (e.type == Type::MouseUp && left && wasHeld) {
            slider.mouseUp();
            released_ = true;
        } else {
            continue;
        }
        if (slider.value() != before) {
            moved_ = Moved{i, static_cast<std::int16_t>(slider.value())};
        }
        if (wasHeld || slider.held()) {
            return true;
        }
    }
    return false;
}

void CreateSimPersonality::openAspirationPopup(int flag) {
    const int button = screen_->find(page_, grown_ ? kGrownAspirations : kYoungAspirations);
    popup_.show(button, [&](int popup) { fillAspirationPopup(popup, flag); });
}

void CreateSimPersonality::fillAspirationPopup(int popup, int flag) {
    auto& s = *screen_;
    const int wants = s.find(popup, kPopupWants), description = s.find(popup, kPopupText);
    if (popupHeight_ == 0) {
        popupHeight_ = s.height(popup);
        popupRoom_ = popupHeight_ - s.y(wants) - s.height(wants);
    }
    const auto text = aspirationText(s.data(), flag);
    s.setText(s.find(popup, kPopupTitle), text.title);
    s.setWrapped(description, true);
    s.setText(description, text.description);
    s.fitHeightToText(description);
    s.move(wants, s.x(wants), s.y(description) + s.height(description));
    const int height = std::max(popupHeight_, s.y(wants) + s.height(wants) + popupRoom_);
    s.resize(popup, s.width(popup), height);
    const int background = s.find(popup, kPopupBackground);
    s.resize(background, s.width(background), height);
    for (const int item : popupWants_) {
        s.remove(item);
    }
    popupWants_.clear();
    if (wants_ != nullptr) {
        const auto constants = s.childTexts(s.find(wants, kWantConstants));
        const auto constant = [&](const char* name, int other, int low, int high) {
            return std::clamp(ts2::ui::Screen::constantOf(constants, name, other), low, high);
        };
        showLifetimeWants(s, s.find(wants, kWantArea), lifetimeWants(*wants_, flag), constant("kCollapsedColumns", 5, 1, kMostWantCells),
                          constant("kCollapsedRows", 2, 1, kMostWantCells), constant("kCollapsedThumbMarginX", 1, 0, kMostWantMargin),
                          constant("kCollapsedThumbMarginY", 3, 0, kMostWantMargin), popupWants_);
    }
}

} // namespace app
