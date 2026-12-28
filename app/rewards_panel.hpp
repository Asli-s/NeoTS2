#pragma once

#include "formats/tga.hpp"
#include "popup_fade.hpp"
#include "popup_layout.hpp"
#include "reward_popup.hpp"
#include "stack_popup.hpp"
#include "ui/screen.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <string>
#include <vector>

namespace app {

// The live panel's inventory and rewards sub-panel (UI script 0x49064800). Its tabs are career
// rewards, aspiration rewards, the Sim's inventory and the shopping cart. The tab stays chosen
// between openings and goes back to the inventory when the Sim can't use it. Each tab has its own
// background, wider while the wants are open, and the inventory's taller when it is expanded.
class RewardsPanel {
public:
    // A thumbnail: an object's picture, how many are stacked in it, whether it can be had, its
    // price in aspiration points (0: none) and, for career rewards, the career's icon.
    struct Item {
        const ts2::tga::Pixels* picture = nullptr;
        int count = 1;
        bool enabled = true;
        int price = 0;
        const ts2::tga::Pixels* icon = nullptr;
        std::uint32_t guid = 0;  // the object's type
        std::string name;        // its hover text, unless it has a price
        bool operator==(const Item&) const = default;
    };
    // What the panel shows of the selected Sim.
    struct Sim {
        std::int16_t id = 0;
        std::int16_t aspiration = 0;  // its aspiration flag (person data 0x2E, as the aspiration meter reads it)
        bool careerTab = false;       // teens, adults and elders
        bool aspirationTab = false;   // everyone but babies
        bool canBuild = true;
        bool cartTab = false;
        std::vector<Item> inventory, cart;
        int points = 0;               // aspiration reward points
        std::vector<Item> aspirationRewards, careerRewards;
        // With Free Time: whether the lifetime aspiration tree is shown, and whether it has levels to spend.
        bool lifetimeTree = false, lifetimeLevels = false;
        bool operator==(const Sim&) const = default;
    };

    // `content` is the loaded panel script's root window.
    void attach(ts2::ui::Screen& screen, int content);
    // Handles a click on one of the panel's own windows. Returns whether it was one.
    bool clicked(int window);
    enum class From { Inventory, Aspiration, Career, Cart };
    struct Picked {
        From from = From::Inventory;
        std::uint32_t guid = 0;
        int slot = -1;  // the thumbnail's window
        int count = 1;  // how many are stacked in it
        bool canHave = true;
        bool handedOver = false;
        std::optional<std::size_t> stackPlace;
    };
    std::optional<Picked> takePicked() { return std::exchange(picked_, std::nullopt); }
    // Whether the hand holds the object made from the picked thumbnail. While it does, the thumbnail
    // shows selected and the hand button is released. Once it doesn't, the hand button is pressed
    // again and no thumbnail is selected, as the game does when its hand empties.
    void setHolding(bool holding);
    void itemPutDown() { next_ = selectedList_ == &inventory_ ? selected_ : -1; }
    void itemSold() { next_ = -1; }
    // The hand button was clicked, taken once. It gives back the empty hand, as Escape does.
    bool takeHandClicked() { return std::exchange(handClicked_, false); }
    // The inventory list's Delete button was clicked with an item selected, taken once. It does what
    // the Delete key does to what the hand holds.
    bool takeDeleteClicked() { return std::exchange(deleteClicked_, false); }
    std::optional<std::size_t> takeCartRemoved() { return std::exchange(cartRemoved_, std::nullopt); }
    void selectNone();
    // The lifetime aspiration tree button was clicked, taken once.
    bool takeTreeClicked() { return std::exchange(treeClicked_, false); }
    // The undo (false) or redo (true) arrow was clicked, taken once.
    std::optional<bool> takeHistoryClicked() { return std::exchange(historyClicked_, std::nullopt); }
    // Whether the history has a change to undo and one to redo, for the arrows.
    void setHistory(bool undo, bool redo);
    bool inventoryTab() const { return tab_ == kInventory; }
    bool cartTab() const { return tab_ == kCart; }
    bool takeTabChanged() { return std::exchange(tabChanged_, false); }
    // The inventory tab's offer to take the object the hand holds, in place of the list: its name
    // over the line telling how, and its picture. Another tab hides it too.
    void showAdd(const std::string& name, const ts2::tga::Pixels* picture);
    void hideAdd();
    bool adding() const { return adding_; }
    bool takeAddClicked() { return std::exchange(addClicked_, false); }
    // The popup of an inventory item (UI script 0x49064817): its name with its worth, its
    // description, the name of the Sim who gave it (empty for none) and its picture.
    struct ItemPopup {
        std::string name, text, giver;
        std::optional<ts2::tga::Pixels> picture;  // a copy, as a drawn picture can replace the cached one
    };
    // Opens the popup over the shown list once the mouse has stayed 0.5 s on its thumbnail `slot`, as
    // the game does after a click on an item. It hides when the mouse leaves the list or
    // the list hides.
    void startItemPopup(ItemPopup item, int slot);
    void startRewardPopup(RewardPopup::Item item, int slot);
    bool describesReward() const { return rewardItem_ && (itemWaiting_ || reward_.shown()); }
    bool takeRewardColourPicked() { return reward_.takeColourPicked(); }
    std::vector<std::size_t> rewardColours() const { return reward_.chosenColours(); }
    void showRewardPictures(const std::vector<SwatchStrip::Choices>& strips);
    void startStackPopup(StackPopup::Item item, std::uint32_t guid, std::size_t count, std::size_t place, int slot);
    void showStackItem(const StackPopup::Item& item, std::size_t place) { stack_.showItem(item, place); }
    void refillStackPopup(StackPopup::Item item, std::uint32_t guid, std::size_t count);
    void hideItemPopup();
    void close();
    void selectStack();
    void mouseAt(int x, int y);
    // Moves the popup on. Call it every frame.
    void tick();
    // The wants panel is open: the backgrounds are the wider ones.
    void setMaximized(bool maximized);
    void show(const Sim& sim);

private:
    enum Tab { kCareer = 1, kAspiration = 2, kInventory = 3, kCart = 4 };

    // A paged list of thumbnails. The inventory's has a collapsed and an expanded half.
    struct List {
        int group = -1;
        int halves[2] = {-1, -1};   // the second is -1 for lists that don't expand
        std::vector<int> slots[2];  // the thumbnail windows made in each half's area
        std::vector<Item> shown[2];  // what each of them shows
        int page = 0;
        bool expanded = false;
        ts2::tga::Pixels enabledMask, disabledMask;  // the pictures' shapes
    };

    void makeList(List& list, std::uint32_t group, bool expands, std::uint32_t thumbnailScript, std::uint32_t enabledMask,
                  std::uint32_t disabledMask);
    bool listClicked(List& list, int window);
    List& openList();
    int deleteButton(const List& list, std::size_t half) const;
    void fillItemPopup();
    std::optional<StackPopup::Anchor> popupAnchor() const;
    bool listShown() const;
    void selectTab(int tab);
    bool available(int tab) const;
    void layout();
    void layoutList(List& list, const std::vector<Item>& items);
    void showItem(const List& list, int slot, const Item& item, Item& shown);

    ts2::ui::Screen* screen_ = nullptr;
    int content_ = -1;
    int tab_ = kInventory;
    bool maximized_ = false;
    Sim sim_;
    List inventory_, aspiration_, career_, cart_;
    bool tabChanged_ = false;
    std::optional<std::size_t> cartRemoved_;
    std::optional<Picked> picked_;
    // The list and item index of the thumbnail picked into the hand, if any.
    const List* selectedList_ = nullptr;
    int selected_ = -1;
    int next_ = -1;
    bool cannotHave_ = false;
    bool holding_ = false, handClicked_ = false, deleteClicked_ = false, treeClicked_ = false;
    std::optional<bool> historyClicked_;
    bool adding_ = false, addClicked_ = false;
    std::string addTemplate_;  // the offer's text, its "%s" the object's name
    // The item popup, the list and thumbnail it waits on and since when.
    int itemPopup_ = -1, itemSlot_ = -1;
    const List* itemList_ = nullptr;
    ItemPopup item_;
    bool itemWaiting_ = false;
    std::chrono::steady_clock::time_point itemSince_;
    PopupMeasures itemMeasures_;
    int itemLeastHeight_ = 0;
    PopupFade itemFade_;
    RewardPopup reward_;
    std::optional<RewardPopup::Item> rewardItem_;
    StackPopup stack_;
    StackPopup::Item stackItem_;
    std::size_t stackCount_ = 0, stackPlace_ = 0;
    std::uint32_t stackGuid_ = 0;
    int mouseX_ = 0, mouseY_ = 0;
};

} // namespace app
