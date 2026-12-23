#pragma once

#include "list_box_rows.hpp"
#include "sim_picker_dialog.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace app {

// "Trip Planning" (Dialog type 0x45, UI script 0xACDC6100), from the phone's Book Vacation: the
// friends to invite, the day to leave, how long to stay and the airfare. The newlyweds' box (type
// 0x4C, script 0xACDC6400) asks only how long the honeymoon is.
class TripPlannerDialog {
public:
    struct Texts {
        std::string now;                  // the first row of the days
        std::array<std::string, 7> days;  // from Monday
        std::vector<int> lengths;         // the days a stay can last
        std::string length;               // "%u days, %u nights"
        int firstFare = 0, lastFare = 0;
        std::string airfare;              // "%s Total Airfare"
    };
    struct Plan {
        std::vector<std::int16_t> guests;
        std::int16_t startDay = 0, days = 0;  // the weekday, 0 Monday
        int airfare = 0;
    };

    // Shows the window in the middle of a `width` x `height` screen. `today` is the weekday. False
    // when the script is missing.
    bool openTrip(ts2::ui::Screen& screen, int width, int height, Texts texts, int today, std::vector<SimPickerDialog::Entry> friends);
    bool openHoneymoon(ts2::ui::Screen& screen, int width, int height, Texts texts);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root() >= 0; }
    void updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::int16_t)>& pictureOf) {
        guests_.updatePictures(screen, pictureOf);
    }
    // A released button or a click on a row. True when the dialog is answered: then `answer` is the
    // plan, or nothing for Cancel.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<Plan>& answer);
    std::vector<ListBoxRows*> lists();

private:
    struct Choice {
        ListBoxRows list;
        std::vector<int> rows;
        std::size_t picked = 0;
    };

    int root() const { return guests_.isOpen() ? guests_.root() : root_; }
    void fill(ts2::ui::Screen& screen, Choice& choice, std::uint32_t list, std::uint32_t firstRow, const std::vector<std::string>& names);
    void fillLengths(ts2::ui::Screen& screen);
    bool pick(ts2::ui::Screen& screen, Choice& choice, int window);
    void showAirfare(ts2::ui::Screen& screen);
    int airfare() const;

    SimPickerDialog guests_;
    int root_ = -1;  // the newlyweds' box, -1 for a trip's
    int modalBefore_ = -1;
    Texts texts_;
    std::vector<std::int16_t> weekdays_;  // of each day row
    Choice when_, length_;
};

} // namespace app
