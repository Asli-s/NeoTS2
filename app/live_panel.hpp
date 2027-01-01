#pragma once

#include "age_meter.hpp"
#include "aspiration_popup.hpp"
#include "bitmap_glow.hpp"
#include "influence_popup.hpp"
#include "job_panel.hpp"
#include "lta_popup.hpp"
#include "major_popup.hpp"
#include "aspiration_bars.hpp"
#include "mood_meter.hpp"
#include "mood_popup.hpp"
#include "needs_panel.hpp"
#include "popup_fade.hpp"
#include "relationships_panel.hpp"
#include "rewards_panel.hpp"
#include "roommate_panel.hpp"
#include "simology_panel.hpp"
#include "wants_panel.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The live panel's two parts that open and close on their own: wants and fears (the aspiration
// button) and the sub-panel the small buttons pick (needs, relationships, skills and career,
// Simology, or inventory and rewards, which a roommate's satisfaction replaces). The panel's frame
// (caps, tiles, button column, mood meter) is laid out the way the game lays it out for each state.
class LivePanel {
public:
    enum class Sub { None, Needs, Relationships, Job, Simology, Rewards, Roommate };

    // `panel` is the loaded live panel script's root window.
    void attach(ts2::ui::Screen& screen, int panel);

    // Handles a click on one of the panel's own buttons. Returns whether it was one.
    bool clicked(int window);

    // Shows the aspiration button for the selected Sim's Aspiration person data (one flag set).
    void setAspiration(std::int16_t aspiration);
    void setNeeds(const NeedsPanel::Needs& needs) { needs_.show(needs, sub_ == Sub::Needs); }
    // Shows the selected Sim's wants and fears in its want and fear slots.
    // Call it every frame: it also moves on the glow while the wants' frame grows.
    void setWants(const std::vector<WantsPanel::Want>& wants, const std::vector<WantsPanel::Want>& fears, std::size_t wantSlots,
                  std::size_t fearSlots, const WantsPanel::Refill& refill);
    // Shows the selected Sim's mood and aspiration score (person data 0xA0) on the mood meter.
    void setMood(int mood, int aspirationScore) { mood_.show(mood, aspirationScore); }
    // Shows the selected Sim's aspiration score (person data 0xA0), lifetime aspiration happiness
    // (0xD8) and influence (the bar's value at a level 0..4) on the bars beside the portrait.
    void setAspirationBars(int sim, int aspirationScore, int lifetimeHappiness, int influence, int influenceLevel, std::uint64_t nowMs) {
        aspirationBars_.show(sim, aspirationScore, lifetimeHappiness, influence, influenceLevel, nowMs);
    }
    void closePopups() {
        rewards_.close();
        simology_.closeBio();
    }
    // The next Sim counts as another one, even with the same object id.
    void forgetSim() {
        aspirationBars_.forgetSim();
        inventorySim_ = 0;
        growSim_ = -1;
    }
    std::string takeSound() { return aspirationBars_.takeSound(); }
    void setAge(std::uint32_t window, const ts2::content::CollegeMarks& marks, int lived, int length, const ts2::content::AgeTip& tip) {
        age_.showMarks(marks);
        age_.showStage(window, lived, length, tip);
    }
    // Shows a young adult with a major on the college timer instead.
    void setCollegeAge(const AgeMeter::College& college) { age_.showCollege(college); }
    void setVacationDays(const ts2::sim::VacationDays& days, const std::string& tip) { age_.showVacation(days, tip); }
    // Shows the selected Sim's temperature (person data 0x14) on the thermometer. `thresholds` are the
    // global "Temperature Thresholds (Sim's)" constants, from very hot down to cold.
    void setTemperature(int temperature, std::span<const std::int16_t> thresholds);
    // Shows the selected Sim's Simology: its life stage, person data, the hobbies whose Secret Lot
    // it has found, and its neighbor, first name and bio.
    void setSimology(std::int16_t lifeStage, std::span<const std::int16_t> personData, std::span<const std::int16_t> secretLots,
                     const PersonalityPage::Sim& sim) {
        simology_.show(lifeStage, personData, secretLots, sim);
    }
    // Shows the selected Sim's skills and career from its person data.
    void setJob(std::span<const std::int16_t> personData, std::span<const std::int16_t> globals, ts2::sim::CodeSource& code,
                const JobPanel::Friends& friends, const std::optional<std::string>& business, const CollegePage::Sim& college) {
        job_.show(personData, globals, code, friends, business, college);
    }
    void setBadges(std::span<const std::int16_t> personData, const std::vector<ts2::sim::TalentBadge>& badges, const BadgeList::Picture& picture) {
        job_.showBadges(personData, badges, picture);
    }
    // Whether Simology's memories are open, and showing them.
    bool showsMemories() const { return sub_ == Sub::Simology && simology_.showsMemories(); }
    void setMemories(std::vector<MemoriesPage::Memory> memories) { simology_.showMemories(std::move(memories)); }
    // Shows the selected Sim's inventory and rewards.
    void setRewards(const RewardsPanel::Sim& sim) { rewards_.show(sim); }
    std::optional<RewardsPanel::Picked> takeRewardPicked() { return rewards_.takePicked(); }
    bool rewardsInventoryTab() const { return rewards_.inventoryTab(); }
    bool cartTab() const { return sub_ == Sub::Rewards && rewards_.cartTab(); }
    void setInventoryHolding(bool holding) { rewards_.setHolding(holding); }
    void inventoryItemPutDown() { rewards_.itemPutDown(); }
    void inventoryItemSold() { rewards_.itemSold(); }
    bool takeInventoryHandClicked() { return rewards_.takeHandClicked(); }
    bool takeInventoryDeleteClicked() { return rewards_.takeDeleteClicked(); }
    bool takeLifetimeTreeClicked() { return rewards_.takeTreeClicked(); }
    bool takeFamilyTreeClicked() { return relationships_.takeFamilyTreeClicked(); }
    std::optional<bool> takeInventoryHistoryClicked() { return rewards_.takeHistoryClicked(); }
    void setInventoryHistory(bool undo, bool redo) { rewards_.setHistory(undo, redo); }
    RewardsPanel& rewards() { return rewards_; }
    // The sub-panel that is open, and closing it.
    Sub sub() const { return sub_; }
    void closeSub() {
        openSub(Sub::None);
        layout();
    }
    // `flags9E` and `flags54` are the Sim's person data 0x9E and 0x54.
    void setInventoryButton(std::int16_t sim, std::int16_t flags9E, std::int16_t flags54);
    // The roommate's attribute 37.
    void setSatisfaction(int satisfaction) { roommate_.show(satisfaction); }
    // Whether the relationships are open (their list is worth making).
    bool showsRelationships() const { return sub_ == Sub::Relationships; }
    // Shows the selected Sim's relationships. `species` is its person data 0xBA.
    void setRelationships(std::vector<RelationshipsPanel::Person> people, std::int16_t species) {
        relationships_.show(std::move(people), species);
    }
    // Moves the Aspiration Meter and Mood Meter popups on. `make` gives the Aspiration Meter's
    // content when it is about to show.
    void updatePopups(const std::function<AspirationPopup::Content()>& make) {
        aspirationPopup_.update(make);
        moodPopup_.update();
    }
    // Moves the Lifetime Aspiration Meter popup on. `make` gives its content when it is about to show.
    void updateLtaPopup(const std::function<LtaPopup::Content()>& make) { ltaPopup_.update(make); }
    // Moves the Influence Meter popup on. `make` gives its content when it is about to show.
    void updateInfluencePopup(const std::function<InfluencePopup::Content()>& make) { influencePopup_.update(make); }
    // Moves the college page's major popup on. `make` gives its content when it is about to show.
    void updateMajorPopup(const std::function<MajorPopup::Content()>& make) { majorPopup_.update(make); }
    // Moves the popups' fades on. Call it every frame.
    void tickPopups() {
        aspirationPopup_.tick();
        moodPopup_.tick();
        ltaPopup_.tick();
        influencePopup_.tick();
        majorPopup_.tick();
        relationships_.tick();
        rewards_.tick();
        roommate_.tick();
        wants_.tickPopup();
        simology_.tickPopup();
        wantsTileFade_.tick();
        frontCapOpenFade_.tick();
        wantsPopoutFade_.tick();
    }
    // The mouse is at (x, y): a want's or memory's popup closes when it leaves the wants or memories.
    void mouseMoved(int x, int y) {
        aspirationPopup_.mouseAt(x, y);
        moodPopup_.mouseAt(x, y);
        ltaPopup_.mouseAt(x, y);
        influencePopup_.mouseAt(x, y);
        if (wantsOpen_) {
            wants_.mouseAt(x, y);
        } else {
            wants_.hidePopup();
        }
        if (sub_ == Sub::Simology) {
            simology_.mouseMoved(x, y);
        }
        relationships_.mouseAt(x, y);
        needs_.mouseMoved(x, y);
        rewards_.mouseAt(x, y);
        roommate_.mouseAt(x, y);
        majorPopup_.mouseAt(x, y);
    }
    bool takeMementos() { return simology_.takeMementos(); }
    // Simology's bio text box while its popup shows, and the bio as edited since the last call.
    DescriptionBox* textBox() { return simology_.textBox(); }
    std::optional<std::pair<std::int16_t, std::string>> takeBioEdit() { return simology_.takeBioEdit(); }
    // A left press (`down`) or release at (x, y). A release reaches the needs and relationships even
    // while hidden, which ends their drags.
    void mouseButton(int x, int y, bool down) {
        if (sub_ == Sub::Simology) {
            simology_.mouseButton(x, y, down);
        }
        if (sub_ == Sub::Relationships || !down) {
            relationships_.mouseButton(x, y, down);
        }
        if (sub_ == Sub::Needs || !down) {
            needs_.mouseButton(x, y, down);
        }
    }
    void setNeedsDrag(bool on) { needs_.setDrag(on); }
    std::vector<NeedsPanel::Edit> takeNeedEdits() { return needs_.takeEdits(); }
    void setRelationshipMeterDrag(bool on) { relationships_.setMeterDrag(on); }
    std::vector<RelationshipsPanel::MeterEdit> takeRelationshipEdits() { return relationships_.takeMeterEdits(); }
    // The want or fear whose icon `window` is part of, if any.
    std::optional<WantsPanel::SlotRef> wantAt(int window) const { return wantsOpen_ ? wants_.slotOf(window) : std::nullopt; }
    // Refills every want icon on the next setWants.
    void refreshWants() { wants_.refresh(); }

private:
    bool narrowScreen() const;
    void layout();

    ts2::ui::Screen* screen_ = nullptr;
    int panel_ = -1;
    // The aspiration buttons' windows by Aspiration flag, shown or hidden each frame.
    std::array<int, 9> aspirationButtons_{};
    int wantsContent_ = -1, needsContent_ = -1, relationshipsContent_ = -1, jobContent_ = -1, simologyContent_ = -1,
        rewardsContent_ = -1, roommateContent_ = -1;
    std::int16_t inventorySim_ = 0;
    // The first lot opens with the wants and the needs open, as in the game. Later lots keep the
    // panel as it was left.
    bool wantsOpen_ = true;
    // More than 4 want slots need the two-row layouts, which stand taller than the panel's frame.
    // When the selected Sim gains them while the wants are open, a glow fades in over the old frame,
    // the frame turns tall as it fades out, and only then do the wants take the new layout. Selecting
    // a Sim or opening the wants changes the frame at once.
    enum class Grow { Short, GlowIn, GlowOut, Tall };
    Grow grow_ = Grow::Short;
    std::int16_t growSim_ = -1;
    BitmapGlow glow_;
    bool tallWants_ = false;
    void setGrow(Grow grow);
    bool playGlow(bool reverse);
    Sub sub_ = Sub::Needs;
    int thermometerShown_ = -1;  // the thermometer picture shown, -1 until set
    // The wants' background tile, the open front cap, and the tall background that stands in for both.
    // They fade as the frame grows and shrinks. Opening or closing the wants, or another Sim, changes them at once.
    PopupFade wantsTileFade_, frontCapOpenFade_, wantsPopoutFade_;
    void jumpWantsFrame();
    // With the panel's sound when something opens from nothing or closes to nothing.
    void openWants(bool open);
    void openSub(Sub sub);
    NeedsPanel needs_;
    MoodMeter mood_;
    AspirationBars aspirationBars_;
    AspirationPopup aspirationPopup_;
    MoodPopup moodPopup_;
    LtaPopup ltaPopup_;
    InfluencePopup influencePopup_;
    MajorPopup majorPopup_;
    AgeMeter age_;
    WantsPanel wants_;
    SimologyPanel simology_;
    RewardsPanel rewards_;
    RoommatePanel roommate_;
    JobPanel job_;
    RelationshipsPanel relationships_;
};

} // namespace app
