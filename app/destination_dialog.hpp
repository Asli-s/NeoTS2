#pragma once

#include "list_box_rows.hpp"
#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The game's "Where would you like to go?" (Dialog type 0x1E, UI script 0xCAFE0090), shown as a
// taxi or car arrives for a trip. The picture and text are the picked lot's, or the picked
// neighborhood's while no lot is picked. A booked vacation's lodging (type 0x47) and lots to buy or
// sell (types 0x25 to 0x27 and 0x43) are picked the same way, in script 0xABBA4500.
class DestinationDialog {
public:
    struct Place {
        std::string name, description;
        ts2::tga::Pixels picture;
    };
    struct Lot : Place {
        std::int32_t id = 0;
        std::uint32_t width = 0, depth = 0;  // tiles
        bool busy = false;                   // another household is there now
        bool owned = false;
    };
    struct Hood : Place {
        std::int32_t id = 0;
        bool vacation = false;
    };
    struct Answer {
        enum class Kind { Cancel, Go, NoLots, PickLot, LotBusy, LotOwned };
        Kind kind = Kind::Cancel;
        std::int32_t neighborhood = 0, lot = 0;
    };
    // Buy is for a lot on sale, where owned ones are grey, Own for one the Sim owns and Transfer for
    // one to give away.
    enum class Purpose { Trip, Grave, Anywhere, Lodging, Buy, Own, Transfer };
    struct Texts {
        std::string message;  // the line over the lists of a trip
        std::string later;    // the first row of a lodging's lots, which leaves it open
        std::string lotSize;  // "Lot Size: (%d x %d)"
    };
    // What a lot costs, as shown.
    using PriceOf = std::function<std::string(std::int32_t lot)>;
    // The lots of the neighborhood at an index of `hoods`, asked for once it is picked.
    using LotsOf = std::function<std::vector<Lot>(std::size_t)>;

    // Shows the dialog over everything, in the middle of a `width` x `height` screen, with the first
    // neighborhood picked. A grave's title asks where to move it (Dialog type 0x1D). False when the
    // script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, std::vector<Hood> hoods, LotsOf lotsOf, PriceOf priceOf, Purpose purpose,
              Texts texts);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button or a click on a row. Gives an answer for OK and Cancel. All but Cancel and Go
    // say why OK does nothing, and the dialog stays open.
    std::optional<Answer> clicked(ts2::ui::Screen& screen, int window);
    // Whether the picked neighborhood is a vacation place.
    bool onVacation() const { return hood_ && hoods_[*hood_].vacation; }
    // The mouse and the wheel on the two lists' scroll bars and rows (see ListBoxRows).
    std::array<ListBoxRows*, 2> lists() { return {&list_, &hoodList_}; }

private:
    void pickHood(ts2::ui::Screen& screen, std::size_t index);
    void showPicked(ts2::ui::Screen& screen);
    Answer accept() const;
    bool namesPrice() const { return purpose_ == Purpose::Buy || purpose_ == Purpose::Own || purpose_ == Purpose::Transfer; }

    int root_ = -1;
    int modalBefore_ = -1;
    Purpose purpose_ = Purpose::Trip;
    Texts texts_;
    int laterRow_ = -1;  // a lodging's first row
    bool later_ = false;  // and whether it is picked
    std::string lotHeader_;  // "Lots in %s"
    std::string priceLine_;  // "Lot Price: %s"
    LotsOf lotsOf_;
    PriceOf priceOf_;
    std::vector<Hood> hoods_;  // in the order shown
    std::vector<int> hoodRows_;
    std::vector<Lot> lots_;
    std::vector<int> rows_;
    ListBoxRows list_, hoodList_;
    std::optional<std::size_t> hood_, picked_;
};

} // namespace app
