#pragma once

#include "formats/tga.hpp"
#include "popup_fade.hpp"
#include "popup_layout.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The live panel's relationships: a page of thumbnails of the Sims the selected Sim knows (six in a
// row, or two rows when expanded), each with its daily and lifetime meters and icons, picked by a
// filter (household, family, friends, chemistry or all) and turned a page at a time. A click on a
// thumbnail highlights it and shows its relationship popup over the thumbnails.
class RelationshipsPanel {
public:
    // A Sim the selected Sim knows, as the panel's list holds it.
    struct Person {
        std::int16_t neighbor = 0;
        int daily = 0, lifetime = 0;     // relationship values 0 and 2
        std::int16_t flags = 0;          // relationship value 1 (bit 15: listed)
        int chemistry = 0;               // 1..7
        int chemistryKey = 0;            // the chemistry filter's order (highest first)
        // The selected Sim's Furious and Contact tokens for this Sim (value 2 over value 1): the enemy
        // and contact overlays, and the popup's "Furious" and contact lines.
        float enemy = 0, contact = 0;
        bool family = false, household = false, pet = false, female = false;
        std::int16_t species = 0;        // the Sim's person data 0xBA, 0 a person
        bool coins = false;              // the gold coins icon (what sets it is not read)
        bool skip = false;               // never listed
        int sortGroup = 0;               // listed first when lower (before lifetime)
        std::string sortName, sortName2;  // then by these
        std::string name;                 // the portrait's tip and the popup's title, first name and surname
        const ts2::tga::Pixels* picture = nullptr;

        bool operator==(const Person&) const = default;
    };

    // `content` is the loaded relationships script's root window.
    void attach(ts2::ui::Screen& screen, int content);

    // Handles a click on the panel's buttons (filters, pages, expand). Returns whether it was one.
    bool clicked(int window);

    // Whether the Family Tree button was clicked since last asked.
    bool takeFamilyTreeClicked() { return std::exchange(familyTreeClicked_, false); }

    // Shows the "maximized" art (wants open) or the "minimized" one.
    void setMaximized(bool maximized);

    // Shows the selected Sim's list. `species` is the selected Sim's (person data 0xBA, 0 a person).
    void show(std::vector<Person> people, std::int16_t species);
    // The mouse is at (x, y): the popup hides once it leaves the thumbnails.
    void mouseAt(int x, int y);
    // A left press (`down`) or release at (x, y). With dragging allowed, a press strictly inside a
    // meter's fill starts dragging it.
    void mouseButton(int x, int y, bool down);
    void setMeterDrag(bool on);
    // A dragged meter's new value: relationship value `index` (0 daily, 2 lifetime) of the selected
    // Sim toward `neighbor`, -100 to 100.
    struct MeterEdit {
        std::int16_t neighbor = 0;
        std::size_t index = 0;
        int value = 0;
    };
    std::vector<MeterEdit> takeMeterEdits() { return std::exchange(meterEdits_, {}); }
    // Moves the popup's fade on. Call it every frame.
    void tick();

private:
    struct Thumbnail {
        int window = -1;
        int daily = -1, lifetime = -1;          // the meters' fills
        int dailyRow = -1, lifetimeRow = -1;    // the gradient rows they show
        std::optional<Person> shown;  // what it shows, so it is repainted only on a change
        int shownFilter = 0;
        std::int16_t shownSpecies = 0;
    };

    void makeThumbnails(int area, std::size_t count, std::vector<Thumbnail>& out);
    void showThumbnail(Thumbnail& t, const Person& p, std::int16_t species);
    void showMeter(int fill, int value, int& shownRow, const ts2::tga::Pixels& fillPicture);
    void showFrame(int window, const ts2::tga::Pixels& strip, int frame, int frameWidth);
    void layout();
    // Picks the Sim of neighbor id `neighbor`: its thumbnail highlighted and its popup shown. A Sim
    // not listed lets go of the pick and hides the popup.
    void select(std::int16_t neighbor);
    void clearSelection();
    void fillPopup(const Person& p);
    void dragMeter(int x);
    int tileArea() const;
    std::optional<std::array<int, 2>> shownTileArea() const;  // its screen place while it shows

    ts2::ui::Screen* screen_ = nullptr;
    int content_ = -1;
    int filter_ = 5;        // 1 household, 2 family, 3 friends, 4 chemistry, 5 all
    bool expanded_ = false; // two rows
    bool familyTreeClicked_ = false;
    int page_ = 0;
    std::vector<Person> listed_;
    std::int16_t species_ = 0;
    std::vector<Thumbnail> collapsed_, expandedThumbs_;
    ts2::tga::Pixels gradient_, dailyFill_, lifetimeFill_, icons_, enemies_, contacts_;
    ts2::tga::Pixels portraitShape_;  // the shape portraits are cut to
    std::int16_t selected_ = 0;       // the picked Sim's neighbor id, 0 for none
    bool meterDrag_ = false;
    struct Drag {
        int fill = -1;
        int* shownRow = nullptr;
        const ts2::tga::Pixels* fillPicture = nullptr;
        std::int16_t neighbor = 0;
        std::size_t index = 0;
        int value = 0;
    };
    std::optional<Drag> drag_;
    std::vector<MeterEdit> meterEdits_;
    int popup_ = -1;                  // the relationship popup (UI script 0x4906502B)
    int popupLeastHeight_ = 0;        // the script's height, the least it is shown at
    PopupMeasures popupMeasures_;
    PopupFade popupFade_;
};

} // namespace app
