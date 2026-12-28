#pragma once

#include "age_meter.hpp"
#include "behavior_page.hpp"
#include "bio_popup.hpp"
#include "interests_page.hpp"
#include "memories_page.hpp"
#include "mood_meter.hpp"
#include "mood_popup.hpp"
#include "needs_panel.hpp"
#include "pet_job_page.hpp"
#include "popup_fade.hpp"
#include "relationships_panel.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The live panel the game shows for a selected pet (UI script 0xFEED2000): the portrait, the age
// picture by species, the mood meter and four small buttons that open the needs, relationships,
// job and Petology beside them. It has no wants and no aspiration. It opens with no sub-panel and
// remembers the last one apart from the Sims' panel.
class PetPanel {
public:
    enum class Sub { None, Needs, Relationships, Job, Petology };
    static constexpr std::uint32_t kSpectralAge = 0x0AD8A9F0;  // the spectral cat's age picture's window

    // `panel` is the loaded pet panel script's root window.
    void attach(ts2::ui::Screen& screen, int panel);
    // Moves the panel's fades and its Mood Meter popup on. Call it every frame.
    void tick() {
        endCapSubFade_.tick();
        moodPopup_.update();
        moodPopup_.tick();
        relationships_.tick();
        memories_.tickPopup();
        bio_.tick();
        job_.list().tick(milliseconds());
    }
    // The mouse is at (x, y) in screen pixels.
    void mouseMoved(int x, int y) {
        moodPopup_.mouseAt(x, y);
        relationships_.mouseAt(x, y);
        needs_.mouseMoved(x, y);
        bio_.mouseAt(x, y);
        job_.list().mouseMove(x, y);
        if (showsMemories()) {
            memories_.mouseAt(x, y);
        }
    }
    // A left press (`down`) or release at (x, y). A release reaches the needs and relationships even
    // while hidden, which ends their drags.
    void mouseButton(int x, int y, bool down) {
        if (sub_ == Sub::Relationships || !down) {
            relationships_.mouseButton(x, y, down);
        }
        if (sub_ == Sub::Needs || !down) {
            needs_.mouseButton(x, y, down);
        }
        if (sub_ == Sub::Petology || !down) {
            memories_.mouseButton(x, y, down);
        }
        if (!down) {
            job_.list().mouseUp(x, y);
        } else if (sub_ == Sub::Job) {
            job_.list().mouseDown(x, y, milliseconds());
        }
    }
    // A wheel turn at (x, y), down for a `delta` below 0. Returns whether it was over the learned
    // commands' list.
    bool wheel(int x, int y, int delta) { return sub_ == Sub::Job && job_.list().wheel(x, y, delta); }
    void setNeedsDrag(bool on) { needs_.setDrag(on); }
    std::vector<NeedsPanel::Edit> takeNeedEdits() { return needs_.takeEdits(); }
    void setRelationshipMeterDrag(bool on) { relationships_.setMeterDrag(on); }
    std::vector<RelationshipsPanel::MeterEdit> takeRelationshipEdits() { return relationships_.takeMeterEdits(); }

    // Handles a click on one of the panel's own buttons. Returns whether it was one.
    bool clicked(int window);

    void setNeeds(const NeedsPanel::Needs& needs) { needs_.show(needs, sub_ == Sub::Needs); }
    // Shows the pet's mood (-100..100) on the mood meter.
    void setMood(int mood) { mood_.showMood(mood); }
    // Shows the pet's age picture with `lived` of its stage's `length` days gone, and its tooltip.
    void setAge(std::int16_t species, std::int16_t lifeStage, int lived, int length, const ts2::content::AgeTip& tip) {
        age_.showStage(ts2::content::petAgeWindow(species, lifeStage), lived, length, tip);
    }
    // A spectral cat's age picture, which has no bar.
    void setSpectralAge() { age_.showStage(kSpectralAge, 0, 0, ts2::content::kSpectralCatAgeTip); }
    void setJob(std::span<const std::int16_t> personData, std::span<const std::int16_t> globals, ts2::sim::CodeSource& code,
                const std::string& petName, const PetJobPage::Commands& commands) {
        job_.show(personData, globals, code, petName, commands);
    }
    // Shows the five trait bars in `window` for person data 0xC7: two bits a trait, the left end's
    // first, and the middle with neither.
    static void showPersonality(ts2::ui::Screen& screen, int window, std::int16_t personality);
    void setPetology(std::span<const std::int16_t> personData, BioPopup::Content bio);
    void closeBio() { bio_.close(); }
    DescriptionBox* textBox() { return bio_.textBox(); }
    std::optional<std::pair<std::int16_t, std::string>> takeBioEdit() { return bio_.takeEdit(); }
    void setBehaviors(const std::vector<BehaviorPage::Behavior>& behaviors, const std::string& petName, const BehaviorPage::Picture& picture) {
        behaviors_.show(behaviors, petName, picture);
    }
    void setMemories(std::vector<MemoriesPage::Memory> memories) { memories_.show(std::move(memories)); }
    bool showsBehaviors() const { return sub_ == Sub::Petology && tab_ == 3; }
    bool showsMemories() const { return sub_ == Sub::Petology && tab_ == 4; }
    Sub sub() const { return sub_; }
    // Whether the relationships are open (their list is worth making).
    bool showsRelationships() const { return sub_ == Sub::Relationships; }
    // Shows the pet's relationships. `species` is its person data 0xBA.
    void setRelationships(std::vector<RelationshipsPanel::Person> people, std::int16_t species) {
        relationships_.show(std::move(people), species);
    }
    bool takeFamilyTreeClicked() { return relationships_.takeFamilyTreeClicked(); }

private:
    void layout();
    void selectTab(int tab);
    static std::uint64_t milliseconds();

    ts2::ui::Screen* screen_ = nullptr;
    int panel_ = -1;
    // The end cap shown with a sub-panel open. Its script turns fade effects on, so it fades in and out.
    PopupFade endCapSubFade_;
    MoodPopup moodPopup_;
    // The sub-panels' contents, by Sub after None.
    std::array<int, 4> contents_{-1, -1, -1, -1};
    Sub sub_ = Sub::None;
    int tab_ = 1;      // Petology's: 1 personality, 2 interests, 3 learned behaviors, 4 memories
    int zodiac_ = -1;  // the sign Petology shows
    NeedsPanel needs_;
    MoodMeter mood_;
    AgeMeter age_;
    RelationshipsPanel relationships_;
    PetJobPage job_;
    BehaviorPage behaviors_;
    InterestsPage interests_;
    MemoriesPage memories_;
    BioPopup bio_;
    BioPopup::Content bioContent_;
};

} // namespace app
