#include "college_dialogs.hpp"

#include "content/ui_data.hpp"
#include "dialog_fills.hpp"
#include "platform/platform.hpp"

#include <array>
#include <format>
#include <random>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A;

// Each pack's dialogs from the main menu constants table: Script_<type>_<product>, ThumbImage and
// TipText of the plus tile, and Create NBH's Script.
struct PackDialogs {
    std::uint32_t type, chooser, plusPicture, plusTip, create;
};
constexpr PackDialogs kPackDialogs[] = {
    {2, 0x49000015, 0xCCC29096, 0x00C8000B, 0x49000013},  // University (the tip is a string id), leakcheck: ok
    {3, 0xCAFE5030, 0xCCA00055, 0x00CD0006, 0xCAFE5010},  // Nightlife (the tip is a string id), leakcheck: ok
    {4, 0xABBA5030, 0xABBA1026, 0x00860032, 0xABBA5010},  // Open for Business (the tip is a string id), leakcheck: ok
    {5, 0xACDC0000, 0xACDC0013, 0x00CD001C, 0xACDC0001},  // Bon Voyage (the tip is a string id), leakcheck: ok
};
constexpr std::uint32_t kTile = 0x49001018;
constexpr std::uint32_t kChooserTitle = 0x0000100b, kThumbs = 0x00001006, kPrevious = 0x00001004, kNext = 0x00001005, kClose = 0x000000a3,
                        kQuit = 0x000000a4, kPlumbob = 0x00000abc,
                        kAnimationConstants = 0x8d9df6d4;
constexpr std::uint32_t kTilePicture = 0x000000a1, kTileButton = 0x000000a2, kTileName = 0x000000a5,
                        kTileNameBox = 0x000000b3;
constexpr std::uint32_t kShade = 0x0000100a;  // darkens the chooser under a preview
// The main menu's neighborhood preview and its windows.
constexpr std::uint32_t kPreview = 0x49001021;
constexpr std::uint32_t kPreviewPicture = 0x00002001, kPreviewDescription = 0x00002002, kPreviewName = 0x00002003, kPreviewPlay = 0x000000b2, kPreviewClose = 0x000000b3,
                        kPreviewDelete = 0x000000b1, kPreviewCollege = 0x00002007, kPreviewDowntown = 0x00002008, kPreviewShopping = 0x00002009,
                        kPreviewVacation = 0x00002010;
constexpr std::size_t kDescriptionCharacters = 1000;  // the description box's maxtext
// Like the main menu, three tiles to a page, 4 apart, the row centered in the strip.
constexpr std::size_t kPerPage = 3;
constexpr int kTileGap = 4;
// The Sim pictures in the upper left and lower right, each one of those its constants list.
constexpr std::uint32_t kConstants = 0x4dc1dce2, kUpperLeftSim = 0x000000e1, kLowerRightSim = 0x000000e3;

// The create dialogs.
constexpr std::uint32_t kList = 0x00004000, kPicture = 0x000000c4, kDescription = 0xae9f3bce, kAllUsed = 0x8eb0383a,
                        kAllUsedPicture = 0x8eb0383b, kPlay = 0x000000c2, kCreateClose = 0x000000c3,
                        kCreateCustom = 0x0ea85d7d;
// The vacation dialog's three Create Custom buttons, for types 5, 6 and 7.
constexpr std::uint32_t kFirstCustomPlace = 0xacdc1000, kLastCustomPlace = 0xacdc1002, kFirstVacationType = 5;
// A dialog with the Downtown toggle keeps its template list hidden. The toggle picks the first
// template while pressed and none when not.
constexpr std::uint32_t kTemplateToggle = 0x2fb4389c, kNoPickPicture = 0x000000c5;
// The row that makes every template: "Add All" when all three are listed, else "Add Remaining",
// and the texts it shows, which the game shares with its vacation dialog.
constexpr std::uint32_t kAddAll = 0x00DD000F, kAddRemaining = 0x00DD0010, kAddAllText = 0x00DD0014, kAddRemainingText = 0x00DD0015;  // string ids, leakcheck: ok
constexpr std::size_t kAllTemplates = 3;
// The list's rows and scroll bar, from the script's constants table. Where the game puts the text
// in a row is not known yet (UI-57).
constexpr int kRowHeight = 24, kRowTextX = 4;
constexpr ListBoxRows::BarImages kBar{kImages, 0xCCC30020, 0xCCC30015};
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1};
constexpr std::array<std::uint8_t, 4> kListColor{109, 165, 182, 255}, kPickedRowFill{80, 123, 143, 255};

ts2::tga::Pixels colorPixel(const std::array<std::uint8_t, 4>& c) {
    return {1, 1, {c[0], c[1], c[2], c[3]}};
}

const PackDialogs* packDialogs(std::uint32_t type) {
    for (const PackDialogs& p : kPackDialogs) {
        if (p.type == type) {
            return &p;
        }
    }
    return nullptr;
}

// The vacation dialog has two windows with the all-used message's id, and the game uses the later one.
int lastChild(const ts2::ui::Screen& screen, int root, std::uint32_t id) {
    int found = -1;
    for (const int child : screen.children(root)) {
        if (screen.id(child) == id) {
            found = child;
        }
    }
    return found;
}

std::string named(std::string text, const std::string& name) {
    if (const auto at = text.find("%s"); at != std::string::npos) {
        text.replace(at, 2, name);
    }
    return text;
}

// Picks each Sim picture from the ids its constants table lists after "kUpperLeft=" and "kLowerRight=". Which
// one the game picks is not known yet.
void pickSims(ts2::ui::Screen& screen, ts2::content::UiData& data, int root) {
    std::mt19937 random(std::random_device{}());
    for (const auto& line : screen.childTexts(screen.find(root, kConstants))) {
        const auto eq = line.find('=');
        const std::string name = eq == std::string::npos ? std::string{} : line.substr(0, eq);
        const std::uint32_t target = name == "kUpperLeft" ? kUpperLeftSim : name == "kLowerRight" ? kLowerRightSim : 0;
        std::vector<std::uint32_t> pictures;
        for (std::size_t at = eq + 1; target != 0 && at < line.size();) {
            const auto end = line.find(';', at);
            const std::string id = line.substr(at, end == std::string::npos ? std::string::npos : end - at);
            if (!id.empty()) {
                pictures.push_back(static_cast<std::uint32_t>(std::strtoul(id.c_str(), nullptr, 16)));
            }
            at = end == std::string::npos ? line.size() : end + 1;
        }
        if (!pictures.empty()) {
            if (auto picture = data.image(kImages, pictures[random() % pictures.size()])) {
                screen.setImage(screen.find(root, target), std::move(*picture));
            }
        }
    }
}

} // namespace

bool CollegeDialogs::openChooser(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height, const std::string& hoodName,
                                 std::vector<College> colleges, bool quit, std::uint32_t type) {
    close(screen);
    const PackDialogs* pack = packDialogs(type);
    chooser_ = pack != nullptr ? screen.load(kScripts, pack->chooser, 0, 0) : -1;
    if (chooser_ < 0) {
        return false;
    }
    data_ = &data;
    type_ = type;
    overLot_ = !quit;
    modalBefore_ = screen.modal();
    screen.move(chooser_, (width - screen.width(chooser_)) / 2, (height - screen.height(chooser_)) / 2);
    const int title = screen.find(chooser_, kChooserTitle);
    screen.setText(title, named(screen.text(title), hoodName));
    screen.setEnabled(screen.find(chooser_, kQuit), quit);
    // The chooser is the main menu laid out for the pack, and its plumbob spins as the main menu's
    // does: the frames its table of constants lists, over and over, by the clock.
    plumbob_ = screen.find(chooser_, kPlumbob);
    plumbobFrames_.reset();
    if (plumbob_ >= 0) {
        ts2::ui::AnimatedBitmap frames(screen.childTexts(screen.find(plumbob_, kAnimationConstants)), screen.imageSize(plumbob_)[0], screen.width(plumbob_));
        if (frames.play(0)) {
            plumbobFrames_ = std::move(frames);
            plumbobStart_ = ts2::platform::ticksNs() / 1'000'000;
        }
    }
    tick(screen);
    pickSims(screen, data, chooser_);
    // Three tiles to a page: the neighborhood's colleges, then the plus tile.
    colleges_ = std::move(colleges);
    const int thumbs = screen.find(chooser_, kThumbs);
    for (std::size_t i = 0; i < kPerPage; ++i) {
        tiles_.push_back(screen.load(kScripts, kTile, 0, 0, thumbs));
    }
    if (tiles_[0] >= 0) {
        const int tileWidth = screen.width(tiles_[0]), tileHeight = screen.height(tiles_[0]);
        const int perPage = static_cast<int>(kPerPage);
        const int left = (screen.width(thumbs) - (perPage * tileWidth + (perPage - 1) * kTileGap)) / 2;
        for (int i = 0; i < perPage; ++i) {
            screen.move(tiles_[static_cast<std::size_t>(i)], left + i * (tileWidth + kTileGap), (screen.height(thumbs) - tileHeight) / 2);
        }
    }
    page_ = 0;
    showPage(screen);
    screen.raise(chooser_);
    screen.setModal(chooser_);
    return true;
}

void CollegeDialogs::tick(ts2::ui::Screen& screen) {
    if (chooser_ < 0 || plumbob_ < 0) {
        return;
    }
    int frame = 0;
    if (plumbobFrames_) {
        const auto ms = ts2::platform::ticksNs() / 1'000'000 - plumbobStart_;
        frame = plumbobFrames_->at(static_cast<std::uint32_t>(std::min<std::uint64_t>(ms, UINT32_MAX))).frame;
    }
    // Each frame is drawn as it is, from the picture's top.
    const int w = screen.width(plumbob_);
    screen.setImagePart(plumbob_, {w * frame, 0, w * (frame + 1), std::min(screen.height(plumbob_), screen.imageSize(plumbob_)[1])});
}

void CollegeDialogs::showPage(ts2::ui::Screen& screen) {
    const std::size_t items = colleges_.size() + 1;
    for (std::size_t i = 0; i < tiles_.size(); ++i) {
        const int tile = tiles_[i];
        const std::size_t n = page_ * kPerPage + i;
        screen.setVisible(tile, n < items);
        if (tile < 0 || n >= items) {
            continue;
        }
        const int picture = screen.find(tile, kTilePicture), name = screen.find(tile, kTileName), button = screen.find(tile, kTileButton);
        // The plus tile shows no name box.
        screen.setVisible(name, n < colleges_.size());
        screen.setVisible(screen.find(tile, kTileNameBox), n < colleges_.size());
        if (n < colleges_.size()) {
            screen.setText(name, colleges_[n].name);
            screen.setTip(button, {});
            if (colleges_[n].picture) {
                screen.setImage(picture, *colleges_[n].picture);
            }
        } else {
            screen.setText(name, {});
            if (const PackDialogs* pack = packDialogs(type_)) {
                screen.setImage(picture, kImages, pack->plusPicture);
                if (data_ != nullptr) {
                    screen.setTip(button, data_->text(kNeighborhoodText, pack->plusTip));
                }
            }
        }
    }
    const std::size_t pages = (items + kPerPage - 1) / kPerPage;
    screen.setVisible(screen.find(chooser_, kPrevious), page_ > 0);
    screen.setVisible(screen.find(chooser_, kNext), page_ + 1 < pages);
}

// A college's preview is the main menu's neighborhood preview, laid over the chooser, which the
// chooser's shade darkens. It shows no sub-neighborhood buttons, and no Delete button over a lot or for
// the only college.
void CollegeDialogs::openPreview(ts2::ui::Screen& screen, std::size_t college) {
    preview_ = screen.load(kScripts, kPreview, 0, 0);
    if (preview_ < 0) {
        return;
    }
    screen.move(preview_, screen.x(chooser_), screen.y(chooser_));
    constexpr std::uint32_t kCollegeType = 2;
    const bool deletes = !overLot_ && (type_ != kCollegeType || colleges_.size() > 1);
    for (const int c : screen.children(preview_)) {
        const std::uint32_t id = screen.id(c);
        if ((id == kPreviewDelete && !deletes) || id == kPreviewCollege || id == kPreviewDowntown || id == kPreviewShopping || id == kPreviewVacation) {
            screen.setVisible(c, false);
        }
    }
    previewed_ = college;
    const College& c = colleges_[college];
    screen.setText(screen.find(preview_, kPreviewName), c.name);
    description_.attach(screen, screen.find(preview_, kPreviewDescription), kDescriptionCharacters);
    description_.setText(screen, c.description);
    if (c.picture) {
        screen.setImage(screen.find(preview_, kPreviewPicture), *c.picture);
    }
    screen.setVisible(screen.find(chooser_, kShade), true);
    screen.raise(preview_);
    screen.setModal(preview_);
}

CollegeDialogs::Answer CollegeDialogs::previewKey(ts2::ui::Screen& screen, bool play) {
    if (preview_ < 0) {
        return {};
    }
    return clicked(screen, screen.find(preview_, play ? kPreviewPlay : kPreviewClose));
}

void CollegeDialogs::closePreview(ts2::ui::Screen& screen) {
    if (preview_ < 0) {
        return;
    }
    screen.remove(preview_);
    preview_ = -1;
    screen.setVisible(screen.find(chooser_, kShade), false);
    screen.setModal(chooser_);
}

bool CollegeDialogs::openCreate(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height, std::vector<Template> templates, bool addAll,
                                const std::string& hoodName) {
    closeCreate(screen);
    const PackDialogs* pack = packDialogs(type_);
    create_ = pack != nullptr ? screen.load(kScripts, pack->create, 0, 0) : -1;
    if (create_ < 0) {
        return false;
    }
    data_ = &data;
    paintFills(screen, create_, kScripts, pack->create);
    toggle_ = screen.find(create_, kTemplateToggle);
    // Only the downtown and shopping district dialogs name the neighborhood.
    const int description = screen.find(create_, kDescription);
    intro_ = type_ == 3 || type_ == 4 ? named(screen.text(description), hoodName) : screen.text(description);
    screen.setText(description, intro_);
    templates_ = std::move(templates);
    addAll_ = addAll && !templates_.empty();
    const int list = screen.find(create_, kList);
    list_.attach(screen, list, kRowHeight, kBar);
    const int rowWidth = list_.width();
    // The list box paints its background in its normal colour.
    const ts2::ui::Window background{{{"iid", "IGZWinBMP"}, {"winflag_visible", "yes"}, {"area", std::format("(0,0,{},{})", rowWidth, screen.height(list))}}, {}};
    const int fill = screen.addWindows({background}, 0, 0, list);
    screen.setImage(fill, colorPixel(kListColor));
    screen.setPassive(fill);
    std::vector<std::string> names;
    for (const auto& t : templates_) {
        names.push_back(t.name);
    }
    if (addAll_) {
        names.push_back(data.text(kNeighborhoodText, templates_.size() == kAllTemplates ? kAddAll : kAddRemaining));
    }
    std::vector<int> containers;
    for (std::size_t i = 0; i < names.size(); ++i) {
        const std::string area = std::format("(0,0,{},{})", rowWidth, kRowHeight);
        const ts2::ui::Window row{
            {{"iid", "IGZWinGen"}, {"winflag_visible", "yes"}, {"area", area}},
            {{{{"iid", "IGZWinBMP"}, {"winflag_visible", "no"}, {"area", area}}, {}},
             {{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"area", area}, {"showcaption", "yes"}, {"font", "0x6c17c8fd"},
               {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(204,214,255)"}, {"gutters", std::format("({},0,0,0)", kRowTextX)}, {"align", "left"}},
              {}}}};
        const int made = screen.addWindows({row}, 0, 0, list);
        const auto parts = screen.children(made);
        rowMarks_.push_back(parts.at(0));
        rows_.push_back(parts.at(1));
        screen.setImage(parts.at(0), colorPixel(kPickedRowFill));
        screen.setText(parts.at(1), names[i]);
        containers.push_back(made);
    }
    list_.setRows(containers);
    screen.setVisible(list, !names.empty() && toggle_ < 0);
    screen.setVisible(lastChild(screen, create_, kAllUsed), names.empty());
    screen.setVisible(screen.find(create_, kAllUsedPicture), names.empty());
    screen.setEnabled(screen.find(create_, kPlay), false);
    picked_.reset();
    if (!names.empty()) {
        pick(screen, 0);
    }
    screen.move(create_, (width - screen.width(create_)) / 2, (height - screen.height(create_)) / 2);
    screen.raise(create_);
    screen.setModal(create_);
    return true;
}

void CollegeDialogs::pick(ts2::ui::Screen& screen, std::size_t row) {
    picked_ = row;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        screen.setTextColor(rows_[i], i == row ? kPickedRowColor : kRowColor);
        screen.setVisible(rowMarks_[i], i == row);
    }
    const int description = screen.find(create_, kDescription);
    if (row < templates_.size()) {
        const Template& t = templates_[row];
        if (t.picture) {
            screen.setImage(screen.find(create_, kPicture), *t.picture);
        }
        screen.setText(description, t.description);
    } else if (data_ != nullptr) {
        // The picture stays the one shown before.
        screen.setText(description, data_->text(kNeighborhoodText, row == kAllTemplates ? kAddAllText : kAddRemainingText));
    }
    screen.setTopLine(description, 0);
    screen.setEnabled(screen.find(create_, kPlay), true);
    screen.setVisible(screen.find(create_, kPicture), true);
    screen.setVisible(screen.find(create_, kNoPickPicture), false);
}

void CollegeDialogs::unpick(ts2::ui::Screen& screen) {
    picked_.reset();
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        screen.setTextColor(rows_[i], kRowColor);
        screen.setVisible(rowMarks_[i], false);
    }
    screen.setEnabled(screen.find(create_, kPlay), false);
    screen.setVisible(screen.find(create_, kPicture), false);
    screen.setVisible(screen.find(create_, kNoPickPicture), true);
    const int description = screen.find(create_, kDescription);
    screen.setText(description, intro_);
    screen.setTopLine(description, 0);
}

void CollegeDialogs::closeCreate(ts2::ui::Screen& screen) {
    if (create_ < 0) {
        return;
    }
    screen.remove(create_);
    create_ = -1;
    toggle_ = -1;
    intro_.clear();
    templates_.clear();
    rows_.clear();
    rowMarks_.clear();
    picked_.reset();
    if (chooser_ >= 0) {
        screen.setModal(chooser_);
    }
}

void CollegeDialogs::close(ts2::ui::Screen& screen) {
    closeCreate(screen);
    closePreview(screen);
    if (chooser_ < 0) {
        return;
    }
    screen.remove(chooser_);
    screen.setModal(modalBefore_);
    chooser_ = -1;
    plumbob_ = -1;
    plumbobFrames_.reset();
    tiles_.clear();
    colleges_.clear();
    modalBefore_ = -1;
}

CollegeDialogs::Answer CollegeDialogs::clicked(ts2::ui::Screen& screen, int window) {
    using Kind = Answer::Kind;
    if (window < 0 || chooser_ < 0) {
        return {};
    }
    const std::uint32_t id = screen.id(window);
    if (preview_ >= 0) {
        if (id == kPreviewClose && screen.parent(window) == preview_) {
            closePreview(screen);
        } else if (id == kPreviewPlay && screen.parent(window) == preview_ && previewed_ < colleges_.size()) {
            return {Kind::Play, {}, colleges_[previewed_].package, colleges_[previewed_].name};
        } else if (id == kPreviewDelete && screen.parent(window) == preview_ && !overLot_ && previewed_ < colleges_.size()) {
            return {Kind::Delete, {}, colleges_[previewed_].package, colleges_[previewed_].name};
        }
        return {};
    }
    if (create_ >= 0) {
        if (id == kCreateClose && screen.parent(window) == create_) {
            closeCreate(screen);
        } else if (id == kPlay && screen.parent(window) == create_ && picked_) {
            Answer answer{Kind::Make, {}};
            if (*picked_ < templates_.size()) {
                answer.templates.push_back(templates_[*picked_].id);
            } else {
                for (const auto& t : templates_) {
                    answer.templates.push_back(t.id);
                }
            }
            return answer;
        }
        if (screen.parent(window) == create_ && (id == kCreateCustom || (id >= kFirstCustomPlace && id <= kLastCustomPlace))) {
            Answer answer;
            answer.kind = Kind::Custom;
            answer.customType = id == kCreateCustom ? type_ : kFirstVacationType + (id - kFirstCustomPlace);
            return answer;
        }
        if (window == toggle_) {
            screen.setChecked(toggle_, !screen.checked(toggle_));
            if (screen.checked(toggle_) && !rows_.empty()) {
                pick(screen, 0);
            } else {
                unpick(screen);
            }
            return {};
        }
        for (std::size_t i = 0; i < rows_.size(); ++i) {
            if (window == rows_[i]) {
                pick(screen, i);
            }
        }
        return {};
    }
    if (id == kClose && screen.parent(window) == chooser_) {
        return {Kind::Closed, {}};
    }
    if (id == kQuit && screen.parent(window) == chooser_) {
        return {Kind::Quit, {}};
    }
    if (id == kPrevious && screen.parent(window) == chooser_ && page_ > 0) {
        --page_;
        showPage(screen);
    } else if (id == kNext && screen.parent(window) == chooser_) {
        ++page_;
        showPage(screen);
    }
    for (std::size_t i = 0; i < tiles_.size(); ++i) {
        const std::size_t n = page_ * kPerPage + i;
        if (tiles_[i] < 0 || window != screen.find(tiles_[i], kTileButton)) {
            continue;
        }
        if (n < colleges_.size()) {
            openPreview(screen, n);
        } else if (n == colleges_.size()) {
            return {Kind::Create, {}};
        }
    }
    return {};
}

} // namespace app
