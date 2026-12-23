#include "send_to_college_dialog.hpp"

#include "content/ui_text.hpp"
#include "names.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScript = 0x49000018, kNeighborhoodText = 0x7F3A262A, kEligible = 0x00CA0002;  // a string id, leakcheck: ok
constexpr std::uint32_t kPlumbBob = 0xCCB00147;
constexpr std::uint32_t kName = 0x6ED2C712, kMoney = 0xD001, kTotal = 0xE001, kNameFrame = 0x6C6AE0BD, kNameBox = 1;

} // namespace

bool SendToCollegeDialog::open(ts2::ui::Screen& screen, int width, int height, const std::string& hoodName, std::vector<Teen> teens) {
    close(screen);
    teens_ = std::move(teens);
    std::vector<SimPickerDialog::Entry> entries;
    SimPickerDialog::Style style;
    style.script = kScript;
    style.mark = kPlumbBob;
    style.sort = PhoneBookDialog::Sort::LastName;
    for (const Teen& teen : teens_) {
        SimPickerDialog::Entry entry;
        entry.neighbor = teen.neighbor;
        entry.first = teen.first;
        entry.last = teen.last;
        entry.picture = teen.picture.width > 0 ? &teen.picture : nullptr;
        entries.push_back(std::move(entry));
        if (teen.household) {
            style.marked.insert(teen.neighbor);
        }
    }
    SimPickerDialog::Texts texts;
    texts.available = ts2::content::formatted(screen.data().text(kNeighborhoodText, kEligible), {hoodName});
    if (!picker_.open(screen, width, height, texts, ts2::sim::kMostSentToCollege, std::move(entries), style)) {
        teens_.clear();
        return false;
    }
    const int frame = screen.find(picker_.root(), kNameFrame);
    name_ = NameBox();
    name_.attach(screen, frame, screen.find(frame, kNameBox));
    showSim(screen);
    return true;
}

void SendToCollegeDialog::close(ts2::ui::Screen& screen) {
    if (!isOpen()) {
        return;
    }
    name_.unfocus(screen);
    picker_.close(screen);
    teens_.clear();
}

std::int32_t SendToCollegeDialog::brings(std::int16_t neighbor) const {
    const auto teen = std::ranges::find(teens_, neighbor, &Teen::neighbor);
    return teen != teens_.end() ? teen->brings : 0;
}

void SendToCollegeDialog::showSim(ts2::ui::Screen& screen) {
    const SimPickerDialog::Entry* chosen = picker_.chosen();
    const int root = picker_.root();
    screen.setText(screen.find(root, kName), chosen != nullptr ? fullName(chosen->first, chosen->last) : std::string{});
    screen.setText(screen.find(root, kMoney), ts2::content::moneyText(chosen != nullptr ? brings(chosen->neighbor) : 0));
    std::int64_t total = 0;
    for (const std::int16_t neighbor : picker_.picked()) {
        total += brings(neighbor);
    }
    screen.setText(screen.find(root, kTotal), ts2::content::moneyText(total));
}

SendToCollegeDialog::Answer SendToCollegeDialog::clicked(ts2::ui::Screen& screen, int window) {
    std::optional<std::vector<std::int16_t>> answer;
    if (picker_.clicked(screen, window, answer)) {
        return answer ? Answer::Send : Answer::Cancel;
    }
    if (isOpen()) {
        showSim(screen);
    }
    return Answer::None;
}

ts2::sim::MadeFamilyProblem SendToCollegeDialog::nameProblem() const {
    constexpr std::uint32_t kAdult = 0x08;
    const std::array<ts2::sim::FamilySim, 1> adult{{{kAdult, false}}};
    return ts2::sim::madeFamilyProblem(adult, name());
}

bool SendToCollegeDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    const bool left = e.button == ts2::platform::MouseButton::Left;
    if (e.type == Type::MouseDown && left) {
        if (screen.buttonAt(x, y) || !name_.under(screen, x, y)) {
            name_.unfocus(screen);
            return false;
        }
        name_.mouseDown(screen, x, y, ts2::platform::ticksNs() / 1'000'000, e.shift);
        return true;
    }
    if (e.type == Type::MouseMotion && name_.holdsMouse()) {
        name_.mouseMove(screen, x, y);
        return true;
    }
    if (e.type == Type::MouseUp && left && name_.holdsMouse()) {
        name_.mouseUp(screen, x, y);
        return true;
    }
    if (name_.focused() && e.type == Type::Text) {
        name_.type(screen, e.text);
        return true;
    }
    if (name_.focused() && e.type == Type::KeyDown) {
        name_.key(screen, e.key, e.shift, e.ctrl);
        return true;
    }
    return false;
}

void SendToCollegeDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (isOpen()) {
        name_.tick(screen, ms);
    }
}

} // namespace app
