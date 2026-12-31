#include "loading_screen.hpp"

#include "diag/log.hpp"

#include <algorithm>
#include <cstring>
#include <format>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772;  // the UI images' group, which holds the videos too
constexpr std::uint32_t kVideoType = 0;
constexpr const char* kMainFont = "LoadLotFamilyName";
constexpr const char* kSmallFont = "LoadLotSimName";
// The large line drops to the small font when it is wider than this.
constexpr int kMainWidest = 760;
constexpr int kIconRaise = 10;  // the icon sits this far above the screen's middle
constexpr int kPictureSide = 360, kPictureRaise = 40;
// The texts' margins, also the step the game places the lines by.
constexpr int kTextOverlap = 16;
constexpr std::uint32_t kScreenHeightOfItsDay = 600;
// The sides are the picture shrunk to cells of this many pixels a side, then softened, which the
// GPU's stretching blurs further.
constexpr std::uint32_t kSidesCell = 6;
constexpr int kSidesSoftening = 2;  // passes of a 3 x 3 average
constexpr float kSidesBrightness = 0.35f;
// The game catches up at most this many frames' time after a pause.
constexpr std::uint64_t kMostPendingFrames = 4;

ts2::ui::Window window(const char* iid, int x, int y, int w, int h) {
    ts2::ui::Window out;
    out.attributes = {{"iid", iid}, {"area", std::format("({},{},{},{})", x, y, x + w, y + h)}, {"winflag_visible", "yes"}};
    if (std::string_view(iid) != "IGZWinText") {
        out.attributes.emplace_back("paint", "yes");  // a generic window draws its image only with paint
    }
    return out;
}

int scaled(int n, float scale) {
    return static_cast<int>(static_cast<float>(n) * scale);
}

int addText(ts2::ui::Screen& screen, int parent, const char* font, const std::string& text, float scale) {
    auto w = window("IGZWinText", 0, 0, 1, 1);
    w.attributes.emplace_back("font", screen.fonts().scaledStyle(font, scale));
    w.attributes.emplace_back("caption", text);
    w.attributes.emplace_back("forecolor", "(255,255,255)");
    const int gutter = scaled(kTextOverlap, scale);
    w.attributes.emplace_back("gutters", std::format("({},{})", gutter, gutter));
    const int made = screen.addWindows({w}, 0, 0, parent);
    screen.fitToText(made);
    return made;
}

} // namespace

void LoadingScreen::open(ts2::ui::Screen& screen, int width, int height, const Content& content, std::uint64_t nowNs) {
    close(screen);
    content_ = content;
    file_ = screen.data().bytes(kVideoType, kImages, content.video);
    video_ = ts2::reia::parse(file_);
    picture_ = {};
    frame_ = 0;
    closingFrame_ = content.closingFrame;
    finishing_ = false;
    pendingUs_ = 0;
    lastNs_ = nowNs;
    if (video_.frames.empty() || !ts2::reia::decodeFrame(video_, 0, picture_)) {
        ts2::diag::warning(std::format("loading screen: the video {:08X} is missing or broken", content.video));
        video_ = {};
        picture_ = {};
    }
    layOut(screen, width, height);
    // Nothing under the screen takes the mouse or shows its tip while it is up.
    modalBefore_ = screen.modal();
    screen.setModalQuietly(root_);
}

void LoadingScreen::resize(ts2::ui::Screen& screen, int width, int height) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    layOut(screen, width, height);
    showPicture(screen);
    screen.setModalQuietly(root_);
}

void LoadingScreen::layOut(ts2::ui::Screen& screen, int width, int height) {
    root_ = screen.addWindows({window("IGZWinGen", 0, 0, width, height)}, 0, 0);
    screen.setImage(root_, ts2::tga::Pixels{1, 1, {0x01, 0x23, 0x3E, 0xFF}});
    videoWindow_ = sidesWindow_ = -1;
    int areaTop = 0, areaHeight = height;
    // The game shows the video at its own size, which filled the 800 x 600 screens of its day. The
    // neighborhood videos are 820 x 620, an 800 x 600 picture in a dark edge that such a screen cut
    // off. A taller screen gets everything scaled up until the picture fills its height, a change
    // from the original game.
    float scale = 1;
    const bool decoded = !picture_.rgba.empty();
    const std::uint32_t darkEdge = decoded ? (video_.height - std::min(video_.height, kScreenHeightOfItsDay)) / 2 : 0;
    // A video too narrow to keep a picture inside its dark edge is broken.
    if (decoded && video_.width > 2 * (darkEdge + 1)) {
        const float shown = static_cast<float>(std::min(video_.height, kScreenHeightOfItsDay));
        scale = std::max(1.0f, static_cast<float>(height) / shown);
        const int h = scaled(static_cast<int>(video_.height), scale);
        areaTop = (height - h) / 2;
        areaHeight = h;
        edge_ = darkEdge;
        const int pictureWidth = scaled(static_cast<int>(video_.width - 2 * edge_), scale);
        cutX_ = 0;
        // A wider screen shows the video blurred on either side, a change from the original game.
        if (pictureWidth < width) {
            // The video's dark edge would show as a seam against the sides. One more column goes, as
            // the picture's last column on the right is already dark.
            cutX_ = edge_ + 1;
            // As wide as the screen, or as tall if that is larger, in the picture's shape.
            const float aspect = static_cast<float>(video_.width - 2 * edge_) / shown;
            int sw = width, sh = static_cast<int>(static_cast<float>(width) / aspect);
            if (sh < height) {
                sh = height;
                sw = static_cast<int>(static_cast<float>(height) * aspect);
            }
            sidesWindow_ = screen.addWindows({window("IGZWinGen", (width - sw) / 2, (height - sh) / 2, sw, sh)}, (width - sw) / 2,
                                             (height - sh) / 2, root_);
        }
        const int w = scaled(static_cast<int>(video_.width - 2 * cutX_), scale);
        videoWindow_ = screen.addWindows({window("IGZWinGen", (width - w) / 2, areaTop, w, h)}, (width - w) / 2, areaTop, root_);
        showFrame(screen);
    } else if (decoded) {
        ts2::diag::warning(std::format("loading screen: the video {:08X} is too narrow", content_.video));
        video_ = {};
        picture_ = {};
    }
    scale_ = scale;
    if (content_.icon != 0) {
        if (auto icon = screen.data().image(kImages, content_.icon)) {
            const int w = scaled(static_cast<int>(icon->width), scale), h = scaled(static_cast<int>(icon->height), scale);
            const int x = (width - w) / 2, y = (height - h) / 2 - scaled(kIconRaise, scale);
            const int made = screen.addWindows({window("IGZWinGen", x, y, w, h)}, x, y, root_);
            screen.setImage(made, std::move(*icon));
        }
    }

    int main = addText(screen, root_, kMainFont, content_.main, scale);
    if (screen.width(main) > scaled(kMainWidest, scale)) {
        // The game also cuts a line still wider than the screen less 40 with "...": not done yet.
        screen.remove(main);
        main = addText(screen, root_, kSmallFont, content_.main, scale);
    }
    const int overlap = scaled(kTextOverlap, scale);
    const int mainTop = static_cast<int>(areaTop + 0.75 * areaHeight + overlap);
    screen.move(main, (width - screen.width(main)) / 2, mainTop);
    const int top = addText(screen, root_, kSmallFont, content_.top, scale);
    screen.move(top, (width - screen.width(top)) / 2, mainTop + overlap - screen.height(top));
    screen.raise(root_);
}

void LoadingScreen::setPicture(ts2::ui::Screen& screen, ts2::tga::Pixels picture) {
    if (root_ < 0) {
        return;
    }
    shownPicture_ = std::move(picture);
    showPicture(screen);
}

void LoadingScreen::showPicture(ts2::ui::Screen& screen) {
    if (shownPicture_.rgba.empty()) {
        return;
    }
    const int side = scaled(kPictureSide, scale_);
    const int x = (screen.width(root_) - side) / 2, y = (screen.height(root_) - side) / 2 - scaled(kPictureRaise, scale_);
    screen.setImage(screen.addWindows({window("IGZWinGen", x, y, side, side)}, x, y, root_), shownPicture_);
}

void LoadingScreen::raise(ts2::ui::Screen& screen) const {
    if (root_ >= 0) {
        screen.raise(root_);
    }
}

void LoadingScreen::tick(ts2::ui::Screen& screen, std::uint64_t nowNs) {
    if (root_ < 0 || video_.frames.empty()) {
        return;
    }
    // The time of one frame in microseconds, from the video's rate as the game works it out.
    const std::uint64_t frameUs =
        video_.rateNumerator ? static_cast<std::uint64_t>(video_.rateDenominator) * 1'000'000 / video_.rateNumerator : 0;
    if (frameUs == 0) {
        return;
    }
    pendingUs_ = std::min(pendingUs_ + (nowNs - lastNs_) / 1000, kMostPendingFrames * frameUs);
    lastNs_ = nowNs;
    // While the load goes on, the video stops before its closing part.
    const std::size_t end = finishing_ || closingFrame_ == 0 ? video_.frames.size() : std::min(closingFrame_, video_.frames.size());
    bool changed = false;
    while (pendingUs_ >= frameUs && frame_ + 1 < end) {
        pendingUs_ -= frameUs;
        if (!ts2::reia::decodeFrame(video_, frame_ + 1, picture_)) {
            ts2::diag::warning(std::format("loading screen: frame {} is broken, the video stops there", frame_ + 1));
            video_.frames.clear();
            break;
        }
        ++frame_;
        changed = true;
    }
    if (changed) {
        showFrame(screen);
    }
}

void LoadingScreen::finish(ts2::ui::Screen& screen) {
    finishing_ = true;
    pendingUs_ = 0;  // the closing part starts from its first frame, not with time saved while it waited
    if (root_ < 0 || video_.frames.empty() || frame_ + 1 >= closingFrame_) {
        return;
    }
    // Each frame changes the one before it, so every frame up to the closing part is decoded.
    while (frame_ + 1 < closingFrame_ && frame_ + 1 < video_.frames.size()) {
        if (!ts2::reia::decodeFrame(video_, frame_ + 1, picture_)) {
            ts2::diag::warning(std::format("loading screen: frame {} is broken, the video stops there", frame_ + 1));
            video_.frames.clear();
            return;
        }
        ++frame_;
    }
    showFrame(screen);
}

bool LoadingScreen::ended() const {
    return root_ < 0 || video_.frames.empty() || frame_ + 1 >= video_.frames.size();
}

// Puts the frame in the video's window, without the margin that rounds it to whole blocks or the
// left and right edge cut beside the sides.
void LoadingScreen::showFrame(ts2::ui::Screen& screen) {
    ts2::tga::Pixels shown;
    shown.width = video_.width - 2 * cutX_;
    shown.height = video_.height;
    shown.rgba.resize(static_cast<std::size_t>(shown.width) * shown.height * 4);
    const std::size_t row = static_cast<std::size_t>(shown.width) * 4;
    for (std::uint32_t y = 0; y < shown.height; ++y) {
        std::memcpy(shown.rgba.data() + y * row, picture_.rgba.data() + (static_cast<std::size_t>(y) * picture_.width + cutX_) * 4, row);
    }
    screen.setImage(videoWindow_, std::move(shown), true);
    if (sidesWindow_ >= 0) {
        showSides(screen);
    }
}

// Puts the frame's picture, without its dark edge, shrunk, softened and darkened behind the video.
void LoadingScreen::showSides(ts2::ui::Screen& screen) {
    const std::uint32_t pw = video_.width - 2 * edge_, ph = video_.height - 2 * edge_;
    const std::uint32_t cw = pw / kSidesCell, ch = ph / kSidesCell;
    if (cw == 0 || ch == 0) {
        return;
    }
    std::vector<float> cells(static_cast<std::size_t>(cw) * ch * 3, 0);
    for (std::uint32_t y = 0; y < ch * kSidesCell; ++y) {
        const std::uint8_t* row = picture_.rgba.data() + (static_cast<std::size_t>(y + edge_) * picture_.width + edge_) * 4;
        float* cellRow = cells.data() + static_cast<std::size_t>(y / kSidesCell) * cw * 3;
        for (std::uint32_t x = 0; x < cw * kSidesCell; ++x) {
            float* cell = cellRow + static_cast<std::size_t>(x / kSidesCell) * 3;
            cell[0] += row[x * 4];
            cell[1] += row[x * 4 + 1];
            cell[2] += row[x * 4 + 2];
        }
    }
    std::vector<float> soft(cells.size());
    for (int pass = 0; pass < kSidesSoftening; ++pass) {
        for (std::uint32_t y = 0; y < ch; ++y) {
            for (std::uint32_t x = 0; x < cw; ++x) {
                for (int c = 0; c < 3; ++c) {
                    float sum = 0;
                    int n = 0;
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            const auto sx = static_cast<std::int64_t>(x) + dx, sy = static_cast<std::int64_t>(y) + dy;
                            if (sx >= 0 && sy >= 0 && sx < cw && sy < ch) {
                                sum += cells[(static_cast<std::size_t>(sy) * cw + static_cast<std::size_t>(sx)) * 3 + c];
                                ++n;
                            }
                        }
                    }
                    soft[(static_cast<std::size_t>(y) * cw + x) * 3 + c] = sum / static_cast<float>(n);
                }
            }
        }
        cells.swap(soft);
    }
    ts2::tga::Pixels sides;
    sides.width = cw;
    sides.height = ch;
    sides.rgba.resize(static_cast<std::size_t>(cw) * ch * 4);
    const float toByte = kSidesBrightness / static_cast<float>(kSidesCell * kSidesCell);
    for (std::size_t i = 0; i < static_cast<std::size_t>(cw) * ch; ++i) {
        for (int c = 0; c < 3; ++c) {
            sides.rgba[i * 4 + c] = static_cast<std::uint8_t>(std::min(255.0f, cells[i * 3 + c] * toByte));
        }
        sides.rgba[i * 4 + 3] = 255;
    }
    screen.setImage(sidesWindow_, std::move(sides));
}

void LoadingScreen::close(ts2::ui::Screen& screen) {
    if (root_ >= 0) {
        screen.remove(root_);
        screen.setModal(modalBefore_);
    }
    root_ = -1;
    modalBefore_ = -1;
    videoWindow_ = -1;
    sidesWindow_ = -1;
    video_ = {};
    file_.clear();
    picture_ = {};
    shownPicture_ = {};
}

} // namespace app
