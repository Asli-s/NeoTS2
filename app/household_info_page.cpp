#include "household_info_page.hpp"

#include "aspiration_names.hpp"
#include "content/ui_meters.hpp"

#include <random>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kHousehold = 0xc006, kLot = 0xc007, kWorth = 0xc008, kBio = 0xc009, kPackageLot = 0xc00b, kRenameLot = 0xcfff;
constexpr std::size_t kBioCharacters = 1000;
constexpr std::uint32_t kDetails = 0xc100, kFirstTab = 0xc101, kFirstHolder = 0xc111, kPicture = 1, kSimName = 0xc110, kLevelName = 0xc120;
constexpr std::uint32_t kMeter = 0xc200, kMeterFill = 3, kAspirationTip = 0xc299;
constexpr std::uint32_t kImages = 0x499DB772, kMeterFillPicture = 0x0DDD0100, kMeterGradientPicture = 0x0DDD0160;
constexpr std::pair<int, std::uint32_t> kAspirationPictures[] = {
    {1, 0xc206}, {2, 0xc201}, {4, 0xc203}, {0x10, 0xc205}, {0x20, 0xc204}, {0x40, 0xc202}, {0x80, 0xc207}, {0x100, 0xc208}};

} // namespace

void HouseholdInfoPage::attach(ts2::ui::Screen& screen, int layout, std::function<void(std::uint32_t, std::int16_t)> given) {
    screen_ = &screen;
    given_ = std::move(given);
    layout_ = layout;
    details_ = screen.find(layout, kDetails);
    meterFill_ = screen.find(screen.find(layout, kMeter), kMeterFill);
    meterPicture_ = screen.data().image(kImages, kMeterFillPicture).value_or(ts2::tga::Pixels{});
    meterGradient_ = screen.data().image(kImages, kMeterGradientPicture).value_or(ts2::tga::Pixels{});
    // The script has two bio boxes, for a college and for other neighborhoods.
    int bio = -1;
    for (const int window : screen.children(layout)) {
        if (screen.id(window) == kBio && screen.visible(window)) {
            bio = window;
        }
    }
    noBio_ = bio >= 0 ? screen.text(bio) : std::string{};
    bio_.attach(screen, bio, kBioCharacters);
    bio_.takeLineBreaks(true);
    // A tab's picture is empty over the portrait, where a click chooses the Sim too.
    for (std::uint32_t k = 0; k < kMostCardSims; ++k) {
        screen.setSeeThrough(screen.find(details_, kFirstTab + k), false);
    }
    sims_.clear();
    chosen_ = 0;
}

void HouseholdInfoPage::show(const Contents& contents, const std::vector<CardSim>& sims) {
    if (layout_ < 0) {
        return;
    }
    screen_->setVisible(layout_, true);
    for (const auto& [id, text] : {std::pair{kHousehold, &contents.household}, std::pair{kLot, &contents.lot}}) {
        const int window = screen_->find(layout_, id);
        screen_->setText(window, *text);
        screen_->fitText(window, "...");
    }
    screen_->setText(screen_->find(layout_, kWorth), contents.worth);
    bio_.setText(*screen_, contents.bio.empty() ? noBio_ : contents.bio);
    // The Info button stays pressed in while its page shows.
    const int house = screen_->find(layout_, kBackToHouse), apartments = screen_->find(layout_, kBackToApartments);
    screen_->setVisible(house, !contents.apartment);
    screen_->setChecked(house, !contents.apartment);
    screen_->setVisible(apartments, contents.apartment);
    screen_->setChecked(apartments, contents.apartment);
    screen_->setVisible(screen_->find(layout_, kPackageLot), !contents.apartment);
    screen_->setVisible(screen_->find(layout_, kRenameLot), !contents.apartment);
    chosen_ = 0;
    setSims(sims);
}

void HouseholdInfoPage::setSims(const std::vector<CardSim>& sims) {
    sims_ = sims;
    if (sims_.size() > kMostCardSims) {
        sims_.resize(kMostCardSims);
    }
    showTabs();
    showChosen();
}

bool HouseholdInfoPage::clicked(std::uint32_t id) {
    if (id < kFirstTab || id >= kFirstTab + kMostCardSims) {
        return false;
    }
    if (id - kFirstTab < sims_.size()) {
        chosen_ = id - kFirstTab;
        showTabs();
        showChosen();
    }
    return true;
}

void HouseholdInfoPage::showTabs() {
    for (std::uint32_t k = 0; k < kMostCardSims; ++k) {
        const int tab = screen_->find(details_, kFirstTab + k), holder = screen_->find(details_, kFirstHolder + k);
        const bool used = k < sims_.size();
        screen_->setEnabled(tab, used);
        screen_->setChecked(tab, used && k == chosen_);
        screen_->setTip(tab, used ? sims_[k].name : std::string{});
        screen_->setVisible(holder, used);
        const int picture = screen_->find(holder, kPicture);
        const bool drawn = used && sims_[k].portrait.width > 0;
        screen_->setVisible(picture, drawn);
        if (drawn) {
            screen_->setImage(picture, sims_[k].portrait);
        }
    }
}

void HouseholdInfoPage::giveAspiration() {
    if (chosen_ >= sims_.size()) {
        return;
    }
    CardSim& sim = sims_[chosen_];
    if (sim.pet || sim.aspiration != 0 || sim.guid == 0) {
        return;
    }
    // Flag 8 has no picture, but the game picks it too.
    std::random_device random;
    sim.aspiration = static_cast<std::int16_t>(1 << std::uniform_int_distribution<int>(0, 8)(random));
    if (given_) {
        given_(sim.guid, sim.aspiration);
    }
}

void HouseholdInfoPage::showChosen() {
    giveAspiration();
    // A household whose Sims aren't known shows none of the script's example texts.
    const CardSim none;
    const bool known = chosen_ < sims_.size();
    const CardSim& sim = known ? sims_[chosen_] : none;
    const bool human = known && !sim.pet;
    const auto text = [&](std::uint32_t line) { return line != 0 ? screen_->data().text(kAspirationTextGroup, line) : std::string{}; };
    screen_->setText(screen_->find(details_, kSimName), sim.name);
    for (const auto& [aspiration, window] : kAspirationPictures) {
        screen_->setVisible(screen_->find(details_, window), human && sim.aspiration == aspiration);
    }
    screen_->setTip(screen_->find(details_, kAspirationTip), human ? text(aspirationName(sim.aspiration)) : std::string{});
    const int level = screen_->find(details_, kLevelName);
    screen_->setVisible(level, human);
    screen_->setText(level, human ? text(aspirationLevelName(sim.lifeStage, sim.woman, sim.aspiration, sim.level)) : std::string{});
    // Pets and babies have no aspiration meter.
    constexpr std::int16_t kToddler = 2;
    const bool metered = human && sim.lifeStage >= kToddler;
    screen_->setVisible(screen_->find(details_, kMeter), metered);
    if (metered && meterFill_ >= 0 && meterGradient_.width > 0) {
        const int column = ts2::content::meterRow(sim.meter, -100, 100, static_cast<int>(meterGradient_.width));
        screen_->setImage(meterFill_, ts2::content::paintColumns(meterPicture_, meterGradient_, column));
    }
}

} // namespace app
