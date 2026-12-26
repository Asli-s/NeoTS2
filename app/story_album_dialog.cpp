#include "story_album_dialog.hpp"

#include "content/ui_data.hpp"
#include "formats/image.hpp"

#include <cmath>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kAlbum = 0x49001030;
constexpr std::uint32_t kTitle = 0x2d0a8e57, kPicture = 0x4d0a8d83, kText = 0xcd0a8ef7, kPageLabel = 0x2d0e41dc, kPrevious = 0x2d0a8f5a,
                        kNext = 0x2d0a8f55, kNoStory = 0x4d7407b2, kEdit = 0x0cb23b3c, kOk = 0xcc800571;
// The title's and the page label's texts, as their captionres name them.
constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A, kTitleText = 0x0084000F, kPageText = 0x0084000E;  // string ids, leakcheck: ok
constexpr std::uint32_t kUiText = 0x7FA7DC7C;  // the table a page's text resource is in, leakcheck: ok
// A page's text is shown whole, as the box's maxtext is -1. This only keeps a broken album small.
constexpr std::size_t kTextCharacters = 1 << 16;
constexpr std::uintmax_t kMaxPictureBytes = 1 << 20;

// The first `marker` in `text` replaced by `value`.
std::string fill(std::string text, std::string_view marker, const std::string& value) {
    if (const std::size_t at = text.find(marker); at != std::string::npos) {
        text.replace(at, marker.size(), value);
    }
    return text;
}

std::optional<ts2::tga::Pixels> readPicture(const std::filesystem::path& path) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(path, error);
    if (error || size == 0 || size > kMaxPictureBytes) {
        return std::nullopt;
    }
    std::ifstream in(path, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return ts2::image::decode(bytes);
}

} // namespace

void StoryAlbumDialog::open(ts2::ui::Screen& screen, int width, int height, const std::string& neighborhood,
                            std::vector<ts2::content::StoryPage> pages) {
    close(screen);
    root_ = screen.load(kScripts, kAlbum, 0, 0);
    if (root_ < 0) {
        return;
    }
    pages_ = std::move(pages);
    page_ = 0;
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.setText(screen.find(root_, kTitle), fill(screen.data().text(kNeighborhoodText, kTitleText), "%s", neighborhood));
    text_.attach(screen, screen.find(root_, kText), kTextCharacters);
    showPage(screen);
    modalBefore_ = screen.modal();
    screen.raise(root_);
    screen.setModal(root_);
}

void StoryAlbumDialog::showPage(ts2::ui::Screen& screen) {
    const std::size_t count = pages_.size();
    screen.setVisible(screen.find(root_, kNoStory), count == 0);
    screen.setVisible(screen.find(root_, kPrevious), page_ > 0);
    screen.setVisible(screen.find(root_, kNext), page_ + 1 < count);
    const std::size_t shown = count == 0 ? 0 : page_ + 1;
    const std::string label = fill(fill(screen.data().text(kNeighborhoodText, kPageText), "%ld", std::to_string(shown)), "%ld", std::to_string(count));
    screen.setText(screen.find(root_, kPageLabel), label);
    const int picture = screen.find(root_, kPicture);
    if (count == 0) {
        screen.setImage(picture, kPictureList, kNoPicture);
        text_.setText(screen, {});
        return;
    }
    const ts2::content::StoryPage& page = pages_[page_];
    text_.setText(screen, page.textResource != 0 ? screen.data().text(kUiText, page.textResource) : page.text);
    const auto pixels = ts2::content::readPhoto(page.picture);
    const auto shape = screen.data().image(kPictureList, kNoPicture);
    if (pixels && shape) {
        screen.setImage(picture, ts2::ui::cutToShape(*pixels, *shape, screen.uiSize()));
    } else {
        screen.setImage(picture, kPictureList, kNoPicture);
    }
}

void StoryAlbumDialog::setPages(ts2::ui::Screen& screen, std::vector<ts2::content::StoryPage> pages) {
    if (root_ < 0) {
        return;
    }
    pages_ = std::move(pages);
    page_ = 0;
    showPage(screen);
}

bool StoryAlbumDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y, std::uint64_t ms) {
    using Type = ts2::platform::Event::Type;
    constexpr float kNotch = 120.0f;
    const bool left = e.button == ts2::platform::MouseButton::Left;
    if (root_ < 0) {
        return false;
    }
    if (e.type == Type::MouseDown && left) {
        return text_.barDown(screen, x, y, ms);
    }
    if (e.type == Type::MouseWheel) {
        return text_.wheel(screen, x, y, static_cast<int>(std::lround(e.wheel * kNotch)));
    }
    const bool held = text_.holdsMouse();
    if (e.type == Type::MouseMotion) {
        text_.mouseMove(screen, x, y);
    } else if (e.type == Type::MouseUp && left) {
        text_.mouseUp(screen, x, y);
    } else {
        return false;
    }
    return held;
}

void StoryAlbumDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (root_ >= 0) {
        text_.tick(screen, ms);
    }
}

bool StoryAlbumDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0 || screen.parent(window) != root_) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk) {
        close(screen);
    } else if (id == kPrevious && page_ > 0) {
        --page_;
        showPage(screen);
    } else if (id == kNext && page_ + 1 < pages_.size()) {
        ++page_;
        showPage(screen);
    }
    return id == kEdit;
}

void StoryAlbumDialog::close(ts2::ui::Screen& screen) {
    if (root_ >= 0) {
        screen.remove(root_);
        screen.setModal(modalBefore_);
        root_ = -1;
        modalBefore_ = -1;
        pages_.clear();
    }
}

} // namespace app
