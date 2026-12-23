#pragma once

#include "formats/dbpf.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::content {

// Sims gift codes (Pets): the collars, fur colours and markings a working pet unlocks when it is
// promoted. Each comes with a code that unlocks the same reward for another player.

// A code's reward and the name its giver put on it.
struct GiftCode {
    int reward = 0;
    std::string name;
};

inline constexpr std::size_t kGiftCodeLength = 19, kGiftNameLength = 8;

// The code for a reward from 0 to 50, empty for another number. Only the name's first 8 characters are
// kept, and a character the codes don't know becomes a 1.
std::string makeGiftCode(int reward, std::string_view name);
// What a code stands for, or nullopt when it isn't one. Spaces around it don't matter, letter case does.
std::optional<GiftCode> readGiftCode(std::string_view code);
// Whether a code can carry every one of the first 8 characters of a name.
bool giftNameFits(std::string_view name);

struct GiftReward {
    int id = 0;
    std::uint32_t textGroup = 0;
    std::uint16_t textSet = 0, textNumber = 0;  // its name in the string tables
    std::vector<std::string> families;          // the part families it unlocks, as 32 hex digits
    std::vector<dbpf::ResourceKey> parts;       // the single parts it unlocks
    std::uint32_t icon = 0;
    bool neverRandom = false;  // only a code unlocks it
};

// The rewards and the catalog collections that keep their parts from players: each locked collection
// with the one its parts move to when they are unlocked.
struct GiftRewardList {
    std::vector<std::pair<dbpf::ResourceKey, dbpf::ResourceKey>> collections;
    std::vector<GiftReward> rewards;
};
inline constexpr std::uint32_t kGiftRewardsType = 0x7181C501, kGiftRewardsGroup = 0xF19C3E5B, kGiftRewardsInstance = 0x319C0FCC;
GiftRewardList parseGiftRewards(std::string_view xml);

// The save folder's file of locked parts and unlocked codes.
std::filesystem::path giftRewardsFile(const std::filesystem::path& userFolder);
// Its string table that lists the codes unlocked so far, one a text.
inline constexpr std::uint32_t kGiftCodesInstance = 0x6F37;

// The rewards a player has. Changes are written to the save folder's file at once, as in the game.
class GiftRewards {
public:
    struct State {
        GiftReward reward;
        bool unlocked = false;
        std::string name;  // the name its code carries, often empty
        bool toFile = false;  // its parts still have to be put with those players are offered
    };

    GiftRewards() = default;
    // `parts` is the package that holds the parts and so their families, `file` the save folder's own. The codes
    // already unlocked are read from the file. Nothing is written without `writes` or when the file is missing.
    GiftRewards(GiftRewardList list, std::filesystem::path parts, std::filesystem::path file, bool writes);

    const std::vector<State>& states() const { return states_; }
    // The rewards still locked, those only a code unlocks among them.
    int lockedCount() const;
    // Unlocks one of the locked rewards that pets can earn, picked by `below`, which gives a number from 0 up to
    // but not including its argument. The reward's id, -1 when none is left.
    int unlockRandom(const std::function<std::uint32_t(std::uint32_t)>& below);
    // Unlocks a code's reward under the code's name. A reward the player has takes the new name. False for a wrong
    // code.
    bool unlockCode(std::string_view code);
    // Puts a new name on an unlocked reward's code. False for a reward still locked or a name codes can't carry.
    bool rename(int reward, std::string_view name);

private:
    State* find(int reward);
    void keepCode(int reward, std::string code);
    void save();

    GiftRewardList list_;
    std::filesystem::path parts_, file_;
    bool writes_ = false;
    std::vector<State> states_;
    std::vector<std::string> codes_;
};

// The install's rewards with the codes unlocked in `userFolder`. Empty without Pets.
GiftRewards readGiftRewards(const std::filesystem::path& install, const std::filesystem::path& userFolder, bool writes);

} // namespace ts2::content
