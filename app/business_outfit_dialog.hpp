#pragma once

#include "create_sim_clothes.hpp"
#include "create_sim_head_bin.hpp"
#include "dialog_box.hpp"
#include "formats/scenegraph.hpp"
#include "formats/tga.hpp"
#include "hair_component.hpp"
#include "platform/platform.hpp"
#include "scene/age_data.hpp"
#include "scene/outfit_hair.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace app {

// Plan Business Outfit (Dialog type 0x29, UI script 0xABBA6500), opened by "Set Outfit" at a
// business: a view of the Sim beside the hairs and clothes to make a business outfit of, or the
// business outfits the lot keeps. A new outfit starts as the one the Sim wears now.
class BusinessOutfitDialog {
public:
    using Lists = std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>;
    // A business outfit the lot keeps, by its number.
    struct Saved {
        std::uint32_t number = 0;
        ts2::scene::AgeData data;
    };
    struct Source {
        ts2::scene::AgeData start;       // see ts2::scene::businessOutfitStart
        CreateSimClothes::Source clothes;  // its `worn` is the dialog's own
        HairComponent::Source hairs;
        std::function<void(ts2::scene::AgeData&, const ts2::scene::HairSlots&, const std::string& tone)> wearHairs;
        std::function<void(ts2::scene::AgeData&, const ts2::scenegraph::Link& piece, std::uint32_t category, std::uint32_t part)> wearPiece;
        std::function<std::vector<Saved>()> saved;  // those that suit the Sim
        std::function<bool()> anySaved;             // whether the lot keeps any, suiting or not
        std::function<std::optional<ts2::tga::Pixels>(const Saved&)> savedPicture;
        std::function<std::uint32_t(const ts2::scene::AgeData& planned)> add;  // gives its number
        std::function<void(std::uint32_t number)> remove;
        // The Sim wearing part lists (see ts2::scene::wornOutfit), turned `turn` radians, the camera at
        // `zoom` of its usual distance.
        std::function<std::optional<ts2::tga::Pixels>(const Lists& outfit, unsigned width, unsigned height, float turn, float zoom)> simView;
    };

    // Shows the dialog in the middle of a `width` x `height` screen. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Source source);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button. The answer once given: true for OK, false for Cancel.
    std::optional<bool> clicked(ts2::ui::Screen& screen, int window);
    // True when a page bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    // After OK, the number of the outfit the Sim is to have, 0 for none.
    std::uint32_t chosen() const { return selected_; }

    // Dragging the Sim view turns the Sim (see PlanOutfitDialog).
    bool overSimView(const ts2::ui::Screen& screen, int x, int y) const;
    void startTurn(int x);
    void turnTo(int x);
    std::array<int, 2> endTurn(const ts2::ui::Screen& screen);
    bool turning() const { return turnFrom_.has_value(); }
    // Once a frame: moves the camera while one of its buttons is held, then draws the Sim view again
    // when it changed or the Sim's hair `swings`.
    void update(ts2::ui::Screen& screen, bool swings);

private:
    enum class Tab { Saved, Hair, Clothes };

    void showTab(ts2::ui::Screen& screen, Tab tab);
    void refresh(ts2::ui::Screen& screen);
    void listSaved(ts2::ui::Screen& screen);
    void showParts(ts2::ui::Screen& screen);
    void showSimView(ts2::ui::Screen& screen);
    void planned(std::uint32_t parts);
    void pickHair();
    void pickSaved(std::size_t at);
    std::uint32_t addPlanned();
    void askDelete(ts2::ui::Screen& screen);
    void deleteSelected(ts2::ui::Screen& screen);
    void moveCamera(ts2::ui::Screen& screen);

    int root_ = -1;
    int modalBefore_ = -1;
    int width_ = 0, height_ = 0;
    Source source_;
    ts2::scene::AgeData planned_;
    std::uint32_t category_ = 0;  // the outfit the next change is copied from
    Tab tab_ = Tab::Hair;
    bool changed_ = false, partsShown_ = false;
    std::vector<Saved> saved_;
    std::uint32_t selected_ = 0;
    CreateSimClothes clothes_;
    HairComponent hair_;
    CreateSimHeadBin bin_;
    DialogBox ask_;
    float turn_ = 0, zoom_ = 1;
    std::optional<int> turnFrom_;
    bool moved_ = false;
    std::optional<std::uint64_t> heldSince_;
};

} // namespace app
