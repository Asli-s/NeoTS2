#include "new_neighborhood_dialogs.hpp"

#include "content/ui_data.hpp"
#include "dialog_fills.hpp"
#include "formats/image.hpp"
#include "paths/names.hpp"
#include "sim/made_person.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <string_view>
#include <system_error>

namespace app {

namespace fs = std::filesystem;
namespace pf = ts2::platform;

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A, kUiText = 0x7FA7DC7C;
constexpr std::uint32_t kOk = 0x000000c2, kClose = 0x000000c3;

// The windows that list the cities, by the type of neighborhood they make. Each sets its rows' height.
struct ListWindow {
    std::uint32_t type, script;
    int rowHeight;
    std::uint32_t place;  // the text that says which kind of vacation place its title names, or 0
};
constexpr std::array<ListWindow, 7> kListWindows{{
    {1, 0x49001023, 26, 0},
    {2, 0x49000016, 24, 0},
    {3, 0xCAFE5040, 24, 0},
    {4, 0xABBA5040, 24, 0},
    {5, 0xACDC0003, 24, 0xDD << 16 | 0x16},  // Far East, a string id, leakcheck: ok
    {6, 0xACDC0003, 24, 0xDD << 16 | 0x18},  // Mountain, a string id, leakcheck: ok
    {7, 0xACDC0003, 24, 0xDD << 16 | 0x17},  // Island, a string id, leakcheck: ok
}};
constexpr std::uint32_t kTitle = 0x0000100b;
constexpr std::uint32_t kList = 0x00004000, kGenericPicture = 0x000000c4, kPictureArea = 0x00003001, kNoCities = 0xadc2d13c;
// The list's rows and scroll bar, from the script's constants table. Where the game puts the text
// in a row is not known yet (UI-57).
constexpr int kRowTextX = 4;
constexpr ListBoxRows::BarImages kBar{kImages, 0xCCC30020, 0xCCC30015};
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1};
constexpr std::array<std::uint8_t, 4> kListColor{109, 165, 182, 255}, kPickedRowFill{80, 123, 143, 255};

constexpr std::uint32_t kNamingScript = 0x49001024;
constexpr std::uint32_t kName = 0x00001001, kDescription = 0x00001002;
constexpr std::size_t kNameCharacters = 30, kDescriptionCharacters = 1000;  // the boxes' maxtext
constexpr std::array<std::uint32_t, 4> kGroundButtons{0x0a, 0x0b, 0x0c, 0x0d};
// What a city's pictures are called after its name, one for each ground.
constexpr std::array<const char*, 4> kGroundPictures{"_lush", "_desert", "_dirt", "_concrete"};

// String ids, leakcheck: ok
constexpr std::uint32_t kNoCitiesText = 0x83 << 16 | 0x22, kNameHint = 0x86 << 16 | 0x21, kDescriptionHint = 0x86 << 16 | 0x34,
                        kBadNameTitle = 0x86 << 16 | 0x35, kBadNameText = 0x86 << 16 | 0x36, kBadLetters = 0x99 << 16 | 0x0A,
                        kTakenTitle = 0x82 << 16 | 0x0B, kTakenText = 0x82 << 16 | 0x0C;
constexpr std::uint32_t kOkText = 0x8E << 16 | 0x01, kMessageOk = 2;
constexpr std::uint64_t kDoubleClickNs = 250'000'000;  // as for the main menu's tiles

ts2::tga::Pixels colorPixel(const std::array<std::uint8_t, 4>& c) {
    return {1, 1, {c[0], c[1], c[2], c[3]}};
}

std::optional<ts2::tga::Pixels> readPicture(const fs::path& path) {
    constexpr std::uintmax_t kMostPictureBytes = 16u << 20;
    std::error_code error;
    if (const auto size = fs::file_size(path, error); error || size > kMostPictureBytes) {
        return std::nullopt;
    }
    std::ifstream in(path, std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return bytes.empty() ? std::nullopt : ts2::image::decode(bytes);
}

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

constexpr std::size_t kLush = 0, kDesert = 1;

std::optional<std::size_t> usualGround(const fs::path& city) {
    static constexpr std::array<std::string_view, 5> kDesertCities{"aridia", "oasisvalley", "sedona", "strangetown", "vipercanyon"};
    static constexpr std::array<std::string_view, 8> kLushCities{"alpinloch", "arbordale", "brineyfjord", "crystalsprings",
                                                                 "driftwood", "islasegundo", "pleasantview", "veronaville"};
    std::string name = city.stem().string();
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (std::ranges::find(kDesertCities, name) != kDesertCities.end()) {
        return kDesert;
    }
    return std::ranges::find(kLushCities, name) != kLushCities.end() ? std::optional(kLush) : std::nullopt;
}

fs::path pictureOf(const fs::path& city, std::optional<std::size_t> ground) {
    fs::path file = city.parent_path() / city.stem();
    if (ground) {
        file += kGroundPictures[*ground];
    }
    file += ".png";
    std::error_code error;
    return fs::is_regular_file(file, error) ? file : fs::path{};
}

} // namespace

bool NewNeighborhoodDialogs::open(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height, const fs::path& cities,
                                  std::function<bool(const std::string&)> nameTaken, std::uint32_t type) {
    close(screen);
    const auto window = std::ranges::find(kListWindows, type, &ListWindow::type);
    list_ = window == kListWindows.end() ? -1 : screen.load(kScripts, window->script, 0, 0);
    if (list_ < 0) {
        return false;
    }
    data_ = &data;
    folder_ = cities;
    nameTaken_ = std::move(nameTaken);
    type_ = type;
    rowHeight_ = window->rowHeight;
    paintFills(screen, list_, kScripts, window->script);
    if (window->place != 0) {
        const int title = screen.find(list_, kTitle);
        std::string text = screen.text(title);
        if (const auto at = text.find("%s"); at != std::string::npos) {
            screen.setText(title, text.replace(at, 2, data.text(kNeighborhoodText, window->place)));
        }
    }
    screen.move(list_, (width - screen.width(list_)) / 2, (height - screen.height(list_)) / 2);
    modalBefore_ = screen.modal();

    // Only a main neighborhood's window has an area for the picture beside the generic one's.
    if (const int area = screen.find(list_, kPictureArea); area >= 0) {
        const ts2::ui::Window picture{
            {{"iid", "IGZWinBMP"}, {"winflag_visible", "no"}, {"area", std::format("(0,0,{},{})", screen.width(area), screen.height(area))}}, {}};
        picture_ = screen.addWindows({picture}, 0, 0, area);
    } else {
        picture_ = screen.find(list_, kGenericPicture);
    }
    fillList(screen);
    screen.raise(list_);
    screen.setModal(list_);
    return true;
}

void NewNeighborhoodDialogs::fillList(ts2::ui::Screen& screen) {
    std::error_code error;
    for (fs::directory_iterator it(folder_, error), end; !error && it != end; it.increment(error)) {
        if (lower(ts2::paths::utf8Text(it->path().extension())) == ".sc4") {
            cities_.push_back(it->path());
        }
    }
    std::sort(cities_.begin(), cities_.end(),
              [](const fs::path& a, const fs::path& b) { return lower(ts2::paths::utf8Text(a.filename())) < lower(ts2::paths::utf8Text(b.filename())); });

    const int list = screen.find(list_, kList);
    cityRows_.attach(screen, list, rowHeight_, kBar);
    const int rowWidth = cityRows_.width();
    const ts2::ui::Window background{{{"iid", "IGZWinBMP"}, {"winflag_visible", "yes"}, {"area", std::format("(0,0,{},{})", rowWidth, screen.height(list))}}, {}};
    const int fill = screen.addWindows({background}, 0, 0, list);
    screen.setImage(fill, colorPixel(kListColor));
    screen.setPassive(fill);
    std::vector<int> containers;
    for (const fs::path& city : cities_) {
        const std::string area = std::format("(0,0,{},{})", rowWidth, rowHeight_);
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
        screen.setText(parts.at(1), ts2::paths::utf8Text(city.stem()));
        containers.push_back(made);
    }
    cityRows_.setRows(containers);
    screen.setEnabled(screen.find(list_, kOk), false);
    const int none = screen.find(list_, kNoCities);
    screen.setVisible(none, cities_.empty());
    if (cities_.empty()) {
        screen.setText(none, data_->text(kNeighborhoodText, kNoCitiesText) + "\n" + ts2::paths::utf8Text(folder_));
        screen.raise(none);
        return;
    }
    pick(screen, 0);
}

void NewNeighborhoodDialogs::pick(ts2::ui::Screen& screen, std::size_t row) {
    picked_ = row;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        screen.setTextColor(rows_[i], i == row ? kPickedRowColor : kRowColor);
        screen.setVisible(rowMarks_[i], i == row);
    }
    screen.setEnabled(screen.find(list_, kOk), true);
    const fs::path file = pictureOf(cities_[row], usualGround(cities_[row]));
    auto picture = file.empty() ? std::nullopt : readPicture(file);
    screen.setVisible(screen.find(list_, kGenericPicture), !picture);
    screen.setVisible(picture_, picture.has_value());
    if (picture) {
        screen.setImage(picture_, std::move(*picture));
    }
}

void NewNeighborhoodDialogs::openNaming(ts2::ui::Screen& screen) {
    closeNaming(screen);
    naming_ = screen.load(kScripts, kNamingScript, 0, 0);
    if (naming_ < 0) {
        return;
    }
    paintFills(screen, naming_, kScripts, kNamingScript);
    screen.move(naming_, (screen.size()[0] - screen.width(naming_)) / 2, (screen.size()[1] - screen.height(naming_)) / 2);
    nameHint_ = data_->text(kNeighborhoodText, kNameHint);
    descriptionHint_ = data_->text(kNeighborhoodText, kDescriptionHint);
    name_.attach(screen, screen.find(naming_, kName), kNameCharacters, true);
    name_.setText(screen, nameHint_);
    description_.attach(screen, screen.find(naming_, kDescription), kDescriptionCharacters);
    description_.setText(screen, descriptionHint_);
    pickGround(screen, picked_ ? usualGround(cities_[*picked_]).value_or(kLush) : kLush);
    screen.raise(naming_);
    screen.setModal(naming_);
    name_.selectAll(screen);
    allowOk(screen, false);
}

void NewNeighborhoodDialogs::allowOk(ts2::ui::Screen& screen, bool allow) {
    okAllowed_ = allow;
    screen.setEnabled(screen.find(naming_, kOk), allow);
}

void NewNeighborhoodDialogs::closeNaming(ts2::ui::Screen& screen) {
    message_.close(screen);
    if (naming_ < 0) {
        return;
    }
    name_.unfocus(screen);
    description_.unfocus(screen);
    screen.remove(naming_);
    naming_ = -1;
    screen.setModal(list_);
}

void NewNeighborhoodDialogs::close(ts2::ui::Screen& screen) {
    closeNaming(screen);
    if (list_ < 0) {
        return;
    }
    screen.remove(list_);
    screen.setModal(modalBefore_);
    list_ = picture_ = -1;
    cities_.clear();
    rows_.clear();
    rowMarks_.clear();
    picked_.reset();
}

void NewNeighborhoodDialogs::pickGround(ts2::ui::Screen& screen, std::size_t ground) {
    ground_ = ground;
    for (std::size_t i = 0; i < kGroundButtons.size(); ++i) {
        screen.setChecked(screen.find(naming_, kGroundButtons[i]), i == ground);
    }
}

// A name can be tried again only once it is changed.
void NewNeighborhoodDialogs::nameChanged(ts2::ui::Screen& screen) {
    allowOk(screen, !name_.text().empty());
}

void NewNeighborhoodDialogs::refuseName(ts2::ui::Screen& screen, const std::string& title, const std::string& message) {
    message_.open(screen, screen.size()[0], screen.size()[1], title, message, {{kMessageOk, data_->text(kUiText, kOkText)}});
    allowOk(screen, false);
}

bool NewNeighborhoodDialogs::nameAllowed(ts2::ui::Screen& screen) {
    if (!ts2::sim::hasForbiddenLetter(name_.text())) {
        return true;
    }
    refuseName(screen, data_->text(kNeighborhoodText, kBadNameTitle),
               data_->text(kNeighborhoodText, kBadNameText) + "\n" + data_->text(kUiText, kBadLetters));
    return false;
}

NewNeighborhoodDialogs::Answer NewNeighborhoodDialogs::accept(ts2::ui::Screen& screen) {
    if (name_.text().empty() || !picked_) {
        return {};
    }
    if (nameTaken_ && nameTaken_(name_.text())) {
        refuseName(screen, data_->text(kNeighborhoodText, kTakenTitle), data_->text(kNeighborhoodText, kTakenText));
        return {};
    }
    if (!nameAllowed(screen)) {
        return {};
    }
    const fs::path& city = cities_[*picked_];
    return {Answer::Kind::Make, city, pictureOf(city, ground_), name_.text(), description_.text(), ground_, type_};
}

NewNeighborhoodDialogs::Answer NewNeighborhoodDialogs::clicked(ts2::ui::Screen& screen, int window) {
    if (window < 0 || list_ < 0) {
        return {};
    }
    if (message_.isOpen()) {
        if (message_.clicked(screen, window)) {
            message_.close(screen);
        }
        return {};
    }
    const std::uint32_t id = screen.id(window);
    if (naming_ >= 0) {
        if (screen.parent(window) != naming_) {
            return {};
        }
        if (id == kClose) {
            closeNaming(screen);
        } else if (id == kOk) {
            return accept(screen);
        } else if (const auto ground = std::ranges::find(kGroundButtons, id); ground != kGroundButtons.end()) {
            pickGround(screen, static_cast<std::size_t>(ground - kGroundButtons.begin()));
        }
        return {};
    }
    if (screen.parent(window) == list_ && id == kClose) {
        return {.kind = Answer::Kind::Closed};
    }
    if (screen.parent(window) == list_ && id == kOk) {
        openNaming(screen);
        return {};
    }
    if (const auto row = std::ranges::find(rows_, window); row != rows_.end()) {
        const auto index = static_cast<std::size_t>(row - rows_.begin());
        const std::uint64_t now = pf::ticksNs();
        const bool again = picked_ == index && pickedAt_ != 0 && now - pickedAt_ <= kDoubleClickNs;
        pickedAt_ = now;
        cityRows_.playerPicked(index != picked_);
        pick(screen, index);
        if (again) {
            pickedAt_ = 0;
            openNaming(screen);
        }
    }
    return {};
}

bool NewNeighborhoodDialogs::namingEvent(ts2::ui::Screen& screen, const pf::Event& e, int x, int y, Answer& answer) {
    using Type = pf::Event::Type;
    const bool left = e.button == pf::MouseButton::Left;
    const std::array<std::pair<DescriptionBox*, const std::string*>, 2> boxes{{{&name_, &nameHint_}, {&description_, &descriptionHint_}}};
    if (e.type == Type::MouseDown && left) {
        for (const auto& [box, hint] : boxes) {
            if (!box->mouseDown(screen, x, y, pf::ticksNs() / 1'000'000, e.shift)) {
                continue;
            }
            // Unfocusing a box stops the keyboard for all, so it goes first.
            (box == &name_ ? description_ : name_).unfocus(screen);
            if (box->focused()) {
                pf::startTextInput();
                // A press on a box takes its hint away.
                if (box->text() == *hint) {
                    box->replaceText(screen, {});
                    nameChanged(screen);
                }
            }
            return true;
        }
        return false;
    }
    if (e.type == Type::MouseMotion || (e.type == Type::MouseUp && left)) {
        for (const auto& [box, hint] : boxes) {
            const bool held = box->holdsMouse();
            if (e.type == Type::MouseUp) {
                box->mouseUp(screen, x, y);
            } else {
                box->mouseMove(screen, x, y);
            }
            if (held) {
                return true;
            }
        }
        return false;
    }
    if (e.type == Type::MouseWheel) {
        return description_.wheel(screen, x, y, static_cast<int>(std::lround(e.wheel * 120)));
    }
    if (e.type != Type::Text && e.type != Type::KeyDown) {
        return false;
    }
    if (e.type == Type::KeyDown && e.key == pf::Key::Escape) {
        closeNaming(screen);
        return true;
    }
    if (e.type == Type::KeyDown && e.key == pf::Key::Return) {
        if (!e.repeat && okAllowed_) {
            answer = accept(screen);
        }
        return true;
    }
    if (e.type == Type::KeyDown && e.key == pf::Key::Tab) {
        if (name_.focused() && nameAllowed(screen)) {
            name_.unfocus(screen);
            description_.selectAll(screen);
        }
        return true;
    }
    for (const auto& [box, hint] : boxes) {
        if (!box->focused()) {
            continue;
        }
        const std::string before = box->text();
        if (e.type == Type::Text) {
            box->type(screen, e.text);
        } else {
            box->key(screen, e.key, e.shift, e.ctrl);
        }
        if (box == &name_ && box->text() != before) {
            nameChanged(screen);
        }
    }
    return true;
}

bool NewNeighborhoodDialogs::event(ts2::ui::Screen& screen, const pf::Event& e, int x, int y, Answer& answer) {
    using Type = pf::Event::Type;
    if (list_ < 0) {
        return false;
    }
    if (message_.isOpen()) {
        if (e.type == Type::KeyDown && !e.repeat && (e.key == pf::Key::Return || e.key == pf::Key::Escape)) {
            message_.close(screen);
        }
        return e.type == Type::KeyDown || e.type == Type::Text;
    }
    if (naming_ >= 0) {
        return namingEvent(screen, e, x, y, answer);
    }
    const bool left = e.button == pf::MouseButton::Left;
    if (e.type == Type::MouseMotion) {
        const bool held = cityRows_.holdsMouse();
        cityRows_.mouseMove(x, y);
        return held;
    }
    if (e.type == Type::MouseUp && cityRows_.holdsMouse()) {
        cityRows_.mouseUp(x, y);
        return true;
    }
    if (e.type == Type::MouseDown && left) {
        return cityRows_.mouseDown(x, y, pf::ticksNs() / 1'000'000);
    }
    if (e.type == Type::MouseWheel && e.wheel != 0) {
        return cityRows_.wheel(x, y, e.wheel < 0 ? -1 : 1);
    }
    if (e.type == Type::KeyDown) {
        if (!e.repeat && e.key == pf::Key::Escape) {
            answer.kind = Answer::Kind::Closed;
        } else if (!e.repeat && e.key == pf::Key::Return && picked_) {
            openNaming(screen);
        }
        return true;
    }
    return false;
}

void NewNeighborhoodDialogs::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (list_ < 0) {
        return;
    }
    cityRows_.tick(ms);
    if (naming_ >= 0) {
        name_.tick(screen, ms);
        description_.tick(screen, ms);
    }
}

} // namespace app
