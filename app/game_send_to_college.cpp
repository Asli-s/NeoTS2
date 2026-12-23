// The family bin's Send Sims to College: its window, and the household it makes for the student bin.
#include "game.hpp"
#include "game_shared.hpp"

#include "content/save_writer.hpp"
#include "content/target_pictures.hpp"
#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "diag/log.hpp"
#include "first_load.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "scene/age_data.hpp"
#include "sim/made_wardrobe.hpp"
#include "sim/send_to_college.hpp"

#include <algorithm>
#include <format>
#include <optional>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kAgeData = 0xAC598EAC;

std::optional<ts2::scene::AgeData> ownOutfits(const std::filesystem::path& file) {
    ts2::dbpf::Package package{file};
    std::optional<ts2::dbpf::IndexEntry> data, references;
    for (const auto& e : package.entries()) {
        if (e.key.instance == 1 && e.key.type == kAgeData) {
            data = e;
        } else if (e.key.instance == 1 && e.key.type == ts2::reflist::kType) {
            references = e;
        }
    }
    if (!data || !references) {
        return std::nullopt;
    }
    return ts2::scene::readAgeData(ts2::propset::parse(package.read(*data)), ts2::reflist::parse(package.read(*references)));
}

} // namespace

void Game::openSendToCollege() {
    if (sendToCollege_.isOpen() || collegeTeensReading_.valid() || options_.lock == nullptr) {
        return;
    }
    hoodUi_.hideCard();
    collegeTeensReading_ = std::async(std::launch::async, [main = ts2::content::neighborhoodPackage(openFolder_), install = install_,
                                                           characters = hoodUi_.characterFiles()] {
        CollegeTeens out;
        out.neighborhood = main;
        const auto hood = ts2::content::loadNeighborhood(main);
        const auto tunings = familyTunings(install);
        const CharacterFiles& files = characters.get();
        out.sims = ts2::sim::collegeBound(hood, tunings ? &*tunings : nullptr, [&](std::uint32_t guid) { return files.contains(guid); });
        for (const auto& sim : out.sims) {
            SendToCollegeDialog::Teen teen;
            teen.neighbor = sim.neighbor;
            teen.household = sim.household;
            teen.brings = sim.brings;
            const auto& file = files.at(sim.guid);
            try {
                std::tie(teen.first, teen.last) = characterName(file);
                constexpr std::size_t kLifeStage = 0x3A;
                if (const auto image = ts2::content::portraitImage(hood.neighbors.at(sim.neighbor).personData[kLifeStage], false)) {
                    if (const auto portrait = ts2::content::readCharacterPortrait(file, *image)) {
                        teen.picture = ts2::content::unpremultiplied(*portrait);
                    }
                }
            } catch (const std::exception& ex) {
                ts2::diag::warnOnce(std::string("a teen's name or portrait can't be read: ") + ex.what());
            }
            out.teens.push_back(std::move(teen));
        }
        return out;
    });
}

void Game::updateSendToCollege(std::uint64_t ms) {
    if (auto read = finished(collegeTeensReading_, "the teens for college"); read && inNeighborhood_ && !dialogOpen() && read->neighborhood == ts2::content::neighborhoodPackage(openFolder_)) {
        collegeSims_ = std::move(read->sims);
        endCameraDrag();
        if (sendToCollege_.open(screen_, uiWidth_, uiHeight_, mainHoodName(), std::move(read->teens))) {
            // Their clothes go with them, which takes the catalog.
            if (!collegeOutfits_.valid()) {
                collegeOutfits_ = std::async(std::launch::async, [assets = assets_] {
                    return ts2::scene::readOutfitCatalog(assets.get()->skinCatalog(), assets.get()->skinCatalogProducts());
                });
            }
        }
    }
    sendToCollege_.tick(screen_, ms);
}

const std::string& Game::mainHoodName() const { return openHood_ < hoods_.size() ? hoods_[openHood_].name : openName_; }

bool Game::sendToCollegeEvent(const ts2::platform::Event& e) {
    if (!sendToCollege_.isOpen() || quitBox_.isOpen() || hoodMessage_.isOpen()) {
        return false;
    }
    const auto [x, y] = mouseOnUi();
    return sendToCollege_.event(screen_, e, x, y);
}

void Game::sendToCollegeClicked(int window) {
    const auto answer = sendToCollege_.clicked(screen_, window);
    if (answer == SendToCollegeDialog::Answer::Cancel) {
        sendToCollege_.close(screen_);
        return;
    }
    if (answer != SendToCollegeDialog::Answer::Send) {
        return;
    }
    // String ids, leakcheck: ok
    constexpr std::uint32_t kHouseholdText = 0x7F2128D7, kNoName = 0x00C8000C, kLetters = 0x00C8000D, kNobody = 0x00CA0009;  // leakcheck: ok
    constexpr std::uint32_t kSent = 0x00CA0006, kSentInCollege = 0x00CA0008;  // leakcheck: ok
    using Problem = ts2::sim::MadeFamilyProblem;
    const std::vector<std::int16_t> picked = sendToCollege_.picked();
    const Problem name = sendToCollege_.nameProblem();
    if (picked.empty() || name != Problem::None) {
        showHoodMessage(picked.empty() ? data_.text(kNeighborhoodText, kNobody) : data_.text(kHouseholdText, name == Problem::NoName ? kNoName : kLetters));
        if (name != Problem::None) {
            sendToCollege_.focusName(screen_);
        }
        return;
    }
    const std::string problem = sendSimsToCollege(picked, sendToCollege_.name());
    sendToCollege_.close(screen_);
    if (!problem.empty()) {
        ts2::diag::error("the Sims could not be sent to college: " + problem);
        showHoodMessage("The Sims could not be sent to college: " + problem);
        return;
    }
    showHoodMessage(ts2::content::formatted(data_.text(kNeighborhoodText, hoodUi_.collegeOpen() ? kSentInCollege : kSent), {mainHoodName()}));
    refreshNeighborhood();
}

void Game::showHoodMessage(const std::string& text) {
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kOkButton = 2;  // a string id, leakcheck: ok
    hoodMessage_.open(screen_, uiWidth_, uiHeight_, {}, text, {{kOkButton, data_.text(kUiText, kOkText)}});
}

// Writes every file or none. Returns what went wrong, empty when they are sent.
std::string Game::sendSimsToCollege(const std::vector<std::int16_t>& picked, const std::string& name) {
    try {
        saveDecorations();
        const auto mainFile = ts2::content::neighborhoodPackage(openFolder_);
        ts2::dbpf::PackageImage main = readPackage(mainFile);
        std::vector<ts2::sim::CollegeBound> sims;
        for (const std::int16_t neighbor : picked) {
            sims.push_back(*std::ranges::find(collegeSims_, neighbor, &ts2::sim::CollegeBound::neighbor));
        }
        const auto numbers = guidCountDraws();
        ts2::sim::SentToCollege sent = ts2::sim::sendToCollege(main, name, sims, numbers(1));

        const auto catalog = collegeOutfits_.get();
        const CharacterFiles& characters = hoodUi_.characterFiles().get();
        std::vector<ts2::scene::AgeData> outfits;
        for (const auto& sim : sims) {
            if (auto own = ownOutfits(characters.at(sim.guid))) {
                outfits.push_back(std::move(*own));
            }
        }
        std::vector<const ts2::scene::AgeData*> each;
        for (const auto& own : outfits) {
            each.push_back(&own);
        }
        const auto productOf = [&](const ts2::scenegraph::Link& outfit) {
            const auto* part = ts2::scene::findPart(catalog, outfit);
            return part != nullptr ? part->product : 1u;
        };
        ts2::sim::addWardrobe(main, static_cast<std::int16_t>(sent.household), ts2::sim::broughtOutfits(each, catalog), numbers(1), productOf);

        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(mainFile, ts2::dbpf::writeImage(main), ts2::content::SaveTarget::Replace);
        // A home left empty can stand in a sub-neighborhood, whose package places it.
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(openFolder_, ec)) {
            if (sent.emptyHomes.empty()) {
                break;
            }
            if (entry.path().extension() != ".package" || entry.path() == mainFile) {
                continue;
            }
            ts2::dbpf::PackageImage sub = readPackage(entry.path());
            if (!ts2::sim::markMovedOut(sub, sent.emptyHomes).empty()) {
                writer.add(entry.path(), ts2::dbpf::writeImage(sub), ts2::content::SaveTarget::Replace);
            }
        }
        // Every household with a Sim more or less gets a new family picture.
        std::vector<std::uint32_t> changed(sent.left.begin(), sent.left.end());
        changed.push_back(sent.household);
        if (auto pictures = withoutFamilyPictures(openFolder_, changed)) {
            writer.add(pictures->first, std::move(pictures->second), ts2::content::SaveTarget::Replace);
        }
        writer.commit();
        forgetUnsavedFamilyPictures(changed);
        ts2::diag::info(std::format("sent {} Sims to college as household {}", sims.size(), sent.household));
        return {};
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

} // namespace app
