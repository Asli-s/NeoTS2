#include "credits_panel.hpp"

#include "audio/system.hpp"
#include "content/install.hpp"
#include "content/ui_data.hpp"
#include "diag/log.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kCredits = 0x49060F08;
constexpr std::uint32_t kMenuButton = 0x0000A246;
constexpr std::uint32_t kPageArea = 0xA0, kScrollBar = 0x6DC84994;
constexpr std::uint32_t kPictures = 0x499DB772, kTrackPicture = 0xE9F50525, kThumbPicture = 0xE9F50520;
// The base game's credits (Credits.package) and each pack's (EPText.package, instance 0x1000 + the pack's
// number), by the groups the game files those text packages under.
constexpr std::uint32_t kBaseGroup = 0x7F52F7D1, kPackGroup = 0x7FE10CB9, kPackInstance = 0x1000;
constexpr int kLastPack = 31;
// The HTML view's font sizes for <font size=1> to 7, and the size text without one has.
constexpr std::array<int, 7> kFontSizes{8, 10, 12, 14, 18, 24, 36};
constexpr int kDefaultSize = 3;
constexpr int kMargin = 2, kRowSpacing = 2;
constexpr std::uint64_t kWaitMs = 3000;
constexpr std::uint64_t kPixelsPerSecond = 40;
// Enough windows for the most lines the page shows at once.
constexpr std::size_t kPoolSize = 80;
constexpr std::size_t kNoLine = static_cast<std::size_t>(-1);
// A string table's $n marker has at most this many digits.
constexpr std::size_t kMaxMarkerDigits = 31;

// The template with each $n marker replaced by string n + 1 of `strings` (strings[n] counted from 0).
// A marker past the table's end gives nothing, and a $ with no digits is dropped.
std::string expand(std::string_view text, const std::vector<std::string>& strings) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '$') {
            out += text[i];
            continue;
        }
        std::size_t end = i + 1;
        while (end < text.size() && end - i - 1 < kMaxMarkerDigits && std::isdigit(static_cast<unsigned char>(text[end]))) {
            ++end;
        }
        if (end > i + 1) {
            const std::string digits(text.substr(i + 1, end - i - 1));
            // As the game reads it, a leading 0 makes the number octal.
            const unsigned long n = std::strtoul(digits.c_str(), nullptr, 0);
            if (n < strings.size()) {
                out += strings[n];
            }
        }
        i = end - 1;
    }
    return out;
}

// The game shows no bullets in its texts.
std::string withoutBullets(std::string text) {
    constexpr std::string_view kBullet = "\xE2\x80\xA2";
    for (std::size_t at = text.find(kBullet); at != std::string::npos; at = text.find(kBullet, at)) {
        text.erase(at, kBullet.size());
    }
    return text;
}

std::string lowered(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string attribute(std::string_view tag, std::string_view name) {
    const std::string low = lowered(tag);
    std::size_t at = 0;
    while ((at = low.find(name, at)) != std::string::npos) {
        const bool starts = at > 0 && std::isspace(static_cast<unsigned char>(low[at - 1]));
        std::size_t eq = at + name.size();
        while (eq < low.size() && low[eq] == ' ') {
            ++eq;
        }
        if (!starts || eq >= low.size() || low[eq] != '=') {
            at += name.size();
            continue;
        }
        std::size_t start = eq + 1;
        while (start < low.size() && low[start] == ' ') {
            ++start;
        }
        if (start < tag.size() && (tag[start] == '"' || tag[start] == '\'')) {
            const std::size_t close = tag.find(tag[start], start + 1);
            return std::string(tag.substr(start + 1, close == std::string_view::npos ? std::string_view::npos : close - start - 1));
        }
        std::size_t end = start;
        while (end < tag.size() && !std::isspace(static_cast<unsigned char>(tag[end]))) {
            ++end;
        }
        return std::string(tag.substr(start, end - start));
    }
    return {};
}

// The size table's entry for a <font size> value: n itself up to the largest, and +n or -n from the
// default size.
int sizeIndex(const std::string& value, int now) {
    if (value.empty()) {
        return now;
    }
    constexpr int kLargest = static_cast<int>(kFontSizes.size()) - 1;
    const std::string_view digits = std::string_view(value).substr(value[0] == '+' || value[0] == '-' ? 1 : 0);
    int n = 0;
    if (std::from_chars(digits.data(), digits.data() + digits.size(), n).ec == std::errc::result_out_of_range) {
        n = kLargest;
    }
    n = std::clamp(n, 0, kLargest);
    return std::clamp(value[0] == '+' ? kDefaultSize + n : value[0] == '-' ? kDefaultSize - n : n, 0, kLargest);
}

std::array<float, 4> parseColor(const std::string& value, const std::array<float, 4>& now) {
    if (value.size() != 7 || value[0] != '#') {
        return now;
    }
    const unsigned long rgb = std::strtoul(value.c_str() + 1, nullptr, 16);
    return {static_cast<float>(rgb >> 16 & 0xFF) / 255.0f, static_cast<float>(rgb >> 8 & 0xFF) / 255.0f,
            static_cast<float>(rgb & 0xFF) / 255.0f, 1.0f};
}

std::string entity(std::string_view name) {
    if (name == "nbsp") {
        return "\xC2\xA0";
    }
    if (name == "amp") {
        return "&";
    }
    if (name == "lt") {
        return "<";
    }
    if (name == "gt") {
        return ">";
    }
    if (name == "quot") {
        return "\"";
    }
    if (name.size() > 1 && name[0] == '#') {
        const unsigned long code = std::strtoul(std::string(name.substr(1)).c_str(), nullptr, 10);
        if (code > 0 && code < 0x800) {
            std::string out;
            if (code < 0x80) {
                out += static_cast<char>(code);
            } else {
                out += static_cast<char>(0xC0 | (code >> 6));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
            return out;
        }
    }
    return {};
}

std::vector<std::string> facesIn(std::string_view list) {
    std::vector<std::string> out;
    while (!list.empty()) {
        const std::size_t comma = std::min(list.find(','), list.size());
        std::string_view name = list.substr(0, comma);
        list.remove_prefix(std::min(comma + 1, list.size()));
        while (!name.empty() && name.front() == ' ') {
            name.remove_prefix(1);
        }
        while (!name.empty() && name.back() == ' ') {
            name.remove_suffix(1);
        }
        if (!name.empty()) {
            out.emplace_back(name);
        }
    }
    return out;
}

struct Font {
    std::vector<std::string> faces{"ITC Benguiat Gothic"};
    int size = kDefaultSize;
    std::array<float, 4> color{0, 0, 0, 1};
};

} // namespace

std::string creditsPage(ts2::content::UiData& data, const std::filesystem::path& install) {
    std::string page = "<html><body><table border=0>";
    std::uint32_t installed = 0;
    for (const auto& product : ts2::content::findProducts(install)) {
        const int number = ts2::content::gameNumber(product);
        if (number > 0 && number <= kLastPack) {
            installed |= 1u << number;
        }
    }
    // Each pack's section, newest first: its table's first string is the template.
    for (int pack = kLastPack; pack >= 1; --pack) {
        if ((installed >> pack & 1u) == 0) {
            continue;
        }
        const auto strings = data.texts(kPackGroup, kPackInstance + static_cast<std::uint32_t>(pack));
        if (!strings.empty() && !strings[0].empty()) {
            page += expand(withoutBullets(strings[0]), strings);
        }
    }
    // The base game's: its template is table 1's strings up to the first empty one, its markers
    // table 2's.
    std::string base;
    for (const auto& line : data.texts(kBaseGroup, 1)) {
        if (line.empty()) {
            break;
        }
        base += line;
    }
    page += expand(withoutBullets(base), data.texts(kBaseGroup, 2));
    page += "</table></body></html>";
    return page;
}

std::vector<CreditsLine> layOutCredits(std::string_view html, ts2::ui::Fonts& fonts, int width) {
    std::vector<CreditsLine> lines;
    std::vector<Font> fontStack{Font{}};
    const auto styleOf = [](const Font& font) {
        ts2::ui::FontStyle style;
        style.faces = font.faces;
        style.size = kFontSizes[static_cast<std::size_t>(font.size)];
        return style;
    };
    std::string text;
    std::optional<Font> textFont;
    int y = kMargin;
    const auto endLine = [&](bool always) {
        const Font font = textFont.value_or(fontStack.back());
        const ts2::ui::FontStyle style = styleOf(font);
        const int height = fonts.lineHeight(style);
        std::string squeezed;
        for (const char c : text) {
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (!squeezed.empty() && squeezed.back() != ' ') {
                    squeezed += ' ';
                }
            } else {
                squeezed += c;
            }
        }
        while (!squeezed.empty() && squeezed.back() == ' ') {
            squeezed.pop_back();
        }
        if (squeezed.empty() && !always) {
            text.clear();
            textFont.reset();
            return;
        }
        std::string line;
        std::size_t at = 0;
        do {
            const std::size_t space = squeezed.find(' ', at);
            const std::string word = squeezed.substr(at, space == std::string::npos ? std::string::npos : space - at);
            const std::string longer = line.empty() ? word : line + ' ' + word;
            if (!line.empty() && fonts.width(style, longer) > width) {
                lines.push_back({line, style, font.color, y, height});
                y += height;
                line = word;
            } else {
                line = longer;
            }
            at = space == std::string::npos ? squeezed.size() : space + 1;
        } while (at < squeezed.size());
        lines.push_back({line, style, font.color, y, height});
        y += height;
        text.clear();
        textFont.reset();
    };
    for (std::size_t i = 0; i < html.size();) {
        if (html[i] == '<') {
            const std::size_t close = html.find('>', i);
            if (close == std::string_view::npos) {
                break;
            }
            const std::string_view tag = html.substr(i + 1, close - i - 1);
            std::size_t nameEnd = 0;
            while (nameEnd < tag.size() && !std::isspace(static_cast<unsigned char>(tag[nameEnd]))) {
                ++nameEnd;
            }
            const std::string name = lowered(tag.substr(0, nameEnd));
            if (name == "font") {
                Font font = fontStack.back();
                font.size = sizeIndex(attribute(tag, "size"), font.size);
                if (auto faces = facesIn(attribute(tag, "face")); !faces.empty()) {
                    font.faces = std::move(faces);
                }
                font.color = parseColor(attribute(tag, "color"), font.color);
                fontStack.push_back(font);
            } else if (name == "/font" && fontStack.size() > 1) {
                fontStack.pop_back();
            } else if (name == "br") {
                endLine(true);
            } else if (name == "tr") {
                endLine(false);
                y += kRowSpacing;
            } else if (name == "/tr" || name == "/td") {
                endLine(false);
            }
            i = close + 1;
        } else if (html[i] == '&') {
            const std::size_t semi = html.find(';', i);
            if (semi != std::string_view::npos && semi - i <= 8) {
                if (!textFont) {
                    textFont = fontStack.back();
                }
                text += entity(html.substr(i + 1, semi - i - 1));
                i = semi + 1;
            } else {
                text += html[i++];
            }
        } else {
            if (!textFont && !std::isspace(static_cast<unsigned char>(html[i]))) {
                textFont = fontStack.back();
            }
            text += html[i++];
        }
    }
    endLine(false);
    return lines;
}

void CreditsPanel::readCredits(const std::filesystem::path& install) {
    page_ = std::make_shared<const std::string>(creditsPage(screen_.data(), install));
}

void CreditsPanel::load() {
    remove();
    panel_ = screen_.load(kScripts, kCredits, 0, 0, menu_.menu());
    if (panel_ < 0) {
        ts2::diag::warnOnce("credits: the panel's script is missing, so Credits opens nothing");
        return;
    }
    screen_.setVisible(panel_, false);
    menu_.place(panel_);
    view_ = screen_.find(panel_, kPageArea);
    if (view_ < 0) {
        return;
    }
    screen_.setVisible(view_, true);
    for (std::size_t i = 0; i < kPoolSize; ++i) {
        const ts2::ui::Window window{{{"iid", "IGZWinGen"}, {"winflag_visible", "no"}, {"winflag_ignoremouse", "yes"}, {"paint", "yes"},
                                      {"area", "(0,0,1,1)"}},
                                     {}};
        pool_.push_back(screen_.addWindows({window}, 0, 0, view_));
    }
    drawn_.assign(pool_.size(), kNoLine);
    sizes_.assign(pool_.size(), {});
    scroll_.attach(screen_, screen_.find(panel_, kScrollBar), kPictures, kTrackPicture, kThumbPicture);
}

void CreditsPanel::remove() {
    if (panel_ >= 0) {
        if (shown()) {
            menu_.close();
        }
        screen_.remove(panel_);
    }
    if (std::exchange(playing_, false)) {
        music_->endCredits();
    }
    panel_ = view_ = -1;
    scroll_ = {};
    pool_.clear();
    drawn_.clear();
    sizes_.clear();
    lines_.clear();
    top_ = -1;
}

void CreditsPanel::layOut() {
    if (view_ < 0 || !page_ || !lines_.empty()) {
        return;
    }
    lines_ = layOutCredits(*page_, screen_.fonts(), screen_.width(view_) - 2 * kMargin);
    pageHeight_ = lines_.empty() ? 0 : lines_.back().top + lines_.back().height + kMargin;
}

void CreditsPanel::show(bool show) {
    if (panel_ < 0 || show == shown()) {
        return;
    }
    if (show && menu_.isOutdated(panel_)) {
        menu_.close();
        load();
    }
    if (show) {
        layOut();
        opening_ = true;
        manual_ = false;
        top_ = -1;
        showFrom(0);
        menu_.open(panel_, kMenuButton);
    } else {
        menu_.close();
    }
}

void CreditsPanel::showFrom(int top) {
    if (view_ < 0 || top == top_) {
        return;
    }
    top_ = top;
    const int viewHeight = screen_.height(view_), viewWidth = screen_.width(view_);
    auto first = std::lower_bound(lines_.begin(), lines_.end(), top, [](const CreditsLine& l, int y) { return l.top + l.height <= y; });
    // A line keeps its window while it shows, so only lines coming into view are drawn.
    std::vector<bool> used(pool_.size(), false);
    for (auto line = first; line != lines_.end() && line->top < top + viewHeight; ++line) {
        const std::size_t index = static_cast<std::size_t>(line - lines_.begin());
        const std::size_t slot = index % pool_.size();
        if (used[slot]) {
            break;
        }
        used[slot] = true;
        const int window = pool_[slot];
        if (drawn_[slot] != index) {
            auto image = screen_.fonts().draw(line->style, line->text);
            sizes_[slot] = {static_cast<int>(image.pixels.width), static_cast<int>(image.pixels.height),
                            screen_.fonts().ascent(line->style) - image.baseline};
            screen_.setImage(window, std::move(image.pixels));
            screen_.setImageColor(window, line->color);
            drawn_[slot] = index;
        }
        const auto [w, h, shift] = sizes_[slot];
        const int imageTop = line->top - top + shift;
        const int cutTop = std::max(0, -imageTop), cutBottom = std::min(h, viewHeight - imageTop);
        const bool seen = w > 0 && cutBottom > cutTop;
        screen_.setVisible(window, seen);
        if (seen) {
            screen_.move(window, (viewWidth - w) / 2, imageTop + cutTop);
            screen_.resize(window, w, cutBottom - cutTop);
            screen_.setImagePart(window, {0, cutTop, w, cutBottom});
        }
    }
    for (std::size_t slot = 0; slot < pool_.size(); ++slot) {
        if (!used[slot]) {
            screen_.setVisible(pool_[slot], false);
        }
    }
    scroll_.set(screen_, pageHeight_, viewHeight, top);
}

int CreditsPanel::lastTop() const {
    return std::max(0, pageHeight_ - (view_ >= 0 ? screen_.height(view_) : 0));
}

void CreditsPanel::followMusic() {
    if (music_ != nullptr && music_->ready() && playing_ != shown()) {
        playing_ = shown();
        playing_ ? music_->startCredits() : music_->endCredits();
    }
}

// The page scrolls by itself until it is moved by hand, and starts again from there 3 seconds after
// the first such move. A move by hand while it waits does not start the 3 seconds again.
void CreditsPanel::tick(std::uint64_t ms) {
    followMusic();
    if (!shown()) {
        return;
    }
    if (opening_) {
        opening_ = false;
        scrolling_ = false;
        waitFrom_ = ms;
    }
    if (scroll_.tick(screen_, ms)) {
        showFrom(scroll_.value());
        manual_ = true;
    }
    if (manual_) {
        manual_ = false;
        if (scrolling_) {
            scrolling_ = false;
            waitFrom_ = ms;
        }
    }
    if (scrolling_) {
        const std::uint64_t moved = (ms - scrollFrom_) * kPixelsPerSecond / 1000;
        showFrom(static_cast<int>(std::min<std::uint64_t>(moved, static_cast<std::uint64_t>(lastTop()))));
    } else if (ms - waitFrom_ > kWaitMs) {
        scrolling_ = true;
        scrollFrom_ = ms - std::min(ms, static_cast<std::uint64_t>(std::max(top_, 0)) * 1000 / kPixelsPerSecond);
    }
}

bool CreditsPanel::mouseEvent(const ts2::platform::Event& e, int x, int y, std::uint64_t ms) {
    using Type = ts2::platform::Event::Type;
    if (!shown() || view_ < 0) {
        return false;
    }
    if (e.type == Type::MouseWheel) {
        int left = 0, up = 0;
        for (int w = view_; w >= 0; w = screen_.parent(w)) {
            left += screen_.x(w);
            up += screen_.y(w);
        }
        if (x < left || x >= left + screen_.width(view_) || y < up || y >= up + screen_.height(view_)) {
            return scroll_.hit(screen_, x, y) != GameScrollBar::Part::None;
        }
        // Each 100 of the wheel's 120 a notch is an arrow key on the page, which moves it a 25th of
        // the view's height.
        const int presses = static_cast<int>(std::lround(e.wheel * 120)) / 100;
        const int step = screen_.height(view_) / 25;
        if (presses != 0 && step > 0) {
            showFrom(std::clamp(top_ - presses * step, 0, lastTop()));
            manual_ = true;
        }
        return true;
    }
    const bool held = scroll_.holdsMouse();
    const bool onBar = e.type == Type::MouseDown && scroll_.hit(screen_, x, y) != GameScrollBar::Part::None;
    if (scroll_.mouseEvent(screen_, e, x, y, ms)) {
        showFrom(scroll_.value());
        manual_ = true;
    }
    return held || onBar;
}

bool CreditsPanel::clicked(int window) {
    if (panel_ < 0 || window < 0) {
        return false;
    }
    if (window == menu_.button(kMenuButton)) {
        show(!shown());
        return true;
    }
    for (int w = window; w >= 0; w = screen_.parent(w)) {
        if (w == panel_) {
            return true;
        }
    }
    return false;
}

} // namespace app
