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

// The sub-neighborhood choosers over a neighborhood or a lot, for colleges, downtowns, shopping
// districts and vacation destinations. A chooser's plus tile opens its create dialog, which lists
// the templates the neighborhood has none of yet.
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

    // Shows the chooser of neighborhood type `type` (2 colleges, 3 downtowns, 4 shopping districts,
    // 5 vacation destinations) centred on a `width` x `height` screen, with the plus tile last.
    // Without `quit`, as over a lot, neither Quit nor a preview's Delete can be used.
    // False when the type has no chooser or its script is missing.
    bool openChooser(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height, const std::string& hoodName,
                     std::vector<College> colleges, bool quit, std::uint32_t type);
    // Shows the open chooser's create dialog over it. `addAll` adds the row that makes every
    // template at once.
    bool openCreate(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height, std::vector<Template> templates, bool addAll,
                    const std::string& hoodName);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return chooser_ >= 0; }
    std::uint32_t type() const { return type_; }
    std::size_t placeCount() const { return colleges_.size(); }
    // Shows the chooser's plumbob frame whose time has come.
    void tick(ts2::ui::Screen& screen);

    // What a click asks for.
    struct Answer {
        enum class Kind { None, Closed, Quit, Create, Make, Play, Delete, Custom } kind = Kind::None;
        std::vector<std::string> templates;  // for Make, the templates to make colleges of
        std::filesystem::path college;       // for Play and Delete, the package of the college
        std::string collegeName;             // and its name
        std::uint32_t customType = 0;        // for Custom, the type to make from a city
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
    void unpick(ts2::ui::Screen& screen);

    ts2::content::UiData* data_ = nullptr;
    std::uint32_t type_ = 0;
    int chooser_ = -1, create_ = -1;
    bool overLot_ = false;
    int toggle_ = -1;
    std::string intro_;  // the create dialog's own text, shown while no template is picked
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
