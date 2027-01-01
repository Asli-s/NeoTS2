#include "hire_dialog.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "dialog_fills.hpp"
#include "names.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kHireScript = 0xABBA4000, kOfferScript = 0xABBA9500, kImages = 0x499DB772;
constexpr std::uint32_t kName = 0x1000, kWage = 0x1001, kJob = 0x1002, kOk = 0xAAAA, kCancel = 0xBBBB;
constexpr std::uint32_t kList = 0x7000, kLeft = 0x30C646EE, kHire = 0x3001, kRemove = 0x3002;
constexpr std::uint32_t kPortraitFrame = 0x9000, kPortrait = 0x9002, kPortraitShape = 0xABBA7410;
constexpr std::uint32_t kBadges = 0x2000, kBadgeScript = 0xABBA4004, kNoBadges = 0xB0A441DA;
// A skill's bar has the skill's person data field in its id.
constexpr std::uint32_t kHireSkills = 0x50983300, kOfferSkills = 0xA6, kFirstSkillBar = 0x50983300, kSkillFill = 3, kSkillPicture = 0xAB201945;
constexpr int kSkillSteps = 10;
constexpr ListBoxRows::BarImages kBar{kImages, 0xA9591035, 0xA9591040};
constexpr std::uint32_t kHiredMark = 0xABBA8190;
constexpr int kRowHeight = 20, kMarkGutter = 5;
constexpr std::uint32_t kFirstRowId = 0x00C59000;  // window id, leakcheck: ok
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1},
    kHiredRowColor{173 / 255.0f, 188 / 255.0f, 254 / 255.0f, 1};
constexpr std::uint32_t kLiveText = 0x7F96C284, kUiText = 0x7FA7DC7C;
constexpr std::uint32_t kSomeHaveJobs = 0x00D8002C, kOneHasJob = 0x00D8002D;  // string ids, leakcheck: ok
constexpr std::uint32_t kYesText = 0x008E0003, kNoText = 0x008E0004;          // string ids, leakcheck: ok
constexpr std::uint32_t kYes = 1, kNo = 2;

int openInMiddle(ts2::ui::Screen& screen, int width, int height, std::uint32_t script) {
    const int root = screen.load(kScripts, script, 0, 0);
    if (root >= 0) {
        paintFills(screen, root, kScripts, script);
        screen.move(root, (width - screen.width(root)) / 2, (height - screen.height(root)) / 2);
        screen.raise(root);
    }
    return root;
}

} // namespace

void ApplicantSheet::attach(ts2::ui::Screen& screen, int root, std::uint32_t skills) {
    const int panel = screen.find(root, skills);
    for (std::size_t i = 0; i < skills_.size(); ++i) {
        const int bar = screen.find(panel, kFirstSkillBar + static_cast<std::uint32_t>(Applicant::kSkills[i]));
        skills_[i] = MeterBar(screen, screen.find(bar, kSkillFill), kSkillPicture, false);
    }
    badges_.attach(screen, screen.find(root, kBadges), kBadgeScript);
}

void ApplicantSheet::showSkills(const Applicant* applicant) {
    for (std::size_t i = 0; i < skills_.size(); ++i) {
        skills_[i].show(applicant != nullptr ? applicant->skills[i] : 0, kSkillSteps);
    }
}

void ApplicantSheet::showBadges(const Applicant* applicant, const BadgeList::Picture& picture) {
    static const std::vector<ts2::sim::TalentBadge> kNone;
    badges_.show(applicant != nullptr ? applicant->badges : kNone, picture);
}

bool HireDialog::open(ts2::ui::Screen& screen, int width, int height, std::vector<Applicant> applicants, int most, Portrait portrait,
                      BadgeList::Picture badge) {
    close(screen);
    const int modalBefore = screen.modal();
    root_ = openInMiddle(screen, width, height, kHireScript);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = modalBefore;
    most_ = most;
    applicants_ = std::move(applicants);
    portraitOf_ = std::move(portrait);
    badgePicture_ = std::move(badge);
    std::ranges::stable_sort(applicants_, [](const Applicant& a, const Applicant& b) { return compareNames(a.name, b.name) < 0; });
    const auto format = [&](std::uint32_t id) { return screen.text(screen.find(root_, id)); };
    wageFormat_ = format(kWage);
    jobFormat_ = format(kJob);
    leftFormat_ = format(kLeft);
    noBadgesFormat_ = format(kNoBadges);
    sheet_.attach(screen, root_, kHireSkills);
    addRows(screen);
    showPicked(screen);
    screen.setModal(root_);
    return true;
}

void HireDialog::addRows(ts2::ui::Screen& screen) {
    const int list = screen.find(root_, kList);
    list_.attach(screen, list, kRowHeight, kBar);
    const auto mark = screen.data().image(kImages, kHiredMark).value_or(ts2::tga::Pixels{});
    const int markW = static_cast<int>(mark.width), markH = static_cast<int>(mark.height), markY = (kRowHeight - markH) / 2;
    for (std::size_t i = 0; i < applicants_.size(); ++i) {
        const int row = screen.addWindows({{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", kFirstRowId + i)},
                                             {"area", std::format("(0,0,{},{})", list_.width(), kRowHeight)}, {"showcaption", "yes"},
                                             {"font", "PhoneBooksListBox"}, {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(204,214,255)"},
                                             {"gutters", std::format("({},0,0,0)", markW + kMarkGutter)}, {"align", "left"}},
                                            {}}},
                                          0, 0, list);
        screen.setText(row, applicants_[i].name);
        const int picture = screen.addWindows({{{{"iid", "IGZWinBMP"}, {"area", std::format("(0,{},{},{})", markY, markW, markY + markH)}}, {}}}, 0, 0, row);
        screen.setImage(picture, mark);
        screen.setPassive(picture);
        rows_.push_back(row);
        marks_.push_back(picture);
    }
    list_.setRows(rows_);
}

void HireDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    ask_.close(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    *this = {};
}

bool HireDialog::hired(std::size_t applicant) const { return std::ranges::find(hired_, applicant) != hired_.end(); }

void HireDialog::showPicked(ts2::ui::Screen& screen) {
    const Applicant* sim = picked();
    const auto show = [&](std::uint32_t id, const std::string& text) { screen.setText(screen.find(root_, id), text); };
    show(kName, sim != nullptr ? sim->name : std::string{});
    show(kWage, sim != nullptr ? ts2::content::formatted(wageFormat_, {ts2::content::moneyText(sim->wage)}) : std::string{});
    show(kJob, sim != nullptr ? ts2::content::formatted(jobFormat_, {sim->job}) : std::string{});
    show(kNoBadges, sim != nullptr ? ts2::content::formatted(noBadgesFormat_, {sim->name}) : std::string{});
    screen.setVisible(screen.find(root_, kNoBadges), sim != nullptr && sim->badges.empty());
    sheet_.showSkills(sim);
    sheet_.showBadges(sim, badgePicture_);
    showPortrait(screen);
    showHired(screen);
}

void HireDialog::showHired(ts2::ui::Screen& screen) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        screen.setTextColor(rows_[i], i == picked_ ? kPickedRowColor : hired(i) ? kHiredRowColor : kRowColor);
        screen.setVisible(marks_[i], hired(i));
    }
    const int left = most_ - static_cast<int>(hired_.size());
    screen.setText(screen.find(root_, kLeft), ts2::content::formatted(leftFormat_, {std::to_string(left)}));
    const int hire = screen.find(root_, kHire);
    screen.setVisible(hire, !hired(picked_));
    screen.setVisible(screen.find(root_, kRemove), hired(picked_));
    // What the original's button does with nobody left to hire is not known yet.
    screen.setEnabled(hire, left > 0 && picked() != nullptr);
}

void HireDialog::showPortrait(ts2::ui::Screen& screen) {
    portrait_ = picked() != nullptr ? portraitOf_(picked()->neighbor) : nullptr;
    const int frame = screen.find(root_, kPortraitFrame);
    screen.setVisible(frame, portrait_ != nullptr);
    if (portrait_ != nullptr) {
        const ts2::tga::Pixels shape = screen.data().image(kImages, kPortraitShape).value_or(ts2::tga::Pixels{});
        screen.setImage(screen.find(frame, kPortrait),
                        shape.width > 0 ? ts2::content::fadedToShape(ts2::content::scaled(*portrait_, shape.width, shape.height), shape) : *portrait_);
    }
}

bool HireDialog::askAboutJobs(ts2::ui::Screen& screen) {
    const auto employed = [&](std::size_t i) { return applicants_[i].employed; };
    const auto count = std::ranges::count_if(hired_, employed);
    if (count == 0) {
        return false;
    }
    auto& data = screen.data();
    const std::string text = count == 1 ? ts2::content::formatted(data.text(kLiveText, kOneHasJob), {applicants_[*std::ranges::find_if(hired_, employed)].name})
                                        : data.text(kLiveText, kSomeHaveJobs);
    ask_.open(screen, screen.size()[0], screen.size()[1], {}, text, {{kYes, data.text(kUiText, kYesText)}, {kNo, data.text(kUiText, kNoText)}});
    return true;
}

bool HireDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<std::vector<std::int16_t>>& answer) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    const auto accept = [&] {
        answer.emplace();
        for (const std::size_t i : hired_) {
            answer->push_back(applicants_[i].neighbor);
        }
        return true;
    };
    if (ask_.isOpen()) {
        const auto button = ask_.clicked(screen, window);
        if (button) {
            ask_.close(screen);
        }
        return button == kYes && accept();
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk) {
        return !askAboutJobs(screen) && accept();
    }
    if (id == kCancel) {
        answer.reset();
        return true;
    }
    if (id == kHire && picked() != nullptr && !hired(picked_) && static_cast<int>(hired_.size()) < most_) {
        hired_.push_back(picked_);
        showHired(screen);
    } else if (id == kRemove) {
        std::erase(hired_, picked_);
        showHired(screen);
    } else if (const auto row = std::ranges::find(rows_, window); row != rows_.end()) {
        const auto index = static_cast<std::size_t>(row - rows_.begin());
        list_.playerPicked(index != picked_);
        picked_ = index;
        showPicked(screen);
    } else {
        sheet_.clicked(window);
    }
    return false;
}

bool HireDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    if (root_ < 0 || ask_.isOpen() || screen.find(root_, kList) < 0) {
        return false;
    }
    switch (e.type) {
    case Type::MouseDown: return e.button == ts2::platform::MouseButton::Left && list_.mouseDown(x, y, ts2::platform::ticksNs() / 1'000'000);
    case Type::MouseMotion: list_.mouseMove(x, y); return list_.holdsMouse();
    case Type::MouseUp: {
        const bool held = list_.holdsMouse();
        list_.mouseUp(x, y);
        return held;
    }
    case Type::MouseWheel: return e.wheel != 0 && list_.wheel(x, y, e.wheel < 0 ? -1 : 1);
    default: return false;
    }
}

void HireDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (root_ < 0) {
        return;
    }
    list_.tick(ms);
    sheet_.showBadges(picked(), badgePicture_);
    if (picked() != nullptr && portraitOf_(picked()->neighbor) != portrait_) {
        showPortrait(screen);
    }
}

bool JobOfferDialog::open(ts2::ui::Screen& screen, int width, int height, Applicant applicant, BadgeList::Picture badge) {
    close(screen);
    const int modalBefore = screen.modal();
    root_ = openInMiddle(screen, width, height, kOfferScript);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = modalBefore;
    applicant_ = std::move(applicant);
    badgePicture_ = std::move(badge);
    screen.setText(screen.find(root_, kName), applicant_.name);
    screen.setText(screen.find(root_, kWage), ts2::content::moneyText(applicant_.wage));
    screen.setText(screen.find(root_, kJob), applicant_.job);
    sheet_.attach(screen, root_, kOfferSkills);
    sheet_.showSkills(&applicant_);
    tick();
    screen.setModal(root_);
    return true;
}

void JobOfferDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    *this = {};
}

std::optional<bool> JobOfferDialog::clicked(const ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk || id == kCancel) {
        return id == kOk;
    }
    sheet_.clicked(window);
    return std::nullopt;
}

void JobOfferDialog::tick() {
    if (root_ >= 0) {
        sheet_.showBadges(&applicant_, badgePicture_);
    }
}

} // namespace app
