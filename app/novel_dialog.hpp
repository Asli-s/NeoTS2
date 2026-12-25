#pragma once

#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace app {

// "Novel Writing": five plot pictures picked in order, and a cover. The arrows page through both.
class NovelDialog {
public:
    // The object whose picture set the window shows. Plot pictures are numbered from 1, covers from 0x100.
    static constexpr std::uint32_t kPictures = 0xB462E927;
    static constexpr std::uint32_t kPlotPictures = 44, kFirstCover = 0x100, kCovers = 7;
    static constexpr std::size_t kPlotLength = 5;

    struct Answer {
        std::vector<std::int16_t> plot;  // picture numbers
        std::int16_t cover = 0;          // from 0
    };
    // One of the pictures at a size, null when there is none.
    using PictureOf = std::function<const ts2::tga::Pixels*(std::uint32_t picture, std::uint32_t width, std::uint32_t height)>;

    // Shows it in the middle of a `width` x `height` screen. False when the UI script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, PictureOf pictureOf);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // True when the click closes the window, with `answer` set on Accept.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<Answer>& answer);

private:
    int addCell(ts2::ui::Screen& screen, std::uint32_t script, int area, int x, int y);
    void showPicture(ts2::ui::Screen& screen, int cell, std::uint32_t picture);
    void show(ts2::ui::Screen& screen);

    static constexpr std::uint32_t kPlotPage = 15, kCoverPage = 3;
    int root_ = -1, modalBefore_ = -1, previousPlot_ = -1, nextPlot_ = -1, previousCover_ = -1, nextCover_ = -1;
    PictureOf pictureOf_;
    std::array<int, kPlotPage> plotCells_{};
    std::array<int, kCoverPage> coverCells_{};
    std::array<int, kPlotLength> pickedCells_{};
    std::vector<std::uint32_t> picked_;
    std::optional<std::uint32_t> cover_;
    std::uint32_t plotPage_ = 0, coverPage_ = 0;
};

} // namespace app
