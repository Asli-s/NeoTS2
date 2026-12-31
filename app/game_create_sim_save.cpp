// Create Family: saving the household made in Create a Sim into its neighborhood.
#include "camera_flash.hpp"
#include "game.hpp"
#include "game_shared.hpp"

#include "content/save_writer.hpp"
#include "content/ui_text.hpp"
#include "diag/log.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/str.hpp"
#include "sim/character_file.hpp"
#include "sim/create_sim_save.hpp"
#include "sim/made_household.hpp"
#include "sim/template_households.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace app {

namespace {

std::vector<std::uint8_t> readWhole(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::filesystem::path hoodPackage(const std::filesystem::path& folder) {
    return folder / (folder.filename().u8string() + u8"_Neighborhood.package");
}

} // namespace

// The household is made as Create a Sim opens, so each Sim belongs to it from the start and its own
// scripts give it starting relationships with the household only.
void Game::pickCreateSimFamily() {
    CreateSim& create = *createSim_;
    try {
        const std::vector<std::uint8_t> bytes = readWhole(hoodPackage(openFolder_));
        if (bytes.empty()) {
            ts2::diag::warning("Create a Sim: the neighborhood's package could not be read for a household id");
            return;
        }
        const ts2::dbpf::PackageImage hood = ts2::dbpf::readImage(bytes);
        create.family = ts2::sim::freeHouseholdId(hood, ts2::sim::unloadedHouseholds(hood));
    } catch (const std::exception& e) {
        ts2::diag::warning(std::string("Create a Sim: no household id: ") + e.what());
        return;
    }
    constexpr std::size_t kCurrentFamilyGlobal = 9;
    auto& simulation = lotLife_->simulation();
    simulation.world().setMadeCharacterFamily(*create.family);
    simulation.vm().globals[kCurrentFamilyGlobal] = *create.family;
}

// The scripts set up the family's relationships, memories and wants first.
void Game::startCreateSimSave() {
    CreateSim& create = *createSim_;
    create.window.leaveNames(screen_);
    create.events.raise(ts2::sim::CreateSimEvent::SaveFamily, 0);
    create.saving = std::chrono::steady_clock::now();
    startCreateSimFlash();
}

void Game::startCreateSimFlash() {
    CreateSim& create = *createSim_;
    endCreateSimFlash();
    if (create.window.isOpen()) {
        screen_.setVisible(create.window.root(), false);
    }
    create.flash = addFlash(screen_, uiWidth_, uiHeight_);
    if (audio_) {
        (void)audio_->playUi("ui_cas_camera");
    }
}

void Game::stepCreateSimFlash() {
    CreateSim& create = *createSim_;
    if (create.flash < 0 || !create.saving) {
        return;
    }
    if (!stepFlash(screen_, create.flash, *create.saving)) {
        create.flash = -1;
    }
}

// Shows the pages again, for the message when the household could not be saved.
void Game::endCreateSimFlash() {
    CreateSim& create = *createSim_;
    if (create.flash >= 0) {
        screen_.remove(std::exchange(create.flash, -1));
    }
    if (create.window.isOpen()) {
        screen_.setVisible(create.window.root(), true);
    }
}

void Game::finishCreateSimSave() {
    const std::string problem = saveCreateSimFamily();
    if (problem.empty()) {
        hoodSavedInLot_ = true;
        if (createSim_->family) {
            madeFamily_ = MadeFamily{static_cast<std::uint32_t>(*createSim_->family), createSim_->album, createSim_->window.familyName(), createSim_->college};
        }
        leaveFor(std::nullopt);
        return;
    }
    endCreateSimFlash();
    ts2::diag::warning("Create a Sim: the family was not saved: " + problem);
    constexpr std::uint32_t kUiText = 0x7FA7DC7C, kOkText = 0x008E0001, kOkButton = 2;  // a string id, leakcheck: ok
    constexpr std::uint32_t kFamilyTexts = 0x7F549C7F, kTitle = 0x008C0004;  // a string id, leakcheck: ok
    createSimMessage_.open(screen_, uiWidth_, uiHeight_, data_.text(kFamilyTexts, kTitle), "The family could not be saved: " + problem,
                           {{kOkButton, data_.text(kUiText, kOkText)}});
}

void Game::openFamilyScreen(const MadeFamily& made) {
    constexpr std::uint32_t kVideo = 0x8DA3ADEB, kLoadingTexts = 0x7FA7DC7C;
    constexpr std::uint32_t kFamilyText = 0x00070004, kStudentsText = 0x00C80001;  // string ids, leakcheck: ok
    familyScreen_ = FamilyScreen{made.family, made.album};
    loadingScreen_.open(screen_, uiWidth_, uiHeight_,
                        {kVideo, 0, {}, ts2::content::formatted(data_.text(kLoadingTexts, made.college ? kStudentsText : kFamilyText), {made.name})},
                        ts2::platform::ticksNs());
}

void Game::updateFamilyScreen() {
    const bool read = !hoodSavedInLot_ && !householdsReading_.valid();
    if (!familyScreen_->ready && read && !hoodSceneInUse()) {
        familyScreen_->ready = true;
        loadingScreen_.raise(screen_);
        auto picture = drawNewFamilyPicture(familyScreen_->family);
        storeFamilySnapshot(familyScreen_->album, picture);
        if (picture) {
            loadingScreen_.setPicture(screen_, std::move(*picture));
        }
    }
    if (!familyScreen_->ready || !loadingScreen_.ended()) {
        loadingScreen_.tick(screen_, ts2::platform::ticksNs());
        return;
    }
    loadingScreen_.close(screen_);
    familyScreen_.reset();
}

// Writes every file or none. Returns what went wrong, empty when the family is saved.
std::string Game::saveCreateSimFamily() {
    CreateSim& create = *createSim_;
    if (!lotLife_) {
        return "Create a Sim's lot isn't running";
    }
    if (options_.lock == nullptr) {
        return "the save folder is not held by this game";
    }
    if (!create.family) {
        return "no household id was free when Create a Sim opened";
    }
    try {
        for (const auto& r : create.rebuilding) {
            ts2::sim::CreateSimLot(lotLife_->simulation(), create.college).changeSim(r.sim, r.age, r.gender);
        }
        const auto hoodFile = hoodPackage(openFolder_);
        const std::vector<std::uint8_t> hoodBytes = readWhole(hoodFile);
        if (hoodBytes.empty()) {
            return "the neighborhood's package could not be read";
        }
        ts2::dbpf::PackageImage hood = ts2::dbpf::readImage(hoodBytes);
        const std::int16_t family = *create.family;
        const auto& catalog = lotLife_->outfitCatalog().get();
        const std::string familyName = create.window.familyName();
        std::vector<ts2::scene::MadeLook> looks;
        looks.reserve(create.members.size());
        std::vector<ts2::sim::MadeFamilySim> sims;
        std::map<std::int16_t, std::string> bios;
        for (const auto& member : create.members) {
            if (const auto& pet = member.state.pet) {
                sims.push_back({member.sim, pet->name, familyName, nullptr, {}, {}, {}, false});
                if (!pet->bio.empty()) {
                    bios[member.sim.neighbor] = pet->bio;
                }
                continue;
            }
            looks.push_back(member.state.look.look(catalog));
            lotLife_->setMadeLook(member.sim.neighbor, looks.back());
            const auto eyes = looks.back().data.properties.find("eyecolor");
            // Students have last names of their own.
            sims.push_back({member.sim, member.state.look.firstName(), create.college ? member.state.look.lastName() : familyName, &looks.back().data, member.state.look.skin(),
                            member.state.look.hairColour(), eyes != looks.back().data.properties.end() ? eyes->second : std::string(),
                            member.state.fromParents});
            if (!member.state.person.bio.empty()) {
                bios[member.sim.neighbor] = member.state.person.bio;
            }
        }
        auto& simulation = lotLife_->simulation();
        const std::uint8_t language = ts2::str::textLanguage();
        ts2::sim::dropOtherMadeSims(simulation, sims);
        ts2::sim::joinMadeFamily(simulation, sims, family, language);
        const auto productOf = [&](const ts2::scenegraph::Link& outfit) {
            const auto* part = ts2::scene::findPart(catalog, outfit);
            return part != nullptr ? part->product : 1u;
        };
        create.album = ts2::sim::writeMadeFamily(hood, simulation, sims, family, familyName, create.college, productOf, catalog);
        ts2::sim::NewCharacterFiles made = lotLife_->newCharacterFiles(openFolder_, packsRecord(), true);
        if (!made.problem.empty()) {
            return made.problem;
        }
        ts2::content::SaveWriter writer(*options_.lock);
        writer.add(hoodFile, ts2::dbpf::writeImage(hood), ts2::content::SaveTarget::Replace);
        for (ts2::sim::NewCharacterFile& file : made.files) {
            if (const auto bio = bios.find(file.neighbor); bio != bios.end()) {
                file.bytes = ts2::sim::rewriteBio(file.bytes, bio->second, language);
            }
            writer.add(file.path, std::move(file.bytes), ts2::content::SaveTarget::Create);
        }
        // A family number another household left can still have that household's picture.
        const auto number = static_cast<std::uint32_t>(family);
        if (auto pictures = withoutFamilyPictures(openFolder_, {number})) {
            writer.add(pictures->first, std::move(pictures->second), ts2::content::SaveTarget::Replace);
        }
        writer.commit();
        forgetUnsavedFamilyPictures({number});
        ts2::diag::info(std::format("Create a Sim: saved the {} family as household {} with {} Sims and {} character files", familyName, family,
                                    sims.size(), made.files.size()));
        return {};
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

} // namespace app
