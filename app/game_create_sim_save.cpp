// Create Family: saving the household made in Create a Sim into its neighborhood.
#include "game.hpp"
#include "game_shared.hpp"

#include "content/save_writer.hpp"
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

namespace {

// The flash's opacity every kFlashStepMs from the click, 1 all white.
constexpr float kFlashWhite[] = {1.0f, 0.94f, 0.81f, 0.66f, 0.51f, 0.36f, 0.23f, 0.19f, 0.15f, 0.11f, 0.07f, 0.04f, 0.0f};
constexpr float kFlashStepMs = 60;

ts2::ui::Window whiteWindow(int width, int height) {
    ts2::ui::Window out;
    out.attributes = {{"iid", "IGZWinGen"}, {"area", std::format("(0,0,{},{})", width, height)}, {"winflag_visible", "yes"}, {"paint", "yes"}};
    return out;
}

} // namespace

void Game::startCreateSimFlash() {
    CreateSim& create = *createSim_;
    endCreateSimFlash();
    if (create.window.isOpen()) {
        screen_.setVisible(create.window.root(), false);
    }
    create.flash = screen_.addWindows({whiteWindow(uiWidth_, uiHeight_)}, 0, 0);
    screen_.setImage(create.flash, ts2::tga::Pixels{1, 1, {255, 255, 255, 255}});
    screen_.setPassive(create.flash);
    if (audio_) {
        (void)audio_->playUi("ui_cas_camera");
    }
}

void Game::stepCreateSimFlash() {
    CreateSim& create = *createSim_;
    if (create.flash < 0 || !create.saving) {
        return;
    }
    const float ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - *create.saving).count();
    const float at = ms / kFlashStepMs;
    const auto last = std::size(kFlashWhite) - 1;
    if (at >= static_cast<float>(last)) {
        screen_.remove(std::exchange(create.flash, -1));
        return;
    }
    const auto i = static_cast<std::size_t>(at);
    const float t = at - static_cast<float>(i);
    screen_.setOpacity(create.flash, kFlashWhite[i] + (kFlashWhite[i + 1] - kFlashWhite[i]) * t);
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

// Writes every file or none. Returns what went wrong, empty when the family is saved.
std::string Game::saveCreateSimFamily() {
    CreateSim& create = *createSim_;
    if (!lotLife_) {
        return "Create a Sim's lot isn't running";
    }
    if (options_.lock == nullptr) {
        return "the save folder is not held by this game";
    }
    if (create.college) {
        return "saving a college household isn't done yet";
    }
    if (!create.family) {
        return "no household id was free when Create a Sim opened";
    }
    try {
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
            looks.push_back(member.state.look.look(catalog));
            lotLife_->setMadeLook(member.sim.neighbor, looks.back());
            const auto eyes = looks.back().data.properties.find("eyecolor");
            sims.push_back({member.sim, member.state.look.firstName(), familyName, &looks.back().data, member.state.look.skin(),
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
            const auto part = std::ranges::find_if(catalog.parts, [&](const auto& p) { return p.key == outfit; });
            return part != catalog.parts.end() ? part->product : 1u;
        };
        ts2::sim::writeMadeFamily(hood, simulation, sims, family, familyName, false, productOf);
        ts2::sim::NewCharacterFiles made = lotLife_->newCharacterFiles(openFolder_, true);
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
