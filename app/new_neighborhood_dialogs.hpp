#pragma once

#include "description_box.hpp"
#include "dialog_box.hpp"
#include "formats/tga.hpp"
#include "list_box_rows.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ts2::content {
class UiData;
}

namespace app {

// The two windows that make a custom neighborhood: Create Custom Neighborhood lists the SimCity 4
// cities of the user folder's SC4Terrains, and the one its Load button opens over it takes the name,
// the description and the ground.
class NewNeighborhoodDialogs {
public:
    // `type` is the type of the neighborhood to make: 1 a main one, 2 a college, 3 a downtown, 4 a
    // shopping district, 5 to 7 a vacation place in the Far East, the mountains or on an island. Cities
    // are listed by file name. `nameTaken` says whether a neighborhood already has a name. False when
    // the window's script is missing.
    bool open(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height, const std::filesystem::path& cities,
              std::function<bool(const std::string&)> nameTaken, std::uint32_t type = 1);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return list_ >= 0; }

    struct Answer {
        enum class Kind { None, Closed, Make } kind = Kind::None;
        std::filesystem::path city;
        // The city's picture on the chosen ground, or no path when it has none.
        std::filesystem::path picture;
        std::string name, description;
        std::size_t ground = 0;  // an index into ts2::sim::kNewNeighborhoodGrounds
        std::uint32_t type = 1;  // the type asked for
    };
    // The mouse and keys, the mouse at (x, y) in UI pixels. True when an open window took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y, Answer& answer);
    Answer clicked(ts2::ui::Screen& screen, int window);
    // Called each frame, `ms` in milliseconds.
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

private:
    void fillList(ts2::ui::Screen& screen);
    void pick(ts2::ui::Screen& screen, std::size_t row);
    void openNaming(ts2::ui::Screen& screen);
    void closeNaming(ts2::ui::Screen& screen);
    void pickGround(ts2::ui::Screen& screen, std::size_t ground);
    void allowOk(ts2::ui::Screen& screen, bool allow);
    void nameChanged(ts2::ui::Screen& screen);
    bool nameAllowed(ts2::ui::Screen& screen);
    void refuseName(ts2::ui::Screen& screen, const std::string& title, const std::string& message);
    Answer accept(ts2::ui::Screen& screen);
    bool namingEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y, Answer& answer);

    ts2::content::UiData* data_ = nullptr;
    int width_ = 0, height_ = 0;
    std::filesystem::path folder_;
    std::function<bool(const std::string&)> nameTaken_;

    std::uint32_t type_ = 1;
    int list_ = -1, picture_ = -1;
    int rowHeight_ = 0;
    int modalBefore_ = -1;
    std::vector<std::filesystem::path> cities_;
    std::vector<int> rows_, rowMarks_;  // each row's button and its picked background
    std::optional<std::size_t> picked_;
    std::uint64_t pickedAt_ = 0;  // ns, for a double-click
    ListBoxRows cityRows_;

    int naming_ = -1;
    std::size_t ground_ = 0;
    bool okAllowed_ = false;
    DescriptionBox name_, description_;
    std::string nameHint_, descriptionHint_;
    DialogBox message_;
};

} // namespace app
