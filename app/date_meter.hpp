#pragma once

#include "content/ui_meters.hpp"
#include "popup_fade.hpp"
#include "ui/animated_bitmap.hpp"
#include "ui/screen.hpp"
#include "wants_panel.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The score meter at the top right of live mode while the selected Sim is on a date or an outing: how
// well it goes, the time left, and on a date the partner's picture, aspiration and wants.
class DateMeter {
public:
    enum class Kind { None, Date, Outing };
    struct Shown {
        Kind kind = Kind::None;
        std::int16_t sim = 0;   // the selected Sim
        float value = 0;        // how full the meter is, 0 to 1
        int minutes = 0;        // left
        int blinkMinutes = 0;   // the time blinks from here down
        std::int16_t partner = 0;  // the date's neighbor, 0 for none
        int aspiration = 0;        // the partner's aspiration flag
        std::string partnerName;
        const ts2::tga::Pixels* portrait = nullptr;  // null while it loads
        std::size_t wantSlots = 0;
    };

    // Shows the meter in a screen `width` wide, its top 20 below `under`. Call it every frame.
    void show(ts2::ui::Screen& screen, const Shown& shown, int width, int under, std::uint64_t nowMs);
    void hide();
    // The bottom of its window, 0 while hidden.
    int bottom() const { return root_ >= 0 ? screen_->y(root_) + screen_->height(root_) : 0; }
    // Whether the partner's wants are open, and the panel they are shown in.
    bool wantsOpen() const { return root_ >= 0 && wantsOpen_; }
    WantsPanel& wants() { return wants_; }
    // Whether the click was on the meter.
    bool clicked(int window);
    void mouseAt(int x, int y);
    // The sounds to play since the last call.
    std::vector<std::string> takeSounds() { return std::exchange(sounds_, {}); }

private:
    struct Animation {
        int window = -1;
        std::optional<ts2::ui::AnimatedBitmap> bitmap;
        std::uint64_t started = 0;
        std::optional<std::uint64_t> endMs;  // when an endless one stops, from its start
    };
    // Two windows of which one shows, the second while the score is Horrible.
    struct Backgrounds {
        PopupFade normal, horrible;
        void attach(ts2::ui::Screen& screen, int normalWindow, int horribleWindow);
        void show(bool shown, bool bad, bool atOnce);
        void tick();
    };

    bool load(ts2::ui::Screen& screen, Kind kind);
    void showValue(float value, bool atOnce, std::uint64_t nowMs);
    void showTime(int minutes, int blinkMinutes);
    void showPartner(const Shown& shown);
    void openWants(bool open);
    void showBackgrounds(bool atOnce);
    void play(Animation& animation, std::uint32_t id, std::uint32_t tableParent, bool endless, std::uint64_t nowMs);
    void stop(Animation& animation);
    void tick(Animation& animation, std::uint64_t nowMs);
    // One of the meter's own windows, -1 for none.
    int part(std::uint32_t id) const;

    ts2::ui::Screen* screen_ = nullptr;
    int root_ = -1;
    // Its windows by id, found before the wants are loaded into it: their script uses some of the same ids.
    std::map<std::uint32_t, int> parts_;
    Kind kind_ = Kind::None;
    std::int16_t sim_ = 0, partner_ = 0;
    int aspiration_ = 0;
    std::string partnerName_;
    const ts2::tga::Pixels* portrait_ = nullptr;
    int level_ = -1;
    bool horrible_ = false;
    int frames_ = 0;  // counted while the time blinks
    // The meter's fill.
    ts2::content::MeterMove move_{500};
    int fill_ = -1, column_ = -1;
    std::optional<int> stripe_;
    bool falling_ = false;
    ts2::tga::Pixels fillPicture_, gradient_;
    std::array<ts2::tga::Pixels, 2> stripes_;  // rising and falling
    Animation glow_, black_, dream_;
    Backgrounds panel_, meter_, smallWants_, fullWants_;
    WantsPanel wants_;
    int wantsWindow_ = -1;
    bool wantsOpen_ = false;
    bool wantsWished_ = false;  // left open by the player, for the next date
    bool fewWants_ = true;
    std::vector<std::string> sounds_;
};

} // namespace app
