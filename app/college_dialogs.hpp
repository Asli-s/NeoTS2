#pragma once

#include "description_box.hpp"
#include "formats/tga.hpp"
#include "list_box_rows.hpp"
#include "ui/animated_bitmap.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ts2::content {
class UiData;
}

namespace app {

// The University pack's college dialogs over a neighborhood or a lot. The top bar's University button opens
// the college chooser ("Choose a %s College to Play"), whose plus tile opens Create a College: the
// University templates the neighborhood has no college of, each with its picture and description.
class CollegeDialogs {
public:
    // A template Create a College lists.
    struct Template {
        std::string id, name, description;
        std::optional<ts2::tga::Pixels> picture;
    };

    // A college the neighborhood has: its name, description and picture.
    struct College {
        std::string name, description;
        std::optional<ts2::tga::Pixels> picture;
        std::filesystem::path package;  // its <hood>_University package
    };

    // Shows the chooser in the middle of a `width` x `height` screen, over everything, with a tile
    // per college and the plus tile last. A college's tile opens its preview. False when the
    // chooser's script is missing. `quit` is whether its Quit button can be pressed.
    bool openChooser(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height, const std::string& hoodName,
                     std::vector<College> colleges, bool quit);
    // Shows Create a College over the chooser. `addAll` adds the row that makes every template at
    // once, as the game does when Bon Voyage is installed.
    bool openCreate(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height, std::vector<Template> templates, bool addAll);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return chooser_ >= 0; }
    // Shows the chooser's plumbob frame whose time has come.
    void tick(ts2::ui::Screen& screen);

    // What a click asks for.
    struct Answer {
        enum class Kind { None, Closed, Quit, Create, Make, Play } kind = Kind::None;
        std::vector<std::string> templates;  // for Make, the templates to make colleges of
        std::filesystem::path college;       // for Play, the package of the college to open
        std::string collegeName;             // and its name
    };
    Answer clicked(ts2::ui::Screen& screen, int window);
    // The open college preview's description box, for its scroll bar and the wheel, or none.
    DescriptionBox* previewDescription() { return preview_ >= 0 ? &description_ : nullptr; }
    // The preview's Play or Close, as Enter and Escape press them.
    Answer previewKey(ts2::ui::Screen& screen, bool play);
    // The mouse and the wheel on Create a College's list (see ListBoxRows), while it shows.
    ListBoxRows* list() { return create_ >= 0 ? &list_ : nullptr; }

private:
    void closeCreate(ts2::ui::Screen& screen);
    void showPage(ts2::ui::Screen& screen);
    void openPreview(ts2::ui::Screen& screen, std::size_t college);
    void closePreview(ts2::ui::Screen& screen);
    void pick(ts2::ui::Screen& screen, std::size_t row);

    ts2::content::UiData* data_ = nullptr;
    int chooser_ = -1, create_ = -1;
    int plumbob_ = -1;
    std::optional<ts2::ui::AnimatedBitmap> plumbobFrames_;
    std::uint64_t plumbobStart_ = 0;  // ms
    int modalBefore_ = -1;
    int preview_ = -1;
    std::size_t previewed_ = 0;  // the college the preview shows
    std::vector<int> tiles_;
    std::vector<College> colleges_;
    std::size_t page_ = 0;
    DescriptionBox description_;  // the preview's description
    std::vector<Template> templates_;
    bool addAll_ = false;
    std::vector<int> rows_, rowMarks_;  // each row's button and its picked background
    std::optional<std::size_t> picked_;
    ListBoxRows list_;
};

} // namespace app
