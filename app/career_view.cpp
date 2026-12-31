#include "career_view.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772;
constexpr std::uint32_t kLiveText = 0x7F96C284;

constexpr std::uint32_t kJobTitle = 0x77E74B47, kSalary = 0x47E74B6D, kJobHours = 0x27E74B64, kVacation = 0xEC2CFCFD;
// A job's picture and the button over it, whose tip names the career.
constexpr std::uint32_t kJobIcon = 0x4C2D86DF, kJobIconButton = 0xCCC728CD;
constexpr std::uint32_t kMaxPictureSide = 256;
constexpr std::uint32_t kDays = 0x47E74B6E, kFirstDay = 0x0C1FC411, kToday = 0x0C1FC421;
constexpr std::uint32_t kPension = 0x2D0A50A6;
// The performance bar's fill and gradient (a column a value).
constexpr std::uint32_t kPerformanceFill = 3, kPerformancePicture = 0xAB201875, kPerformanceGradient = 0xAB201876;

constexpr std::size_t kJobLevel = 0x39, kGender = 0x41, kSpecies = 0xBA, kCareerLow = 0x59, kCareerHigh = 0x5A;
constexpr std::size_t kVacationDays = 0x45, kPensionAmount = 0x7B, kBusinessLot = 0xC3, kHourlyPay = 0xC4;
constexpr std::int16_t kCat = 3;
// The Sim global the day marker follows (0 Monday).
constexpr std::size_t kWeekdayGlobal = 0x22;

// Career tables: pay (cats have their own), start hour, hours, work days (bit 0 Monday), the number of levels.
constexpr std::uint16_t kPay = 0x1000, kCatPay = 0x1005, kStart = 0x1001, kHours = 0x1002, kWorkDays = 0x101A, kLevels = 0x1019;
constexpr std::uint16_t kTitles = 0x93;
// Live text tables, entries from 1. kDayTexts has the days' letters, then their names, both from Sunday on.
constexpr std::uint16_t kJobTexts = 0x89, kVacationText = 0x88, kPetTexts = 0xE6, kDayTexts = 0x8A;
constexpr std::size_t kHoursText = 0x0C, kHoursTip = 0x0E;
// The job title's tip (the title and its description, shown in a popup), and a pet's, which also has
// the commands its promotion needs.
constexpr std::size_t kTitleTip = 0x13, kPetTitleTip = 0x0A, kCommandsNeeded = 0x10;

std::int16_t at(std::span<const std::int16_t> data, std::size_t index) { return index < data.size() ? data[index] : 0; }

} // namespace

int CareerView::ObjectData::value(std::uint16_t table, std::size_t index) const {
    const auto* values = type ? code->constants(type->group, table) : nullptr;
    return values && index < values->size() ? (*values)[index] : 0;
}

std::string CareerView::ObjectData::text(std::uint16_t table, std::size_t index) const {
    return type ? code->string(type->group, table, index).value_or("") : "";
}

std::string CareerView::ObjectData::name() const {
    if (!type) {
        return {};
    }
    const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
    return code->catalogString(type->group, set, 0).value_or("");
}

// Titles come in pairs (title, description) a level, women's after all the men's.
std::size_t CareerView::ObjectData::titleLine(std::span<const std::int16_t> personData) const {
    const bool female = at(personData, kGender) == 1;
    return static_cast<std::size_t>(std::max(0, 2 * at(personData, kJobLevel) - 1 + (female ? 2 * value(kLevels, 0) : 0)));
}

CareerView::ObjectData CareerView::careerOf(std::span<const std::int16_t> personData, ts2::sim::CodeSource& code) {
    ObjectData career{&code, nullptr};
    if (at(personData, kJobLevel) != 0) {
        career.type = code.objectType(static_cast<std::uint32_t>(static_cast<std::uint16_t>(at(personData, kCareerHigh))) << 16 |
                                      static_cast<std::uint16_t>(at(personData, kCareerLow)));
    }
    return career;
}

void CareerView::attachView(ts2::ui::Screen& screen, int content) {
    screen_ = &screen;
    content_ = content;
    performanceFill_ = screen.data().image(kImages, kPerformancePicture).value_or(ts2::tga::Pixels{});
    performanceGradient_ = screen.data().image(kImages, kPerformanceGradient).value_or(ts2::tga::Pixels{});
}

void CareerView::showJob(int page, std::span<const std::int16_t> personData, std::span<const std::int16_t> globals, const ObjectData& career,
                         const std::optional<std::string>& business, const PetJob* pet) {
    const auto level = static_cast<std::size_t>(std::max<int>(at(personData, kJobLevel), 0));
    showIcon(screen_->find(page, kJobIcon), career, kPagePicture);
    const std::size_t titleLine = career.titleLine(personData);
    std::string title = career.text(kTitles, titleLine);
    if (pet != nullptr) {
        title = ts2::content::formatted(title, {pet->species});
    }
    const std::string description = career.text(kTitles, titleLine + 1);
    setText(page, kJobTitle, title);
    const bool needsCommands = pet != nullptr && !pet->commands.empty();
    screen_->setTip(screen_->find(page, kJobTitle),
                    needsCommands ? ts2::content::formatted(liveText(kPetTexts, kPetTitleTip),
                                                            {title, description, ts2::content::formatted(liveText(kPetTexts, kCommandsNeeded), {pet->commands})})
                                  : ts2::content::formatted(liveText(kJobTexts, kTitleTip), {title, description}));
    screen_->setTip(screen_->find(page, kJobIconButton), career.name());
    const bool atBusiness = at(personData, kBusinessLot) != 0;
    const std::uint16_t payTable = at(personData, kSpecies) == kCat ? kCatPay : kPay;
    setText(page, kSalary, ts2::content::moneyText(atBusiness ? career.value(kHours, level) * at(personData, kHourlyPay) : career.value(payTable, level)));
    showVacation(page, personData, business);
    showTimes(page, kJobHours, kHoursTip, career, level, globals);
}

// A Sim employed at another Sim's business sees that lot's name in place of its vacation days.
void CareerView::showVacation(int page, std::span<const std::int16_t> personData, const std::optional<std::string>& business) {
    const int window = screen_->find(page, kVacation);
    if (at(personData, kBusinessLot) != 0) {
        setText(page, kVacation, business.value_or(""));
        if (business) {
            screen_->setTakesMouse(window, false);
        }
        return;
    }
    // Vacation days are kept in hundredths.
    const int days = std::max(0, at(personData, kVacationDays) / 100);
    screen_->setTakesMouse(window, true);
    setText(page, kVacation, ts2::content::formatted(liveText(kVacationText, 0x0C), {std::to_string(days)}));
}

void CareerView::showTimes(int page, std::uint32_t id, std::size_t tip, const ObjectData& object, std::size_t entry, std::span<const std::int16_t> globals) {
    const int start = object.value(kStart, entry);
    const std::string from = ts2::content::hourText(start), to = ts2::content::hourText(start + object.value(kHours, entry));
    setText(page, id, ts2::content::formatted(liveText(kJobTexts, kHoursText), {from, to}));
    // The carpool or school bus comes an hour before.
    screen_->setTip(screen_->find(page, id),
                    ts2::content::formatted(liveText(kJobTexts, tip), {from, to, ts2::content::hourText(start == 0 ? 23 : start - 1)}));
    showDays(page, object.value(kWorkDays, entry), globals);
}

void CareerView::showPension(int page, std::span<const std::int16_t> personData) {
    setText(page, kPension, ts2::content::moneyText(at(personData, kPensionAmount)));
}

void CareerView::showDays(int page, int mask, std::span<const std::int16_t> globals) {
    // Bit 0 of the mask is Monday.
    const bool sundayFirst = ts2::content::weekStartsOnSunday();
    const int days = screen_->find(page, kDays);
    const int today = kWeekdayGlobal < globals.size() ? globals[kWeekdayGlobal] : -1;
    const int marker = screen_->find(days, kToday);
    screen_->setVisible(marker, false);
    int x = 0;
    for (int i = 0; i < 7; ++i) {
        const int day = !sundayFirst ? i + 1 : i == 0 ? 7 : i;
        const int button = screen_->find(days, kFirstDay + static_cast<std::uint32_t>(i));
        if (button < 0) {
            continue;
        }
        const auto line = static_cast<std::size_t>(day % 7 + 1);
        screen_->setText(button, liveText(kDayTexts, line));
        screen_->setTip(button, liveText(kDayTexts, line + 7));
        screen_->fitToCaption(button);
        screen_->move(button, x, 0);
        screen_->setEnabled(button, (mask & (1 << (day - 1))) != 0);
        if (day - 1 == today && marker >= 0) {
            screen_->move(marker, x + (screen_->width(button) - screen_->width(marker)) / 2, screen_->y(marker));
            screen_->setVisible(marker, true);
        }
        x += screen_->width(button);
    }
    if (days >= 0) {
        screen_->resize(days, x, screen_->height(days));
    }
}

void CareerView::showPerformance(int value, int min, int max) {
    // Every column of the fill takes one column of the gradient, picked by the value.
    const int column = ts2::content::meterRow(value, min, max, static_cast<int>(performanceGradient_.width));
    if (column == performanceColumn_ || performanceGradient_.width == 0) {
        return;
    }
    performanceColumn_ = column;
    const int bar = screen_->find(content_, kPerformance);
    screen_->setImage(screen_->find(bar, kPerformanceFill), ts2::content::paintColumns(performanceFill_, performanceGradient_, column));
}

void CareerView::showIcon(int window, const ObjectData& object, std::uint32_t instance, bool hideWithout) {
    if (window < 0) {
        return;
    }
    const std::pair key{object.type ? object.type->group : 0u, instance};
    if (const auto it = iconShown_.find(window); it != iconShown_.end() && it->second == key) {
        return;
    }
    iconShown_[window] = key;
    auto picture = pictures_.find(key);
    if (picture == pictures_.end()) {
        picture = pictures_.emplace(key, object.type ? object.code->image(key.first, instance, kMaxPictureSide) : std::nullopt).first;
    }
    if (hideWithout) {
        screen_->setVisible(window, picture->second.has_value());
    }
    if (picture->second) {
        screen_->setImage(window, *picture->second);
    }
}

void CareerView::setText(int page, std::uint32_t id, const std::string& text) {
    const int window = screen_->find(page, id);
    if (window >= 0 && screen_->text(window) != text) {
        screen_->setText(window, text);
    }
}

std::string CareerView::liveText(std::uint16_t table, std::size_t index) {
    return screen_->data().text(kLiveText, static_cast<std::uint32_t>(table) << 16 | static_cast<std::uint32_t>(index));
}

} // namespace app
