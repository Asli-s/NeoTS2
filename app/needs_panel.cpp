#include "needs_panel.hpp"

#include "content/ui_meters.hpp"
#include "sim/motives.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>

namespace app {

namespace {

namespace motive = ts2::sim::motive;

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
// A needs bar: its script, its fill picture and the gradient it is coloured from.
constexpr std::uint32_t kBarScript = 0x4906500B;
constexpr std::uint32_t kFillPicture = 0x000B2050, kBarGradient = 0x000B2060;
// The bar script's arrow windows, in the order they appear: for a falling need, then a rising one.
constexpr std::uint32_t kFallingArrows[] = {4, 5, 6}, kRisingArrows[] = {3, 2, 1};
// The bar's windows: the bar, its fill and the need's name.
constexpr std::uint32_t kBar = 7, kFill = 3, kName = 8;
// The needs script's layouts.
constexpr std::uint32_t kToddler = 0xA003, kChild = 0xA004, kTeenAdultElder = 0xA005;
constexpr std::uint32_t kOtherLayouts[] = {0xA006, 0xA007, 0xA008, 0xA009, 0xA00A};
// The pets' layouts, for grown pets and for puppies and kittens, and the rest hidden with them.
constexpr std::uint32_t kGrownPet = 0xA007, kYoungPet = 0xA008;
constexpr std::uint32_t kNotPetLayouts[] = {0xA003, 0xA004, 0xA005, 0xA006, 0xA009, 0xA00A};
// Life stages (person data 0x3A) with their own layout.
constexpr std::int16_t kToddlerStage = 2, kChildStage = 3;
// A pet's motive 1, Chew for dogs and Scratch for cats.
constexpr std::size_t kPetMotive1 = 1;
// How often the arrows look at the needs.
constexpr auto kSampleTime = std::chrono::milliseconds(500);

// The need names: string table 0x82 of the Live text package (group 0x7F96C284).
constexpr std::uint32_t kLiveText = 0x7F96C284, kNeedNames = 0x82;
std::uint32_t nameString(std::size_t m) {
    switch (m) {
    case motive::kHunger: return 0x02;
    case motive::kEnergy: return 0x04;
    case motive::kComfort: return 0x06;
    case motive::kFun: return 0x08;
    case motive::kHygiene: return 0x0A;
    case motive::kSocial: return 0x0C;
    case motive::kBladder: return 0x0E;
    case motive::kEnvironment: return 0x10;
    default: return 0;
    }
}
// A pet's need names are the Sims' ones moved down this many entries.
constexpr std::uint32_t kPetNames = 0x13;
// Motive 1's name for dogs (species 1 and 2) and for cats (species 3).
constexpr std::uint32_t kChew = 0x25, kScratch = 0x23;

} // namespace

void NeedsPanel::attach(ts2::ui::Screen& screen, int content, bool pets) {
    screen_ = &screen;
    content_ = content;
    pets_ = pets;
    dragged_ = nullptr;
    fill_ = screen.data().image(kImages, kFillPicture).value_or(ts2::tga::Pixels{});
    gradient_ = screen.data().image(kImages, kBarGradient).value_or(ts2::tga::Pixels{});
    if (pets) {
        layouts_[0] = build(kYoungPet, {{0xA1, motive::kHunger}, {0xA2, motive::kComfort}, {0xA3, motive::kBladder},
                                        {0xA4, motive::kEnergy}, {0xA6, motive::kSocial}});
        layouts_[1] = build(kGrownPet, {{0xA1, motive::kHunger}, {0xA2, motive::kComfort}, {0xA3, motive::kBladder},
                                        {0xA4, motive::kEnergy}, {0xA5, motive::kFun}, {0xA6, motive::kSocial},
                                        {0xA7, motive::kHygiene}, {0xA8, kPetMotive1}});
        for (const std::uint32_t id : kNotPetLayouts) {
            screen.setVisible(screen.find(content, id), false);
        }
        return;
    }
    // Each layout's slots and the motive each shows.
    layouts_[0] = build(kToddler, {{0xA1, motive::kHunger}, {0xA7, motive::kHygiene}, {0xA3, motive::kBladder},
                                   {0xA4, motive::kEnergy}, {0xA5, motive::kFun}, {0xA6, motive::kSocial}});
    layouts_[1] = build(kChild, {{0xA1, motive::kHunger}, {0xA2, motive::kComfort}, {0xA7, motive::kHygiene}, {0xA3, motive::kBladder},
                                 {0xA4, motive::kEnergy}, {0xA5, motive::kFun}, {0xA6, motive::kSocial}});
    layouts_[2] = build(kTeenAdultElder, {{0xA1, motive::kHunger}, {0xA2, motive::kComfort}, {0xA7, motive::kHygiene},
                                          {0xA3, motive::kBladder}, {0xA4, motive::kEnergy}, {0xA5, motive::kFun},
                                          {0xA6, motive::kSocial}, {0xA8, motive::kEnvironment}});
    for (const std::uint32_t id : kOtherLayouts) {
        screen.setVisible(screen.find(content, id), false);
    }
}

NeedsPanel::Layout NeedsPanel::build(std::uint32_t group, const std::vector<std::pair<std::uint32_t, std::size_t>>& slots) {
    auto& s = *screen_;
    Layout layout;
    layout.group = s.find(content_, group);
    // The bar script has several windows at its top, the first one an arrow. Loading moves the
    // first window to the place it is given, so the script is given that arrow's own place.
    const auto script = s.data().script(kScripts, kBarScript);
    const auto area = script && !script->empty() ? script->front().list("area") : std::vector<std::int64_t>{};
    const int x = area.size() == 4 ? static_cast<int>(area[0]) : 0, y = area.size() == 4 ? static_cast<int>(area[1]) : 0;
    for (const auto& [slotId, m] : slots) {
        // The bar script has several top windows, so its windows are looked up in the slot.
        const int bar = s.find(layout.group, slotId);
        if (bar < 0 || s.load(kScripts, kBarScript, x, y, bar) < 0) {
            continue;
        }
        s.setText(s.find(bar, kName), needName(m, 0));
        Bar shown{m, s.find(s.find(bar, kBar), kFill), -1, bar};
        showArrows(shown, 0);
        layout.bars.push_back(std::move(shown));
    }
    return layout;
}

std::string NeedsPanel::needName(std::size_t m, std::int16_t species) const {
    std::uint32_t entry = nameString(m);
    if (pets_) {
        if (m == kPetMotive1) {
            entry = species == 1 || species == 2 ? kChew : species == 3 ? kScratch : 0;
        } else if (entry != 0) {
            entry += kPetNames;
        }
    }
    return entry != 0 ? screen_->data().text(kLiveText, kNeedNames << 16 | entry) : std::string();
}

void NeedsPanel::show(std::int16_t sim, std::int16_t lifeStage, std::int16_t species, const std::array<int, 16>& motives, bool open) {
    if (screen_ == nullptr) {
        return;
    }
    // Motive 1's name goes by the pet's species.
    if (pets_ && species != species_) {
        species_ = species;
        for (const Bar& bar : layouts_[1].bars) {
            if (bar.motive == kPetMotive1) {
                screen_->setText(screen_->find(bar.window, kName), needName(bar.motive, species));
            }
        }
    }
    // Another Sim's needs start without arrows.
    if (sim != sim_) {
        sim_ = sim;
        for (Layout& layout : layouts_) {
            for (Bar& bar : layout.bars) {
                bar.trend.clear();
                showArrows(bar, 0);
            }
        }
    }
    const std::size_t shown = pets_ ? (ts2::content::petAgeGroup(lifeStage) == 0 ? 0 : 1)
                                    : lifeStage == kToddlerStage ? 0 : lifeStage == kChildStage ? 1 : 2;
    for (std::size_t i = 0; i < layouts_.size(); ++i) {
        screen_->setVisible(layouts_[i].group, i == shown);
    }
    if (shown != shown_) {
        dragged_ = nullptr;
    }
    shown_ = shown;
    for (Bar& bar : layouts_[shown].bars) {
        const int row = ts2::content::meterRow(motives[bar.motive], -100, 100, static_cast<int>(gradient_.height));
        if (row != bar.row) {
            screen_->setImage(bar.fill, ts2::content::paintBar(fill_, gradient_, row));
            bar.row = row;
        }
    }
    // Every half second while the panel shows, each need's value is added to its trend.
    const auto now = std::chrono::steady_clock::now();
    if (open && now - lastSample_ >= kSampleTime) {
        lastSample_ = now;
        for (Bar& bar : layouts_[shown].bars) {
            bar.trend.add(motives[bar.motive]);
            showArrows(bar, bar.trend.arrows());
        }
    }
}

void NeedsPanel::setDrag(bool on) {
    drag_ = on;
    if (!on) {
        dragged_ = nullptr;
    }
}

void NeedsPanel::mouseButton(int x, int y, bool down) {
    if (!down) {
        dragged_ = nullptr;
        return;
    }
    if (screen_ == nullptr || !drag_) {
        return;
    }
    for (Bar& bar : layouts_[shown_].bars) {
        bool visible = bar.fill >= 0;
        for (int w = bar.fill; w >= 0 && visible; w = screen_->parent(w)) {
            visible = screen_->visible(w);
        }
        if (!visible) {
            continue;
        }
        const auto at = screen_->position(bar.fill);
        if (x > at[0] && x < at[0] + screen_->width(bar.fill) && y > at[1] && y < at[1] + screen_->height(bar.fill)) {
            dragged_ = &bar;
            draggedValue_ = INT_MIN;
            dragTo(x);
            return;
        }
    }
}

void NeedsPanel::mouseMoved(int x, int y) {
    (void)y;
    if (dragged_ != nullptr && screen_ != nullptr) {
        dragTo(x);
    }
}

// The fill's width spans -100 to 100, rounded down.
void NeedsPanel::dragTo(int x) {
    constexpr int kLow = -100, kHigh = 100;
    const auto at = screen_->position(dragged_->fill);
    const int width = screen_->width(dragged_->fill);
    if (width <= 0) {
        return;
    }
    const int dx = std::clamp(x, at[0], at[0] + width) - at[0];
    const float v = static_cast<float>(dx) * (static_cast<float>(kHigh - kLow) / static_cast<float>(width)) + static_cast<float>(kLow);
    const int value = std::clamp(static_cast<int>(std::floor(v)), kLow, kHigh);
    if (value == draggedValue_) {
        return;
    }
    draggedValue_ = value;
    const int row = ts2::content::meterRow(value, kLow, kHigh, static_cast<int>(gradient_.height));
    if (row != dragged_->row) {
        screen_->setImage(dragged_->fill, ts2::content::paintBar(fill_, gradient_, row));
        dragged_->row = row;
    }
    edits_.push_back({dragged_->motive, value});
}

void NeedsPanel::showArrows(const Bar& bar, int arrows) {
    for (std::size_t i = 0; i < 3; ++i) {
        const std::size_t count = static_cast<std::size_t>(std::abs(arrows));
        screen_->setVisible(screen_->find(bar.window, kFallingArrows[i]), arrows < 0 && i < count);
        screen_->setVisible(screen_->find(bar.window, kRisingArrows[i]), arrows > 0 && i < count);
    }
}

} // namespace app
