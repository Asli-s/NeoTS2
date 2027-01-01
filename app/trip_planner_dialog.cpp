#include "trip_planner_dialog.hpp"

#include "content/trip_booking.hpp"
#include "content/ui_text.hpp"
#include "dialog_fills.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kTripScript = 0xACDC6100, kHoneymoonScript = 0xACDC6400;
constexpr std::uint32_t kLengthList = 0x7000, kWhenList = 0x8000, kAirfare = 0xACCDF819, kOk = 0xAAAA, kCancel = 0xBBBB;
constexpr int kMostGuests = 8, kRowHeight = 20, kRowTextX = 3;
constexpr std::uint32_t kFirstWhenRow = 0x00C40000, kFirstLengthRow = 0x00C48000;  // window ids, leakcheck: ok
constexpr ListBoxRows::BarImages kBar{0x499DB772, 0xA9591035, 0xA9591040};
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1};

} // namespace

bool TripPlannerDialog::openTrip(ts2::ui::Screen& screen, int width, int height, Texts texts, int today,
                                 std::vector<SimPickerDialog::Entry> friends) {
    close(screen);
    SimPickerDialog::Style style;
    style.script = kTripScript;
    style.sorts = {{{0xB3000, 0xB4000, 0xBE000}, {0xB7000, 0xB8000, 0xBF000}}};
    style.ownTexts = true;
    style.relationMarks = true;
    if (!guests_.open(screen, width, height, {}, kMostGuests, std::move(friends), std::move(style))) {
        return false;
    }
    texts_ = std::move(texts);
    constexpr int kWeek = 7;
    std::vector<std::string> names{texts_.now};
    weekdays_.assign(1, static_cast<std::int16_t>(today));
    for (int next = 1; next < kWeek; ++next) {
        const int day = (today % kWeek + kWeek + next) % kWeek;
        names.push_back(texts_.days[static_cast<std::size_t>(day)]);
        weekdays_.push_back(static_cast<std::int16_t>(day));
    }
    fill(screen, when_, kWhenList, kFirstWhenRow, names);
    fillLengths(screen);
    showAirfare(screen);
    return true;
}

bool TripPlannerDialog::openHoneymoon(ts2::ui::Screen& screen, int width, int height, Texts texts) {
    close(screen);
    root_ = screen.load(kScripts, kHoneymoonScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    texts_ = std::move(texts);
    paintFills(screen, root_, kScripts, kHoneymoonScript);
    fillLengths(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void TripPlannerDialog::close(ts2::ui::Screen& screen) {
    guests_.close(screen);
    if (root_ >= 0) {
        screen.remove(root_);
        screen.setModal(modalBefore_);
        root_ = -1;
        modalBefore_ = -1;
    }
    weekdays_.clear();
    for (Choice* choice : {&when_, &length_}) {
        choice->rows.clear();
        choice->picked = 0;
    }
}

void TripPlannerDialog::fill(ts2::ui::Screen& screen, Choice& choice, std::uint32_t listId, std::uint32_t firstRow,
                             const std::vector<std::string>& names) {
    const int list = screen.find(root(), listId);
    choice.list.attach(screen, list, kRowHeight, kBar);
    for (std::size_t i = 0; i < names.size(); ++i) {
        ts2::ui::Window row{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", firstRow + i)},
                             {"area", std::format("(0,0,{},{})", choice.list.width(), kRowHeight)}, {"showcaption", "yes"},
                             {"font", "PhoneBooksListBox"}, {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(204,214,255)"},
                             {"gutters", std::format("({},0,0,0)", kRowTextX)}, {"align", "left"}},
                            {}};
        const int made = screen.addWindows({row}, 0, 0, list);
        screen.setText(made, names[i]);
        screen.setTextColor(made, i == choice.picked ? kPickedRowColor : kRowColor);
        choice.rows.push_back(made);
    }
    choice.list.setRows(choice.rows);
}

void TripPlannerDialog::fillLengths(ts2::ui::Screen& screen) {
    std::vector<std::string> names;
    for (const int days : texts_.lengths) {
        names.push_back(ts2::content::formatted(texts_.length, {std::to_string(days), std::to_string(days - 1)}));
    }
    fill(screen, length_, kLengthList, kFirstLengthRow, names);
}

bool TripPlannerDialog::pick(ts2::ui::Screen& screen, Choice& choice, int window) {
    const auto row = std::ranges::find(choice.rows, window);
    if (row == choice.rows.end()) {
        return false;
    }
    const auto index = static_cast<std::size_t>(row - choice.rows.begin());
    choice.list.playerPicked(index != choice.picked);
    choice.picked = index;
    for (std::size_t i = 0; i < choice.rows.size(); ++i) {
        screen.setTextColor(choice.rows[i], i == choice.picked ? kPickedRowColor : kRowColor);
    }
    return true;
}

int TripPlannerDialog::airfare() const {
    return ts2::content::vacationAirfare(texts_.firstFare, texts_.lastFare, when_.rows.size(), when_.picked, guests_.picked().size() + 1);
}

void TripPlannerDialog::showAirfare(ts2::ui::Screen& screen) {
    screen.setText(screen.find(root(), kAirfare), ts2::content::formatted(texts_.airfare, {ts2::content::groupedNumber(airfare())}));
}

bool TripPlannerDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<Plan>& answer) {
    if (!isOpen() || window < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kCancel) {
        answer.reset();
        return true;
    }
    if (id == kOk) {
        Plan plan;
        plan.days = length_.picked < texts_.lengths.size() ? static_cast<std::int16_t>(texts_.lengths[length_.picked]) : std::int16_t{0};
        if (guests_.isOpen()) {
            plan.guests = guests_.picked();
            plan.startDay = weekdays_[when_.picked];
            plan.airfare = airfare();
        }
        answer = std::move(plan);
        return true;
    }
    if (pick(screen, length_, window)) {
        return false;
    }
    if (guests_.isOpen()) {
        if (!pick(screen, when_, window)) {
            std::optional<std::vector<std::int16_t>> unused;
            guests_.clicked(screen, window, unused);
        }
        showAirfare(screen);
    }
    return false;
}

std::vector<ListBoxRows*> TripPlannerDialog::lists() {
    std::vector<ListBoxRows*> out{&length_.list};
    if (guests_.isOpen()) {
        const auto both = guests_.lists();
        out.insert(out.end(), both.begin(), both.end());
        out.push_back(&when_.list);
    }
    return out;
}

} // namespace app
