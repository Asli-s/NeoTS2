#include "live_panel.hpp"

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11;
constexpr std::uint32_t kWantsScript = 0x49064900, kNeedsScript = 0x49064905, kRelationshipsScript = 0x49065002;
// The needs and simology panels' two backgrounds, one for the wants open and one for them closed.
// The same two ids are used the other way round in each.
constexpr std::uint32_t kNeedsBackgroundOpen = 0xA001, kNeedsBackgroundClosed = 0xA002;
constexpr std::uint32_t kSimologyBackgroundClosed = 0xA001, kSimologyBackgroundOpen = 0xA002;
constexpr std::uint32_t kJobScript = 0x49065003, kSimologyScript = 0x49064820, kRewardsScript = 0x49064800;

// The frame's pieces: each comes in a version for wants closed and one for wants open.
constexpr std::uint32_t kFrontCapClosed = 0xA94E97F3, kFrontCapOpen = 0xA94E97F1;
constexpr std::uint32_t kEndCapClosed = 0xA94E97F2, kEndCapClosedSub = 0xA94E97EB;
constexpr std::uint32_t kEndCapOpen = 0xA94E97E6, kEndCapOpenSub = 0xA94E97EC;
constexpr std::uint32_t kWantsClosedOverlay = 0xA94E97F7, kWantsOpenOverlay = 0xA94E97F6, kWantsPopout = 0x2E9CAC56;
constexpr std::uint32_t kWantsTile = 0xA94E97E5, kSubTile = 0xA94E97F5;
// The glow over the wants as their frame grows, an alpha fade whose constants table is its parent's.
constexpr std::uint32_t kWantsGlow = 0x0EB70B73, kConstantsTable = 0x8D9DF6D4;
constexpr std::uint32_t kWantsHolder = 0xA94E97E7, kSubHolder = 0xA94E97EA;
constexpr std::uint32_t kMoodClosed = 0x49064801, kMoodOpen = 0x49064802;
constexpr std::uint32_t kButtonsClosed = 0xA94E97E8, kButtonsOpen = 0xA94E97F4;
constexpr std::uint32_t kAspirations = 0xCD8B8B10;
// The small buttons, in both button columns.
constexpr std::uint32_t kNeedsButton = 0x0D8AB291, kRelationshipsButton = 0x17DEFBF5, kJobButton = 0x57DEFBF4,
                        kSimologyButton = 0x47DEFBF2;
// The last slot holds the inventory (rewards) button for family Sims, or the roommate
// satisfaction button for roommates. The script shows the roommate one by default.
constexpr std::uint32_t kInventoryButton = 0x8B85BA4E, kRoommateButton = 0x8B85BADD;
// The thermometer beside the portrait and its pictures from hottest to coldest: very hot, hot,
// neutral, cold and very cold.
constexpr std::uint32_t kThermometer = 0x7235F4C8;
constexpr std::uint32_t kThermometerPictures[] = {0xC0A0, 0xC0A1, 0xC0A4, 0xC0A3, 0xC0A2};

// Where the frame starts its right-hand part (x within the panel), for wants closed and open.
constexpr int kClosedFrontX = 316, kClosedStartX = 343;
constexpr int kOpenFrontX = 500, kOpenStartX = 524;
constexpr int kFrameY = 136;
// A sub-panel's bottom sits on the panel's bottom, as the game places needs and Simology.
constexpr int kPanelBottom = 280;
// A sub-panel's end cap sits this far left of its content's right edge.
constexpr int kEndCapInset = 35;

// The aspiration buttons by Aspiration flag (bit 0 first): Romance, Family, Fortune, (unused),
// Popularity, Knowledge, Grow Up, Pleasure, Grilled Cheese.
constexpr std::uint32_t kAspirationButtons[] = {0xCD8B8B13, 0xCD8B8B11, 0xCD8B8B14, 0,          0xCD8B8B15,
                                                0xCD8B8B12, 0xCD8B8B16, 0xCD8B8B17, 0xCD8B8B18};

} // namespace

void LivePanel::attach(ts2::ui::Screen& screen, int panel) {
    screen_ = &screen;
    panel_ = panel;
    wantsContent_ = screen.load(kScripts, kWantsScript, 0, 0, screen.find(panel, kWantsHolder));
    wants_.attach(screen, wantsContent_);
    needsContent_ = screen.load(kScripts, kNeedsScript, 0, 0, screen.find(panel, kSubHolder));
    needs_.attach(screen, needsContent_);
    mood_.attach(screen, panel);
    for (std::size_t bit = 0; bit < aspirationButtons_.size(); ++bit) {
        aspirationButtons_[bit] = kAspirationButtons[bit] != 0 ? screen.find(panel, kAspirationButtons[bit]) : -1;
    }
    aspirationBars_.attach(screen, panel);
    aspirationPopup_.attach(screen, panel);
    moodPopup_.attach(screen, panel, MoodPopup::kSimScript);
    ltaPopup_.attach(screen, panel);
    influencePopup_.attach(screen, panel);
    age_.attach(screen, panel);
    relationshipsContent_ = screen.load(kScripts, kRelationshipsScript, 0, 0, screen.find(panel, kSubHolder));
    jobContent_ = screen.load(kScripts, kJobScript, 0, 0, screen.find(panel, kSubHolder));
    simologyContent_ = screen.load(kScripts, kSimologyScript, 0, 0, screen.find(panel, kSubHolder));
    simology_.attach(screen, simologyContent_);
    rewardsContent_ = screen.load(kScripts, kRewardsScript, 0, 0, screen.find(panel, kSubHolder));
    rewards_.attach(screen, rewardsContent_);
    job_.attach(screen, jobContent_);
    majorPopup_.attach(screen, jobContent_);
    relationships_.attach(screen, relationshipsContent_);
    screen.setVisible(screen.find(panel, kAspirations), true);
    wantsTileFade_.attach(screen, screen.find(panel, kWantsTile));
    frontCapOpenFade_.attach(screen, screen.find(panel, kFrontCapOpen));
    // Only family Sims are selectable so far.
    for (const std::uint32_t column : {kButtonsClosed, kButtonsOpen}) {
        const int c = screen.find(panel, column);
        screen.setVisible(screen.find(c, kInventoryButton), true);
        screen.setVisible(screen.find(c, kRoommateButton), false);
    }
    screen.setVisible(screen.find(panel, kThermometer), true);
    thermometerShown_ = -1;
    layout();
}

void LivePanel::setTemperature(int temperature, std::span<const std::int16_t> thresholds) {
    // The first threshold the temperature reaches picks the picture, none of them the coldest.
    int shown = 0;
    while (shown < 4 && (static_cast<std::size_t>(shown) >= thresholds.size() || temperature < thresholds[static_cast<std::size_t>(shown)])) {
        ++shown;
    }
    if (screen_ == nullptr || shown == thermometerShown_) {
        return;
    }
    thermometerShown_ = shown;
    const int thermometer = screen_->find(panel_, kThermometer);
    for (std::size_t i = 0; i < std::size(kThermometerPictures); ++i) {
        screen_->setVisible(screen_->find(thermometer, kThermometerPictures[i]), static_cast<int>(i) == shown);
    }
}

bool LivePanel::clicked(int window) {
    if (screen_ == nullptr) {
        return false;
    }
    const std::uint32_t id = screen_->id(window);
    auto toggle = [&](Sub sub) { sub_ = sub_ == sub ? Sub::None : sub; };
    if (screen_->parent(window) == screen_->find(panel_, kAspirations) || id == AspirationPopup::kButton || id == InfluencePopup::kButton) {
        wantsOpen_ = !wantsOpen_;
        setGrow(tallWants_ ? Grow::Tall : Grow::Short);
    } else if (id == kNeedsButton) {
        toggle(Sub::Needs);
    } else if (id == kRelationshipsButton) {
        toggle(Sub::Relationships);
    } else if (id == kJobButton) {
        toggle(Sub::Job);
    } else if (id == kSimologyButton) {
        toggle(Sub::Simology);
    } else if (id == kInventoryButton) {
        toggle(Sub::Rewards);
    } else {
        return (wantsOpen_ && wants_.clicked(window)) || simology_.clicked(window) || job_.clicked(window) || relationships_.clicked(window) ||
               rewards_.clicked(window);
    }
    layout();
    return true;
}

void LivePanel::setAspiration(std::int16_t aspiration) {
    if (screen_ == nullptr) {
        return;
    }
    for (std::size_t bit = 0; bit < aspirationButtons_.size(); ++bit) {
        if (aspirationButtons_[bit] >= 0) {
            screen_->setVisible(aspirationButtons_[bit], (aspiration & (1 << bit)) != 0);
        }
    }
}

void LivePanel::setWants(const std::vector<WantsPanel::Want>& wants, const std::vector<WantsPanel::Want>& fears, std::size_t wantSlots,
                         std::size_t fearSlots, const WantsPanel::Refill& refill) {
    tallWants_ = wantSlots > 4;
    const bool sameSim = refill.sim == growSim_;
    growSim_ = refill.sim;
    if (!sameSim || !wantsOpen_) {
        setGrow(tallWants_ ? Grow::Tall : Grow::Short);
        // Another Sim's frame shows at once, without the tile and front cap fading.
        if (!sameSim) {
            wantsTileFade_.jump();
            frontCapOpenFade_.jump();
        }
    } else if (!tallWants_) {
        setGrow(Grow::Short);
    } else if (grow_ == Grow::Short) {
        setGrow(playGlow(false) ? Grow::GlowIn : Grow::Tall);
    }
    if ((grow_ == Grow::GlowIn || grow_ == Grow::GlowOut) && glow_) {
        auto& s = *screen_;
        const int window = s.find(panel_, kWantsGlow);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - glowStarted_).count();
        const auto state = glow_->at(static_cast<std::uint32_t>(std::clamp<long long>(ms, 0, UINT32_MAX)));
        const int frame = grow_ == Grow::GlowOut ? glow_->frames() - 1 - state.frame : state.frame;
        s.setImageColor(window, {1, 1, 1, static_cast<float>(glow_->alpha(frame)) / 255.0f});
        if (state.done) {
            if (grow_ == Grow::GlowIn) {
                setGrow(playGlow(true) ? Grow::GlowOut : Grow::Tall);
            } else {
                setGrow(Grow::Tall);
            }
        }
    }
    // The wants keep the old layout while the glow fades in.
    wants_.show(wants, fears, grow_ == Grow::GlowIn ? std::min<std::size_t>(wantSlots, 4) : wantSlots, fearSlots, refill);
}

void LivePanel::setGrow(Grow grow) {
    if (grow == Grow::Short || grow == Grow::Tall) {
        stopGlow();
    }
    const bool wasTall = grow_ == Grow::GlowOut || grow_ == Grow::Tall;
    grow_ = grow;
    if ((grow == Grow::GlowOut || grow == Grow::Tall) != wasTall) {
        layout();
    }
}

bool LivePanel::playGlow(bool reverse) {
    auto& s = *screen_;
    const int window = s.find(panel_, kWantsGlow);
    if (window < 0) {
        return false;
    }
    ts2::ui::AnimatedBitmap glow(s.childTexts(s.find(s.parent(window), kConstantsTable)), s.imageSize(window)[0], s.width(window));
    if (glow.type() != ts2::ui::AnimatedBitmap::Type::AlphaFade || !glow.play(0)) {
        return false;
    }
    glowSound_ = glow.startSound();
    glow_ = std::move(glow);
    glowStarted_ = std::chrono::steady_clock::now();
    s.setImageColor(window, {1, 1, 1, static_cast<float>(glow_->alpha(reverse ? glow_->frames() - 1 : 0)) / 255.0f});
    s.setVisible(window, true);
    return true;
}

void LivePanel::stopGlow() {
    glow_.reset();
    if (screen_ != nullptr) {
        screen_->setVisible(screen_->find(panel_, kWantsGlow), false);
    }
}

void LivePanel::layout() {
    auto& s = *screen_;
    auto show = [&](std::uint32_t id, bool visible) { s.setVisible(s.find(panel_, id), visible); };
    auto place = [&](std::uint32_t id, int x, int y) { s.move(s.find(panel_, id), x, y); };

    // Wants and fears.
    const int front = wantsOpen_ ? kOpenFrontX : kClosedFrontX, start = wantsOpen_ ? kOpenStartX : kClosedStartX;
    show(kWantsClosedOverlay, !wantsOpen_);
    show(kWantsOpenOverlay, wantsOpen_);
    show(kWantsHolder, wantsOpen_);
    place(kWantsHolder, 333, 92);
    // Each holder is as big as what it holds.
    s.resize(s.find(panel_, kWantsHolder), s.width(wantsContent_), s.height(wantsContent_));
    // The tile is the wants' background, from the closed front cap's place to the open one. With
    // more than 4 want slots the taller popout background stands in for the tile and the open front cap.
    const bool tall = wantsOpen_ && (grow_ == Grow::GlowOut || grow_ == Grow::Tall);
    wantsTileFade_.show(wantsOpen_ && !tall);
    place(kWantsTile, kClosedFrontX, kFrameY);
    s.resize(s.find(panel_, kWantsTile), kOpenFrontX - kClosedFrontX, s.height(s.find(panel_, kWantsTile)));
    show(kWantsPopout, tall);
    place(kWantsPopout, kClosedFrontX, s.y(s.find(panel_, kWantsPopout)));
    show(kFrontCapClosed, !wantsOpen_);
    frontCapOpenFade_.show(wantsOpen_ && !tall);
    moodPopup_.setWantsOpen(wantsOpen_);
    place(wantsOpen_ ? kFrontCapOpen : kFrontCapClosed, front, kFrameY);
    for (const auto [closed, open] : {std::pair{kButtonsClosed, kButtonsOpen}, std::pair{kMoodClosed, kMoodOpen}}) {
        show(closed, !wantsOpen_);
        show(open, wantsOpen_);
        place(wantsOpen_ ? open : closed, front, kFrameY);
    }
    // The mood meter shows only beside the needs or no sub-panel.
    if (sub_ != Sub::None && sub_ != Sub::Needs) {
        show(kMoodClosed, false);
        show(kMoodOpen, false);
    }

    // The sub-panel, after the wants: its holder, tile and end cap.
    int content = -1;
    switch (sub_) {
    case Sub::None: break;
    case Sub::Needs: content = needsContent_; break;
    case Sub::Relationships: content = relationshipsContent_; break;
    case Sub::Job: content = jobContent_; break;
    case Sub::Simology: content = simologyContent_; break;
    case Sub::Rewards: content = rewardsContent_; break;
    }
    s.setVisible(needsContent_, sub_ == Sub::Needs);
    s.setVisible(simologyContent_, sub_ == Sub::Simology);
    s.setVisible(rewardsContent_, sub_ == Sub::Rewards);
    s.setVisible(jobContent_, sub_ == Sub::Job);
    job_.setExpanded(wantsOpen_);
    s.setVisible(s.find(needsContent_, kNeedsBackgroundOpen), wantsOpen_);
    s.setVisible(s.find(needsContent_, kNeedsBackgroundClosed), !wantsOpen_);
    s.setVisible(s.find(simologyContent_, kSimologyBackgroundOpen), wantsOpen_);
    s.setVisible(s.find(simologyContent_, kSimologyBackgroundClosed), !wantsOpen_);
    s.setVisible(relationshipsContent_, sub_ == Sub::Relationships);
    relationships_.setMaximized(wantsOpen_);
    simology_.setMaximized(wantsOpen_);
    rewards_.setMaximized(wantsOpen_);
    show(kSubHolder, content >= 0);
    show(kSubTile, content >= 0);
    place(kSubTile, start, kFrameY);
    if (content >= 0) {
        place(kSubHolder, start - 10, kPanelBottom - s.height(content));
        s.resize(s.find(panel_, kSubHolder), s.width(content), s.height(content));
    }
    const std::uint32_t endCap = wantsOpen_ ? (content >= 0 ? kEndCapOpenSub : kEndCapOpen) : (content >= 0 ? kEndCapClosedSub : kEndCapClosed);
    for (const std::uint32_t cap : {kEndCapClosed, kEndCapClosedSub, kEndCapOpen, kEndCapOpenSub}) {
        show(cap, cap == endCap);
    }
    const int endX = content >= 0 ? start - 10 + s.width(content) - kEndCapInset : start;
    place(endCap, endX, kFrameY);
    // The sub-panel's background tile runs up to its end cap.
    s.resize(s.find(panel_, kSubTile), endX - start, s.height(s.find(panel_, kSubTile)));
    // The panel ends where its end cap does (406 wide closed, 587 with only the wants open).
    s.resize(panel_, endX + s.width(s.find(panel_, endCap)), s.height(panel_));

    // The aspiration button shows the close arrow while wants are open.
    for (const int button : s.children(s.find(panel_, kAspirations))) {
        s.setChecked(button, wantsOpen_);
    }
    // The small buttons show which sub-panel is open.
    for (const std::uint32_t column : {kButtonsClosed, kButtonsOpen}) {
        const int c = s.find(panel_, column);
        s.setChecked(s.find(c, kNeedsButton), sub_ == Sub::Needs);
        s.setChecked(s.find(c, kRelationshipsButton), sub_ == Sub::Relationships);
        s.setChecked(s.find(c, kJobButton), sub_ == Sub::Job);
        s.setChecked(s.find(c, kSimologyButton), sub_ == Sub::Simology);
        s.setChecked(s.find(c, kInventoryButton), sub_ == Sub::Rewards);
    }
}

} // namespace app
