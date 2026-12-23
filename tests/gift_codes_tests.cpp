#include "test_support.hpp"
#include "test_resources.hpp"

#include "content/gift_codes.hpp"
#include "content/household_wardrobes.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "formats/str.hpp"

namespace {

namespace fs = std::filesystem;
namespace ps = ts2::propset;
using namespace ts2::content;
using Link = ts2::scenegraph::Link;

constexpr std::uint32_t kGroup = 0x4F184AA9, kPart = 0x2C1FD8A1;
constexpr Link kLocked{kCollectionType, kGroup, 0xD19DDAF3, 0}, kUnlocked{kCollectionType, kGroup, 0x71A579D5, 0};

const char* const kList = R"(<?xml version="1.0"?><!-- <reward ID="9"/> -->
<TradeableRewards version="1">
<binpair lockedkey="0x6c4f359d - 0x4f184aa9 - 0x00000000 - 0xd19ddaf3" unlockedkey="0x6c4f359d - 0x4f184aa9 - 0x00000000 - 0x71a579d5"/>
<reward ID = "1" string="0x0098000A" group="0x7f549c7f" familyid="0x11111111 - 0x11111111 - 0x11111111 - 0x11111111" icon="0xABCD0001"/><!-- leakcheck: ok -->
<reward ID = "2" string="0x0098000B" group="0x7f549c7f" familyid="0x22222222 - 0x22222222 - 0x22222222 - 0x22222222" icon="0xABCD0002"><!-- leakcheck: ok -->
<familyid familyid="0x33333333 - 0x33333333 - 0x33333333 - 0x33333333"/></reward>
<reward ID = "46" string="0x0098000C" group="0x7f549c7f" icon="0xABCD0003" norandom="1"><reskey key="0x2c1fd8a1 - 0x4f184aa9 - 0x00000000 - 0x00000004"/></reward><!-- leakcheck: ok -->
</TradeableRewards>)";

void realCodesAreRead() {
    const auto code = readGiftCode("EEGJ2YRQZZAIZ9QHA64");
    CHECK(code && code->reward == 46 && code->name == "Rad -");
    CHECK(makeGiftCode(46, "Rad -") == "EEGJ2YRQZZAIZ9QHA64");
    CHECK(readGiftCode("  EEGJ2YRQZZAIZ9QHA64 ").has_value());
    CHECK(!readGiftCode("eegj2yrqzzaiz9qha64"));
    CHECK(!readGiftCode("EEGJ2YRQZZAIZ9QHA6"));
    CHECK(!readGiftCode("FEGJ2YRQZZAIZ9QHA64"));
    CHECK(!readGiftCode(""));
    CHECK(!readGiftCode("\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3\xC3"));
}

void codesCarryNames() {
    for (const std::string name : {"", "Rex", "Caf\xC3\xA9", "\xC5\x92uvre", "a b c", "12345678"}) {
        for (const int reward : {0, 7, 50}) {
            const std::string code = makeGiftCode(reward, name);
            CHECK(code.size() == kGiftCodeLength);
            const auto read = readGiftCode(code);
            CHECK(read && read->reward == reward && read->name == name);
        }
    }
    CHECK(makeGiftCode(51, "Rex").empty() && makeGiftCode(-1, "Rex").empty());
    CHECK(readGiftCode(makeGiftCode(3, "Muffin the Cat"))->name == "Muffin t");
    CHECK(giftNameFits("Rex!") && giftNameFits("Caf\xC3\xA9") && !giftNameFits("R<x") && giftNameFits("12345678<"));
}

void rewardListIsRead() {
    const auto list = parseGiftRewards(kList);
    CHECK(list.collections.size() == 1 && list.collections[0].first.instance == 0xD19DDAF3 && list.collections[0].second.instance == 0x71A579D5);
    CHECK(list.rewards.size() == 3);
    CHECK(list.rewards[0].id == 1 && list.rewards[0].textSet == 0x98 && list.rewards[0].textNumber == 10 && list.rewards[0].icon == 0xABCD0001);
    CHECK(list.rewards[0].families == std::vector<std::string>{std::string(32, '1')} && !list.rewards[0].neverRandom);
    CHECK(list.rewards[1].families.size() == 2 && list.rewards[1].families[1] == std::string(32, '3'));
    CHECK(list.rewards[2].neverRandom && list.rewards[2].families.empty() && list.rewards[2].parts.size() == 1 && list.rewards[2].parts[0].instance == 4);
    CHECK(parseGiftRewards("<reward ID=\"1\" string=\"").rewards.empty());
    CHECK(parseGiftRewards("<familyid familyid=\"0x1\"/><!-- open").rewards.empty());
}

std::uint32_t filedUnder(const fs::path& file, std::uint32_t instance) {
    ts2::dbpf::Package package{file};
    for (const auto& e : package.entries()) {
        if (e.key.type == ts2::reflist::kType && e.key.instance == instance) {
            return ts2::reflist::parse(package.read(e)).at(1).instance;
        }
    }
    return 0;
}

void unlockedRewardsAreKept() {
    const fs::path root = fs::temp_directory_path() / "ts2_gift_codes";
    std::error_code error;
    fs::remove_all(root, error);
    std::vector<testres::Resource> parts, filed;
    for (std::uint32_t n = 1; n <= 4; ++n) {
        std::string family;
        for (int i = 0; i < 4; ++i) {
            family += (i == 0 ? "" : "-") + std::string(8, static_cast<char>('0' + n));
        }
        parts.push_back({{kPart, kGroup, n, 0}, ps::writeBinary({{ps::kStringType, "family", 0, family, {}}})});
        filed.push_back({{kBinaryIndexType, 5, n, 0}, ps::writeBinary({{ps::kUintType, "objectidx", 2, {}, {}}, {ps::kUintType, "binidx", 1, {}, {}}})});
        const std::vector<Link> links{{0, 0, 0, 0}, kLocked, {kPart, kGroup, n, 0}};
        filed.push_back({{ts2::reflist::kType, 5, n, 0}, ts2::reflist::write(links)});
    }
    const fs::path skins = root / "Skins.package", file = giftRewardsFile(root);
    testres::writeFile(skins, testres::package(parts));
    testres::writeFile(file, testres::package(filed));

    {
        GiftRewards readOnly(parseGiftRewards(kList), skins, file, false);
        CHECK(readOnly.unlockRandom([](std::uint32_t) { return 0u; }) == 1);
        CHECK(filedUnder(file, 1) == kLocked.instance);
    }
    GiftRewards rewards(parseGiftRewards(kList), skins, file, true);
    CHECK(rewards.lockedCount() == 3);
    std::uint32_t offered = 0;
    CHECK(rewards.unlockRandom([&](std::uint32_t count) {
        offered = count;
        return count - 1;
    }) == 2);
    CHECK(offered == 2 && rewards.lockedCount() == 2);
    CHECK(filedUnder(file, 1) == kLocked.instance && filedUnder(file, 2) == kUnlocked.instance);
    CHECK(filedUnder(file, 3) == kUnlocked.instance && filedUnder(file, 4) == kLocked.instance);
    CHECK(!rewards.unlockCode("EEGJ2YRQZZAIZ9QHA65") && !rewards.unlockCode(makeGiftCode(20, "")));
    CHECK(rewards.unlockCode("EEGJ2YRQZZAIZ9QHA64") && filedUnder(file, 4) == kUnlocked.instance);
    CHECK(rewards.rename(2, "Rex") && !rewards.rename(1, "Rex") && !rewards.rename(2, "<"));
    CHECK(rewards.unlockCode(makeGiftCode(46, "Mia")));

    GiftRewards again(parseGiftRewards(kList), skins, file, true);
    CHECK(again.lockedCount() == 1);
    CHECK(!again.states()[0].unlocked && again.states()[1].unlocked && again.states()[1].name == "Rex");
    CHECK(again.states()[2].unlocked && again.states()[2].name == "Mia");
    CHECK(again.unlockRandom([](std::uint32_t) { return 0u; }) == 1 && filedUnder(file, 1) == kUnlocked.instance);
    CHECK(again.unlockRandom([](std::uint32_t) { return 0u; }) == -1);
    CHECK(GiftRewards(parseGiftRewards(kList), skins, file, true).lockedCount() == 0);
    fs::remove_all(root, error);
}

} // namespace

std::vector<Test> giftCodesTests() {
    return {
        {"real gift codes are read", realCodesAreRead},
        {"gift codes carry names", codesCarryNames},
        {"the gift reward list is read", rewardListIsRead},
        {"unlocked gift rewards are kept", unlockedRewardsAreKept},
    };
}
