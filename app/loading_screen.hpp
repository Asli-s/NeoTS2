#pragma once

#include "formats/reia.hpp"
#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace app {

// `type` and `pack` are the Neighborhood ID's. A suburb has its own icon only from Open for Business.
constexpr std::uint32_t neighborhoodIcon(std::int32_t type, std::int32_t pack, bool making) {
    constexpr std::int32_t kUniversity = 2, kDowntown = 3, kSuburb = 4, kFirstVacation = 5, kLastVacation = 7, kOpenForBusiness = 3;
    if (type == kUniversity) {
        return 0x8DA3ADF6;
    }
    if (type == kDowntown) {
        return making ? 0x8DA3ADF7 : 0x8DA3ADF8;
    }
    if (type == kSuburb && pack == kOpenForBusiness) {
        return making ? 0x8DA3ADFA : 0x8DA3ADF9;
    }
    if (type >= kFirstVacation && type <= kLastVacation) {
        return making ? 0xACDC0022 : 0xACDC0021;
    }
    return 0x8DA3ADF3;
}

// The game's loading screen: a Reia video from the UI images' group, centred on a dark blue screen,
// an icon tile over its middle, and a small line of text over a larger one. The game builds it in
// code, not from a UI script. A screen taller than 600 pixels gets all of it scaled up until the
// video's picture fills its height, and a screen wider than the picture shows the video blurred and
// darkened on either side. The video plays once at its own speed and keeps its last frame.
// The game makes its loader wait for the video's frames, so the video always plays to the end.
// NeoTS2 leaves that wait out so a load is never slowed down. Instead the video waits before its
// closing part until the load ends, and a load that ends first skips ahead to it.
class LoadingScreen {
public:
    struct Content {
        std::uint32_t video = 0;  // instance of the Reia video (type 0, UI images' group)
        std::uint32_t icon = 0;   // instance of the icon image, 0 for none
        std::string top;          // the small line above, such as "Loading"
        std::string main;         // the large line, such as the neighborhood's name
        // The first frame of the video's closing part, such as a sweep that clears the board.
        std::size_t closingFrame = 0;
    };

    // Covers the `width` x `height` screen. `nowNs` starts the video's clock.
    void open(ts2::ui::Screen& screen, int width, int height, const Content& content, std::uint64_t nowNs);
    void setPicture(ts2::ui::Screen& screen, ts2::tga::Pixels picture);
    void resize(ts2::ui::Screen& screen, int width, int height);
    void raise(ts2::ui::Screen& screen) const;
    // Shows the frames whose time has come.
    void tick(ts2::ui::Screen& screen, std::uint64_t nowNs);
    // For a load that has ended: shows the frame before the closing part at once, if the video hasn't
    // reached it yet. tick plays the rest.
    void finish(ts2::ui::Screen& screen);
    // The last frame is shown, or there is no video.
    bool ended() const;
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

private:
    void layOut(ts2::ui::Screen& screen, int width, int height);
    void showPicture(ts2::ui::Screen& screen);
    void showFrame(ts2::ui::Screen& screen);
    void showSides(ts2::ui::Screen& screen);

    Content content_;
    ts2::tga::Pixels shownPicture_;
    int root_ = -1;
    int modalBefore_ = -1;  // the window that took the mouse before the screen opened
    int videoWindow_ = -1;
    float scale_ = 1;
    int sidesWindow_ = -1;  // the blurred video behind, or -1
    std::uint32_t edge_ = 0;  // the dark edge around the video's picture, in pixels
    std::uint32_t cutX_ = 0;  // the edge left out of the video's left and right, beside the sides
    std::vector<std::uint8_t> file_;  // the video's bytes, which video_ points into
    ts2::reia::Video video_;
    ts2::tga::Pixels picture_;  // the decoded frames so far, rounded up to whole 32 x 32 blocks
    std::size_t frame_ = 0;     // the last decoded frame
    std::size_t closingFrame_ = 0;
    bool finishing_ = false;  // the load has ended, so the closing part may play
    std::uint64_t lastNs_ = 0;
    std::uint64_t pendingUs_ = 0;  // time not yet spent on frames
};

} // namespace app
