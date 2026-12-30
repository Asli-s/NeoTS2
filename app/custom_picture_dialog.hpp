#pragma once

#include "game_scroll_bar.hpp"

#include "content/custom_picture.hpp"
#include "formats/tga.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace app {

// UI scripts 0xFEED1000 "Choose an Image to Paint" and 0x0BB4001B "to Draw", whose picture becomes a pencil
// sketch.
class CustomPictureDialog {
public:
    enum class Click : std::uint8_t { None, Accept, Cancel, Info };
    bool open(ts2::ui::Screen& screen, int width, int height, const std::filesystem::path& folder, bool draft);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // Reads one of the page's pictures each call.
    void update(ts2::ui::Screen& screen);
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    Click clicked(ts2::ui::Screen& screen, int window);
    const ts2::tga::Pixels& canvas() const { return canvas_; }

private:
    struct Cell {
        int window = -1;
        bool shown = false;
    };
    void readFolder(ts2::ui::Screen& screen);
    void toPage(ts2::ui::Screen& screen, std::size_t page);
    void showPage(ts2::ui::Screen& screen);
    void showCanvas(ts2::ui::Screen& screen);
    std::size_t perPage() const { return rows_ * columns_; }

    int root_ = -1, modalBefore_ = -1, list_ = -1;
    bool draft_ = false;
    std::filesystem::path folder_;
    std::string noneText_;
    std::vector<std::filesystem::path> files_;
    std::vector<Cell> cells_;
    std::size_t page_ = 0, rows_ = 1, columns_ = 1;
    int marginX_ = 0, marginY_ = 0;
    GameScrollBar bar_;
    ts2::content::PictureLimits limits_;
    std::uint32_t canvasWidth_ = 0, canvasHeight_ = 0, background_ = 0;
    std::optional<std::size_t> chosen_;
    ts2::content::PictureFile picture_;
    ts2::content::PictureFormat format_ = ts2::content::PictureFormat::Fill;
    ts2::tga::Pixels canvas_;
};

} // namespace app
