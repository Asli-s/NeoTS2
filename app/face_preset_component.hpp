#pragma once

#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// One face part's presets in Create a Sim (the archetype component). The preset the face was last
// blended toward in full within this part is checked.
class FacePresetComponent {
public:
    struct Item {
        std::string family;
        float weight = 0;  // how far the face's last step went toward it within this part, 0 to 1
    };

    void attach(ts2::ui::Screen& screen, int component);
    void clear();
    bool attached() const { return component_ >= 0; }
    // kCAFArchetypeBinName, and kCAFArchetypeRegionMask (empty for the whole face).
    const std::string& list() const { return list_; }
    const std::string& regions() const { return regions_; }
    const std::string& pictureRegion() const { return pictureRegion_; }

    // Keeps the page when the presets are the same ones. `pictureOf` is asked once per preset.
    void setItems(ts2::ui::Screen& screen, std::vector<Item> items, std::function<std::optional<ts2::tga::Pixels>(const std::string&)> pictureOf);
    void forgetPictures() { pictures_.clear(); }
    // The family of a preset picked.
    std::optional<std::string> clicked(ts2::ui::Screen& screen, int window);
    // True when the page bar or a right click on a preset took the event.
    bool mouseEvent(const ts2::platform::Event& e, int x, int y);
    std::optional<std::string> takeNudge() { return std::exchange(nudge_, std::nullopt); }
    void tick();

private:
    struct Shown {
        int item = -1, button = -1;
        std::size_t index = 0;
    };
    void showPage(ts2::ui::Screen& screen);
    bool inside(int window, int x, int y) const;

    int component_ = -1;
    std::string list_, regions_, pictureRegion_;
    std::uint32_t itemScript_ = 0;
    std::size_t columns_ = 3, rows_ = 2, perPage_ = 6, first_ = 0;
    std::vector<Item> items_;
    std::vector<Shown> shown_;
    std::function<std::optional<ts2::tga::Pixels>(const std::string&)> pictureOf_;
    std::map<std::string, std::optional<ts2::tga::Pixels>> pictures_;
    std::optional<std::string> nudge_;
    GameScrollBar bar_;
    ts2::ui::Screen* screen_ = nullptr;
};

} // namespace app
