#pragma once

#include "badge_list.hpp"
#include "dialog_box.hpp"
#include "list_box_rows.hpp"
#include "meter_bar.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace app {

// A Sim who could work for a business.
struct Applicant {
    // The person data of each skill shown: cooking, mechanical, charisma, body, logic, creativity, cleaning.
    static constexpr std::array<std::size_t, 7> kSkills{0x0A, 0x0C, 0x0B, 0x11, 0x12, 0x0F, 0x09};
    std::int16_t neighbor = 0;
    std::string name, job;
    std::int32_t wage = 0;
    bool employed = false;  // in a career or at a Sim's business
    std::array<std::int16_t, kSkills.size()> skills{};
    std::vector<ts2::sim::TalentBadge> badges;
};

// The talent badges and skills both hiring windows show.
class ApplicantSheet {
public:
    // `skills` is the id of the window with the skill bars.
    void attach(ts2::ui::Screen& screen, int root, std::uint32_t skills);
    void showSkills(const Applicant* applicant);
    // Call it every frame, as a page turned shows then.
    void showBadges(const Applicant* applicant, const BadgeList::Picture& picture);
    // True when `window` is one of the badge list's page buttons.
    bool clicked(int window) { return badges_.clicked(window); }

private:
    std::array<MeterBar, Applicant::kSkills.size()> skills_;
    BadgeList badges_;
};

// "Sims Available for Hire" (UI script 0xABBA4000): a list of Sims with the picked one's portrait, job,
// wage, badges and skills. Those hired are marked in the list until OK.
class HireDialog {
public:
    using Portrait = std::function<const ts2::tga::Pixels*(std::int16_t)>;  // a neighbor's, null while loading

    // `most` is how many can be hired. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, std::vector<Applicant> applicants, int most, Portrait portrait,
              BadgeList::Picture badge);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    // True when the window is answered. `answer` is then the Sims hired in that order, or nothing for
    // Cancel. OK asks first when some of them have a job already.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<std::vector<std::int16_t>>& answer);
    // True when the list took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

private:
    const Applicant* picked() const { return picked_ < applicants_.size() ? &applicants_[picked_] : nullptr; }
    bool hired(std::size_t applicant) const;
    void addRows(ts2::ui::Screen& screen);
    void showPicked(ts2::ui::Screen& screen);
    void showHired(ts2::ui::Screen& screen);
    void showPortrait(ts2::ui::Screen& screen);
    // Asks about those hired who have a job. False when none has.
    bool askAboutJobs(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1, width_ = 0, height_ = 0;
    std::vector<Applicant> applicants_;
    Portrait portraitOf_;
    BadgeList::Picture badgePicture_;
    ApplicantSheet sheet_;
    ListBoxRows list_;
    std::vector<int> rows_, marks_;
    std::vector<std::size_t> hired_;  // by applicant, in the order they were hired
    std::size_t picked_ = 0;
    int most_ = 0;
    std::string wageFormat_, jobFormat_, leftFormat_, noBadgesFormat_;
    const ts2::tga::Pixels* portrait_ = nullptr;
    DialogBox ask_;
};

// "Would you like to hire?" (UI script 0xABBA9500), about one Sim who was offered a job in person.
class JobOfferDialog {
public:
    bool open(ts2::ui::Screen& screen, int width, int height, Applicant applicant, BadgeList::Picture badge);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // True for OK, false for Cancel, nothing for any other click.
    std::optional<bool> clicked(const ts2::ui::Screen& screen, int window);
    void tick();

private:
    int root_ = -1, modalBefore_ = -1;
    Applicant applicant_;
    BadgeList::Picture badgePicture_;
    ApplicantSheet sheet_;
};

} // namespace app
