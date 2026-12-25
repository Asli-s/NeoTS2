#include "pet_job_page.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "sim/sim_kinds.hpp"

#include <algorithm>
#include <format>

namespace app {

namespace {

// The groups: puppies and kittens, a career, retired and no job, with the no job texts for grown
// pets, for elders and for spectral cats.
constexpr std::uint32_t kYoung = 0xA1, kCareer = 0xA4, kRetired = 0xA9, kNoJob = 0xA5;
constexpr std::uint32_t kNoJobText = 0x71ECC381, kTooOldText = 0x71ECC38B, kSpectralText = 0x71ECC38C;
constexpr std::uint32_t kPerformanceTip = 0x0C1FC419, kRetiredText = 0x2D0A50A7;
// The commands: those a promotion needs, the learned ones' list and the text for a pet with none.
constexpr std::uint32_t kCommandsPart = 0xD002, kNeededText = 0xABCD0001, kCommandList = 0xD0A2, kNoCommandsText = 0xD0A1;
// The list's looks, from the script's constants table.
constexpr int kRowHeight = 16;
constexpr ListBoxRows::BarImages kBar{0x499DB772, 0xA9591035, 0xA9591040};
constexpr std::uint32_t kFirstRowId = 0x00C30000;  // window id, leakcheck: ok

// Person data.
constexpr std::size_t kLifeStage = 0x3A, kPerformanceValue = 0x3F, kPension = 0x7B, kSpecies = 0xBA, kGender = 0x41;
constexpr std::size_t kFormerCareerLow = 0xA7, kFormerCareerHigh = 0xA8, kFormerLevel = 0xA9;
constexpr std::int16_t kCat = 3;
// Career tables: the job titles and the number of levels.
constexpr std::uint16_t kTitles = 0x93, kLevels = 0x1019;
// "Dog" and "Cat" in the Create a Sim texts, and lines of the Live text tables 0x89 and 0xE8.
constexpr std::uint32_t kCreateText = 0x7F549C7F, kDog = 0x97 << 16 | 4, kCatWord = 0x97 << 16 | 3;
constexpr std::uint16_t kJobTexts = 0x89, kPetTexts = 0xE8;
constexpr std::size_t kRetiredLine = 0x1D, kPerformanceLine = 0x1B, kNoneNeededLine = 0x27;

std::int16_t at(std::span<const std::int16_t> data, std::size_t index) { return index < data.size() ? data[index] : 0; }

std::string joined(const std::vector<std::string>& names) {
    std::string out;
    for (const std::string& name : names) {
        out += (out.empty() ? "" : ", ") + name;
    }
    return out;
}

} // namespace

void PetJobPage::attach(ts2::ui::Screen& screen, int content) {
    attachView(screen, content);
    commandsWindow_ = screen.find(content, kCommandsPart);
    const int empty = screen.find(commandsWindow_, kNoCommandsText);
    emptyFormat_ = empty >= 0 ? screen.text(empty) : std::string();
    rows_.clear();
    learned_.clear();
    list_.attach(screen, screen.find(commandsWindow_, kCommandList), kRowHeight, kBar);
}

void PetJobPage::show(std::span<const std::int16_t> personData, std::span<const std::int16_t> globals, ts2::sim::CodeSource& code,
                      const std::string& petName, const Commands& commands) {
    if (screen_ == nullptr) {
        return;
    }
    auto& s = *screen_;
    auto show = [&](std::uint32_t id, bool visible) { s.setVisible(s.find(content_, id), visible); };
    // Only dogs and cats have an age group here.
    const std::int16_t species = at(personData, kSpecies);
    const int group = species >= 1 && species <= 3 ? ts2::content::petAgeGroup(at(personData, kLifeStage)) : -1;
    const bool young = group == 0, adult = group == 1, elder = group == 2;
    const bool pension = elder && at(personData, kPension) > 0;
    const ObjectData career = careerOf(personData, code);
    const bool working = (adult || elder) && !pension, hasJob = working && career.type != nullptr;
    show(kYoung, young);
    show(kRetired, pension);
    show(kCareer, hasJob);
    show(kNoJob, working && !hasJob);
    show(kPerformance, hasJob);
    const bool spectral = ts2::sim::isSpectralCat(personData, globals);
    show(kNoJobText, adult && !spectral);
    show(kTooOldText, elder && !spectral);
    show(kSpectralText, spectral);
    show(kCommandsPart, !young);
    if (hasJob) {
        const PetJob job{s.data().text(kCreateText, species == kCat ? kCatWord : kDog), joined(commands.needed)};
        showJob(s.find(content_, kCareer), personData, globals, career, &job);
        showPerformance(at(personData, kPerformanceValue), -100, 100);
        s.setTip(s.find(s.find(content_, kPerformance), kPerformanceTip), liveText(kPetTexts, kPerformanceLine));
    } else if (pension) {
        const int page = s.find(content_, kRetired);
        const auto guid = static_cast<std::uint32_t>(static_cast<std::uint16_t>(at(personData, kFormerCareerHigh))) << 16 |
                          static_cast<std::uint16_t>(at(personData, kFormerCareerLow));
        // The former job's title goes under "Retired", with its species placeholder as it is in the text.
        const ObjectData former{&code, code.objectType(guid)};
        std::string text = liveText(kJobTexts, kRetiredLine);
        if (former.type != nullptr) {
            const int line = 2 * at(personData, kFormerLevel) - 1 + (at(personData, kGender) == 1 ? 2 * former.value(kLevels, 0) : 0);
            text += "\n" + former.text(kTitles, static_cast<std::size_t>(std::max(line, 0)));
        }
        setText(page, kRetiredText, text);
        showPension(page, personData);
    }
    if (!young) {
        showCommands(petName, commands);
    }
}

void PetJobPage::showCommands(const std::string& petName, const Commands& commands) {
    auto& s = *screen_;
    setText(commandsWindow_, kNeededText, commands.needed.empty() ? liveText(kPetTexts, kNoneNeededLine) : joined(commands.needed));
    const bool none = commands.learned.empty();
    const int list = s.find(commandsWindow_, kCommandList);
    s.setVisible(list, !none);
    s.setVisible(s.find(commandsWindow_, kNoCommandsText), none);
    setText(commandsWindow_, kNoCommandsText, ts2::content::formatted(emptyFormat_, {petName}));
    if (commands.learned == learned_ || list < 0) {
        return;
    }
    learned_ = commands.learned;
    for (const int row : rows_) {
        s.remove(row);
    }
    rows_.clear();
    for (const std::string& name : learned_) {
        const auto id = kFirstRowId + static_cast<std::uint32_t>(rows_.size());
        ts2::ui::Window row{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", id)},
                             {"area", std::format("(0,0,{},{})", list_.width(), kRowHeight)}, {"showcaption", "yes"}, {"font", "OptionsText"},
                             {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(5,6,113)"}, {"align", "left"}},
                            {}};
        const int made = s.addWindows({row}, 0, 0, list);
        s.setText(made, name);
        rows_.push_back(made);
    }
    list_.setRows(rows_);
}

} // namespace app
