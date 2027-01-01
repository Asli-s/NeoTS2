#include "game.hpp"

#include "game_shared.hpp"
#include "baby_name_dialog.hpp"
#include "cursors.hpp"
#include "diagnostics.hpp"
#include "dialog_box.hpp"
#include "first_load.hpp"
#include "lot_life.hpp"
#include "names.hpp"

#include "content/lot_snapshots.hpp"
#include "content/trip_booking.hpp"
#include "content/turn_ons.hpp"
#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "diag/log.hpp"
#include "formats/lot_description.hpp"
#include "platform/platform.hpp"
#include "sim/lifetime_benefits.hpp"
#include "sim/naming_rules.hpp"
#include "sim/sim_kinds.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace app {

// A tile click still waiting is dropped, so no preview opens over the quit box.
void Game::coverForQuitBox() {
    clickedTile_.reset();
    clickedLot_ = 0;
    // The box takes the mouse, so a drag would never see its button come up.
    endCameraDrag();
    if (inNeighborhood_) {
        hoodUi_.showTag(0, 0, 0);
        cursors_.show(app::Cursors::kArrow);
    }
    orbit_.keysOn = false;
    if (inLot_ && lotLife_ && !quitBox_.isOpen()) {
        pausedBeforeQuitBox_ = lotLife_->paused();
        lotLife_->setPaused(true);
    }
}

void Game::openQuitBox(bool askSave, bool leaving, bool newNeighborhood) {
    coverForQuitBox();
    quitBox_.open(screen_, data_, uiWidth_, uiHeight_, askSave, leaving, newNeighborhood);
}

void Game::openQuitBoxWithoutSaving(std::uint32_t group, std::uint32_t text, bool leaving) {
    coverForQuitBox();
    quitBox_.openWithoutSaving(screen_, data_, uiWidth_, uiHeight_, group, text, leaving);
}

namespace {

constexpr std::uint32_t kUiText = 0x7FA7DC7C;
constexpr std::uint32_t kVacationTexts = 600;
constexpr std::uint32_t kExitLosesChanges = 0x00990011, kQuitLosesChanges = 0x00990012,  // string ids, leakcheck: ok
                        kExitWithoutSaving = 0x0099001F, kQuitWithoutSaving = 0x00990020,      // string ids, leakcheck: ok
                        kQuitAwayFromHome = 0x00D20013;                                        // a string id, leakcheck: ok

} // namespace

// An unchanged lot away from home that may be saved asks whether to quit from there, as the game
// then starts on that lot.
void Game::askToQuitLot() {
    if (!lotLife_) {
        openQuitBox(lotChanged());
        return;
    }
    const auto& world = lotLife_->simulation().world();
    const bool save = world.saveLotEnabled(), onTrip = world.lotTrip().onTrip;
    if (save && (lotChanged() || !onTrip)) {
        openQuitBox(lotChanged());
    } else if (onTrip) {
        openQuitBoxWithoutSaving(save ? kNeighborhoodText : kUiText, save ? kQuitAwayFromHome : kQuitLosesChanges, false);
    } else {
        openQuitBoxWithoutSaving(kUiText, kQuitWithoutSaving, false);
    }
}

// Does nothing under a dialog, while something loads or while the lot's scripts have lot changes turned
// off, as in the game.
void Game::askToCloseWindow() {
    ts2::diag::step("window close asked");
    const bool held = inLot_ && lotLife_ && !lotLife_->simulation().world().transitionsEnabled();
    if (dialogOpen() || screen_.modal() >= 0 || loadingScene() || held) {
        return;
    }
    if (createSim_) {
        if (createSim_->window.isOpen()) {
            askToQuitCreateSim();
        }
    } else if (inLot_) {
        askToQuitLot();
    } else {
        openQuitBox();
    }
}

// Lot changes turned off by the lot's scripts (Generic Sims Call 0x28) leave the lot without saving.
void Game::askToLeaveLot() {
    if (!lotLife_) {
        askToLeave(std::nullopt);
        return;
    }
    const auto& world = lotLife_->simulation().world();
    const bool transitions = world.transitionsEnabled(), onTrip = world.lotTrip().onTrip;
    leaveTo_.reset();
    if (!transitions && !onTrip) {
        openQuitBoxWithoutSaving(kUiText, kExitWithoutSaving, true);
    } else if (onTrip && !world.saveLotEnabled()) {
        openQuitBoxWithoutSaving(kUiText, transitions ? kExitLosesChanges : kExitWithoutSaving, true);
    } else {
        askToLeave(std::nullopt);
    }
}

// Does nothing while the lot's scripts have lot changes or saving turned off, as in the game.
void Game::returnToMainNeighborhood() {
    if (lotLife_) {
        const auto& world = lotLife_->simulation().world();
        if (!world.transitionsEnabled() || !world.saveLotEnabled()) {
            return;
        }
    }
    leaveToCollege_.reset();
    askToLeave(openHood_);
}

namespace {

ts2::sim::NamedSim namedSim(LotLife& life, std::int16_t neighbor) {
    constexpr std::size_t kLifeStage = 0x3A, kFamily = 0x3D, kNpcType = 0x9B, kSpecies = 0xBA;
    auto& world = life.simulation().world();
    const std::span<const std::int16_t> globals = life.simulation().globals();
    ts2::sim::NamedSim sim;
    sim.lifeStage = world.neighborPersonValue(neighbor, kLifeStage);
    sim.species = world.neighborPersonValue(neighbor, kSpecies);
    if (const auto* person = world.find(world.neighborData(neighbor, 0).value_or(0))) {
        sim.onLot = true;
        sim.family = person->personData[kFamily];
        sim.spectralCat = ts2::sim::isSpectralCat(person->personData, globals);
    } else {
        sim.spectralCat = ts2::sim::isSpectralCat(sim.species, world.neighborPersonValue(neighbor, kNpcType), globals);
    }
    if (const auto* saved = world.neighbor(neighbor)) {
        const auto* type = life.simulation().code().objectType(saved->guid);
        sim.servo = type != nullptr && ts2::sim::isServo(*type, globals);
    }
    return sim;
}

BabyNameDialog::Naming namingOf(LotLife& life, const std::vector<std::int16_t>& asked) {
    constexpr std::size_t kGender = 0x41;
    BabyNameDialog::Naming naming;
    const auto idAt = [&](std::size_t i) { return i < asked.size() ? asked[i] : std::int16_t{0}; };
    for (std::size_t i = 0; i < naming.sims.size(); ++i) {
        const std::int16_t id = idAt(i);
        if (id == 0) {
            continue;
        }
        const auto name = life.neighborName(id);
        naming.sims[i] = BabyNameDialog::Sim{life.simulation().world().neighborPersonValue(id, kGender) == 1, name ? name->first : std::string{}};
        if (i == 0 && name) {
            naming.surname = name->last;
        }
    }
    naming.panel = ts2::sim::namingPanel(namedSim(life, idAt(0)), {idAt(1) != 0, idAt(2) != 0, idAt(3) != 0});
    return naming;
}

} // namespace

void Game::updateBabyNames() {
    auto& world = lotLife_->simulation().world();
    const std::vector<std::int16_t>& asked = world.namesAsked();
    if (asked.empty()) {
        babyNames_.close(screen_);
        return;
    }
    if (babyNames_.isOpen()) {
        return;
    }
    if (asked[0] != 0 && babyNames_.open(screen_, uiWidth_, uiHeight_, namingOf(*lotLife_, asked))) {
        endCameraDrag();
        pausedBeforeBabyNames_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("names: the naming window can't be shown for some Sims, so they keep their names");
        world.answerNames(true, {});
    }
}

namespace {

constexpr std::uint32_t kErrorCancel = 1, kErrorReset = 2, kErrorDelete = 3;

} // namespace

void Game::updateObjectErrors() {
    if (!lotLife_ || dialogOpen()) {
        return;
    }
    auto& sim = lotLife_->simulation();
    if (sim.objectErrors().empty()) {
        return;
    }
    const auto& error = sim.objectErrors().front();
    const auto* object = sim.world().find(error.object);
    const std::string name = object != nullptr ? object->definition.name : std::string("?");
    // The stack trace goes to the game's Logs folder, under the game's file name.
    const auto logs = openFolder_.parent_path().parent_path() / "Logs";
    const auto file = logs / std::format("ObjectError_{}_t{}.txt", ts2::diag::utf8(openFolder_.filename()), error.tick);
    std::ofstream out;
    if (std::error_code made; !openFolder_.empty() && (std::filesystem::create_directories(logs, made), !made)) {
        out.open(file);
    }
    out << "Build: " << app::buildVersion() << "\n\nObject id: " << error.object << "\nname: " << name << "\nError: " << error.text << "\n";
    // An error from a tree another object ran has only its text.
    if (error.run.group != 0) {
        const auto tree = sim.code().behavior(error.run.group, error.run.instance);
        out << "Tree: id " << error.run.instance << " name '" << (tree ? tree->name : std::string()) << "' group "
            << std::format("0x{:08X}", error.run.group) << "\nNode: " << error.run.pc << "\n";
    }
    if (!error.run.calls.empty()) {
        out << "Stack from the bottom: " << error.run.calls << "\n";
    }
    const bool saved = out.is_open() && out.good();
    out.close();
    std::string body = std::format("An error occurred in object \"{}\" #{}, \nError: {}\n", name, error.object, error.text);
    std::string path = ts2::diag::utf8(file);
    std::ranges::replace(path, '\\', '/');
    body += saved ? std::format(" The stack trace is saved in \"{}\".", path) : std::string(" The stack trace could not be saved.");
    errorBox_.open(screen_, uiWidth_, uiHeight_, "Object Error", body, {{kErrorCancel, "Cancel"}, {kErrorReset, "Reset"}, {kErrorDelete, "Delete"}});
    endCameraDrag();
    pausedBeforeErrorBox_ = lotLife_->paused();
    lotLife_->setPaused(true);
}

void Game::answerObjectError(std::uint32_t button) {
    using Answer = ts2::sim::LotSimulation::ErrorAnswer;
    if (lotLife_) {
        lotLife_->simulation().answerObjectError(button == kErrorReset ? Answer::Reset : button == kErrorDelete ? Answer::Delete : Answer::Cancel);
        if (pausedBeforeErrorBox_) {
            lotLife_->setPaused(*pausedBeforeErrorBox_);
        }
    }
    pausedBeforeErrorBox_.reset();
    errorBox_.close(screen_);
}

void Game::resetObjectInError() {
    answerObjectError(kErrorReset);
}

void Game::answerBabyNames(bool ok) {
    if (lotLife_) {
        lotLife_->simulation().world().answerNames(ok, babyNames_.names());
        if (pausedBeforeBabyNames_) {
            lotLife_->setPaused(*pausedBeforeBabyNames_);
        }
    }
    pausedBeforeBabyNames_.reset();
    babyNames_.close(screen_);
}

// The Personal Phonebook. Pauses the game.
void Game::updatePhoneBook() {
    constexpr std::uint16_t kDialogTexts = 0x12D;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.phoneBookAsked();
    if (asked == nullptr) {
        closePhoneBook();
        return;
    }
    auto pictureOf = [&](std::int16_t neighbor) { return lotUi_.phoneBookPicture(*lotLife_, neighbor); };
    if (phoneBook_.isOpen()) {
        phoneBook_.updatePictures(screen_, pictureOf);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    // Relationship bits: crush 0, love 1, friend 4, best friend 5, enemy 7.
    std::map<std::int16_t, app::LotLife::Relationship> relationships;
    for (const auto& r : lotLife_->relationships(asked->asker)) {
        relationships[r.neighbor] = r;
    }
    std::vector<app::PhoneBookDialog::Entry> entries;
    for (const std::int16_t id : asked->neighbors) {
        app::PhoneBookDialog::Entry e;
        e.neighbor = id;
        if (const auto name = lotLife_->neighborName(id)) {
            e.first = name->first;
            e.last = name->last;
        }
        e.homeLot = world.homeLotName(id);
        e.picture = pictureOf(id);
        if (const auto it = relationships.find(id); it != relationships.end()) {
            const int flags = it->second.flags;
            e.friendMark = (flags & 0x30) != 0;
            e.enemy = (flags & 0x80) != 0;
            e.love = (flags & 0x02) != 0;
            e.crush = (flags & 0x01) != 0;
            e.relationship = it->second.daily + it->second.lifetime;
            e.chemistry = it->second.chemistryKey;
        }
        entries.push_back(std::move(e));
    }
    auto& code = lotLife_->simulation().code();
    auto text = [&](std::uint16_t number) {
        return number == 0 ? std::string{} : code.string(asked->textGroup, kDialogTexts, number - 1u).value_or(std::string{});
    };
    if (phoneBook_.open(screen_, uiWidth_, uiHeight_, text(asked->title), text(asked->caption), std::move(entries))) {
        endCameraDrag();
        pausedBeforePhoneBook_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("phone book: its UI script is missing, the first Sim is called");
        world.answerPhoneBook(asked->neighbors.empty() ? std::nullopt : std::optional<std::int16_t>(asked->neighbors.front()));
    }
}

void Game::answerPhoneBook(std::optional<std::int16_t> picked) {
    if (lotLife_) {
        lotLife_->simulation().world().answerPhoneBook(picked);
    }
    closePhoneBook();
}

void Game::closePhoneBook() {
    if (lotLife_ && pausedBeforePhoneBook_) {
        lotLife_->setPaused(*pausedBeforePhoneBook_);
    }
    pausedBeforePhoneBook_.reset();
    phoneBook_.close(screen_);
}

std::optional<ts2::tga::Pixels> Game::sitterPicture(const ts2::sim::World::TypePickerRequest::Sitters& sitters, std::uint32_t object) {
    constexpr std::uint32_t kPictures = 0x499DB772, kShape = 0xA9590995;
    const auto choice = std::ranges::find_if(sitters.choices, [&](const auto& c) { return static_cast<std::uint32_t>(c.object) == object; });
    const auto shape = data_.image(kPictures, kShape);
    if (choice == sitters.choices.end() || !shape) {
        return std::nullopt;
    }
    const auto* found = choice->pictureNeighbor != 0 ? lotUi_.phoneBookPicture(*lotLife_, choice->pictureNeighbor)
                                                     : lotUi_.objectPicture(*lotLife_, choice->pictureType, shape->width);
    if (found == nullptr || found->width == 0) {
        return std::nullopt;
    }
    return ts2::content::fadedToShape(ts2::content::scaled(*found, shape->width, shape->height), *shape);
}

bool Game::openSitters(const ts2::sim::World::TypePickerRequest::Sitters& sitters) {
    constexpr std::uint32_t kPhoneTexts = 0x00AB0000, kTitle = 9, kCaption = 16;  // a string id, leakcheck: ok
    std::vector<app::TypePickerDialog::Option> options;
    for (const auto& choice : sitters.choices) {
        const auto object = static_cast<std::uint32_t>(choice.object);
        options.push_back({object, choice.name, sitterPicture(sitters, object)});
    }
    return typePicker_.open(screen_, uiWidth_, uiHeight_, sitters.title.empty() ? data_.text(kUiText, kPhoneTexts | kTitle) : sitters.title,
                            sitters.caption.empty() ? data_.text(kUiText, kPhoneTexts | kCaption) : sitters.caption, std::move(options), false);
}

// The object type picker (Dialog type 0x34), as in "Call Sim Options". Pauses the game.
void Game::updateTypePicker() {
    constexpr std::uint16_t kDialogTexts = 0x12D;
    constexpr std::uint32_t kTypePicture = 1;  // the caption's icon, the picked type's picture 1 (UI-57)
    constexpr std::uint32_t kIconSide = 64;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.typePickerAsked();
    if (asked == nullptr) {
        closeTypePicker();
        return;
    }
    if (typePicker_.isOpen() && asked->sitters) {
        typePicker_.updateIcons(screen_, [&](std::uint32_t object) { return sitterPicture(*asked->sitters, object); });
    }
    if (typePicker_.isOpen() || dialogOpen()) {
        return;
    }
    auto& code = lotLife_->simulation().code();
    std::vector<app::TypePickerDialog::Option> options;
    for (const std::uint32_t guid : asked->types) {
        const auto* type = code.objectType(guid);
        if (type == nullptr) {
            ts2::diag::warnOnce("object type picker: an unknown object type is left out of the list (UI-57)");
            continue;
        }
        const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
        options.push_back({guid, code.catalogString(type->group, set, 0).value_or(std::string{}), code.image(type->group, kTypePicture, kIconSide)});
    }
    auto text = [&](std::uint16_t number) {
        return number == 0 ? std::string{} : code.string(asked->textGroup, kDialogTexts, number - 1u).value_or(std::string{});
    };
    if (asked->sitters ? openSitters(*asked->sitters)
                       : typePicker_.open(screen_, uiWidth_, uiHeight_, text(asked->title), text(asked->caption), std::move(options))) {
        endCameraDrag();
        pausedBeforeTypePicker_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("object type picker: its UI script is missing, the first type is picked");
        world.answerTypePicker(asked->types.empty() ? std::nullopt : std::optional<std::uint32_t>(asked->types.front()));
    }
}

void Game::answerTypePicker(std::optional<std::uint32_t> picked) {
    if (lotLife_) {
        lotLife_->simulation().world().answerTypePicker(picked);
    }
    closeTypePicker();
}

void Game::closeTypePicker() {
    if (lotLife_ && pausedBeforeTypePicker_) {
        lotLife_->setPaused(*pausedBeforeTypePicker_);
    }
    pausedBeforeTypePicker_.reset();
    typePicker_.close(screen_);
}

// The picker rows of `neighbors`, with the marks of what `asker` feels for them.
std::vector<app::SimPickerDialog::Entry> Game::simEntries(std::int16_t asker, const std::vector<std::int16_t>& neighbors) {
    // Relationship bits: crush 0, love 1, friend 4, best friend 5, enemy 7.
    std::map<std::int16_t, app::LotLife::Relationship> relationships;
    for (const auto& r : lotLife_->relationships(asker)) {
        relationships[r.neighbor] = r;
    }
    std::vector<app::SimPickerDialog::Entry> entries;
    for (const std::int16_t neighbor : neighbors) {
        app::SimPickerDialog::Entry e;
        e.neighbor = neighbor;
        if (const auto name = lotLife_->neighborName(e.neighbor)) {
            e.first = name->first;
            e.last = name->last;
        }
        e.picture = lotUi_.phoneBookPicture(*lotLife_, neighbor);
        if (const auto it = relationships.find(e.neighbor); it != relationships.end()) {
            const int flags = it->second.flags;
            e.friendMark = (flags & 0x30) != 0;
            e.enemy = (flags & 0x80) != 0;
            e.love = (flags & 0x02) != 0;
            e.crush = (flags & 0x01) != 0;
            e.relationship = it->second.daily + it->second.lifetime;
            e.chemistry = it->second.chemistryKey;
        }
        entries.push_back(std::move(e));
    }
    return entries;
}

bool Game::openMenu(const ts2::sim::World::SimPickerRequest::Menu& menu) {
    using Dialog = app::SimPickerDialog;
    Dialog::Style style;
    style.script = Dialog::kMenuScript;
    style.sorts = {};
    style.portraitShape = 0xABBA6105;
    std::vector<Dialog::Entry> entries;
    for (const auto& dish : menu.dishes) {
        Dialog::Entry entry;
        entry.neighbor = dish.object;
        entry.first = dish.name;
        entries.push_back(std::move(entry));
        if (dish.onMenu) {
            style.starting.insert(dish.object);
        }
        if (!menu.skill.empty()) {
            style.skills[dish.object] = dish.skill;
        }
    }
    return simPicker_.open(screen_, uiWidth_, uiHeight_, {menu.title, menu.off, menu.on, menu.skill}, 0, std::move(entries), std::move(style));
}

bool Game::openGiveUpPets(const ts2::sim::World::SimPickerRequest& asked) {
    using Dialog = app::SimPickerDialog;
    constexpr std::uint16_t kSpecies = 0xBA;
    const auto& world = lotLife_->simulation().world();
    const bool askerIsPet = world.neighborPersonValue(lotLife_->neighborId(asked.asker), kSpecies) != 0;
    std::map<std::int16_t, std::uint32_t> marks;
    for (const auto& r : lotLife_->relationships(asked.asker)) {
        marks[r.neighbor] = Dialog::petMark(r.flags, askerIsPet);
    }
    return simPicker_.open(screen_, uiWidth_, uiHeight_, {}, 0, simEntries(asked.asker, asked.neighbors), Dialog::giveUpPets(std::move(marks)));
}

void Game::updateSimPicker() {
    constexpr std::uint32_t kPhoneTexts = 0x00AB0000, kTitle = 1, kPicked = 2, kAvailable = 3;  // a string id, leakcheck: ok
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.simPickerAsked();
    if (asked == nullptr) {
        closeSimPicker();
        return;
    }
    auto pictureOf = [&](std::int16_t id) {
        constexpr std::uint32_t kDishSide = 70;
        const auto* dish = asked->menu ? world.find(id) : nullptr;
        return !asked->menu    ? lotUi_.phoneBookPicture(*lotLife_, id)
            : dish != nullptr ? lotUi_.objectPicture(*lotLife_, dish->definition.guid(), kDishSide)
                              : nullptr;
    };
    if (simPicker_.isOpen()) {
        simPicker_.updatePictures(screen_, pictureOf);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    const auto orUsual = [&](const std::string& own, std::uint32_t line) { return own.empty() ? data_.text(kUiText, kPhoneTexts | line) : own; };
    const app::SimPickerDialog::Texts texts{orUsual(asked->title, kTitle), orUsual(asked->available, kAvailable), orUsual(asked->picked, kPicked), asked->most};
    if (asked->menu ? openMenu(*asked->menu) : asked->givesUpPets ? openGiveUpPets(*asked) : simPicker_.open(screen_, uiWidth_, uiHeight_, texts, asked->limit, simEntries(asked->asker, asked->neighbors))) {
        endCameraDrag();
        pausedBeforeSimPicker_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("Sim picker: its UI script is missing, nobody is picked");
        world.answerSimPicker(std::vector<std::int16_t>{});
    }
}

void Game::answerSimPicker(std::optional<std::vector<std::int16_t>> picked) {
    if (lotLife_) {
        lotLife_->simulation().world().answerSimPicker(std::move(picked));
    }
    closeSimPicker();
}

void Game::closeSimPicker() {
    if (lotLife_ && pausedBeforeSimPicker_) {
        lotLife_->setPaused(*pausedBeforeSimPicker_);
    }
    pausedBeforeSimPicker_.reset();
    simPicker_.close(screen_);
}

// "Trip Planning" (Dialog type 0x45) and the newlyweds' box (0x4C). Pauses the game.
void Game::updateTripPlan() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.tripPlanAsked();
    if (asked == nullptr) {
        closeTripPlan();
        return;
    }
    if (tripPlanner_.isOpen()) {
        tripPlanner_.updatePictures(screen_, [&](std::int16_t neighbor) { return lotUi_.phoneBookPicture(*lotLife_, neighbor); });
        return;
    }
    if (dialogOpen()) {
        return;
    }
    constexpr std::uint32_t kNow = 8, kLength = 10, kLengths = 11, kFirstFare = 12, kAirfare = 13, kLastFare = 14;
    constexpr std::uint32_t kSunday = 0x008A0008;  // Monday to Saturday follow it, leakcheck: ok
    const auto text = [&](std::uint32_t line) { return data_.text(kUiText, kVacationTexts << 16 | line); };
    app::TripPlannerDialog::Texts texts;
    texts.now = text(kNow);
    for (std::uint32_t day = 0; day < texts.days.size(); ++day) {
        texts.days[day] = data_.text(kLiveText, kSunday + (day + 1) % static_cast<std::uint32_t>(texts.days.size()));
    }
    texts.lengths = ts2::content::numberList(text(kLengths));
    texts.length = text(kLength);
    texts.firstFare = std::atoi(text(kFirstFare).c_str());
    texts.lastFare = std::atoi(text(kLastFare).c_str());
    texts.airfare = text(kAirfare);
    const bool opened = asked->honeymoon ? tripPlanner_.openHoneymoon(screen_, uiWidth_, uiHeight_, std::move(texts))
                                         : tripPlanner_.openTrip(screen_, uiWidth_, uiHeight_, std::move(texts), asked->today,
                                                                 simEntries(asked->asker, asked->friends));
    if (opened) {
        endCameraDrag();
        pausedBeforeTripPlan_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("Trip planner: its UI script is missing, no vacation is booked");
        world.answerTripPlan(std::nullopt);
    }
}

void Game::answerTripPlan(std::optional<app::TripPlannerDialog::Plan> plan) {
    if (lotLife_) {
        lotLife_->simulation().world().answerTripPlan(
            plan ? std::optional(ts2::sim::World::TripPlan{std::move(plan->guests), plan->startDay, plan->days, plan->airfare}) : std::nullopt);
    }
    closeTripPlan();
}

void Game::updateVacationBenefits() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.vacationBenefitsAsked();
    if (asked == nullptr) {
        closeVacationBenefits();
        return;
    }
    const auto pictureOfSim = [&](std::int16_t neighbor) { return lotUi_.phoneBookPicture(*lotLife_, neighbor); };
    if (vacationBenefits_.isOpen()) {
        vacationBenefits_.updatePictures(screen_, pictureOfSim);
        return;
    }
    if (dialogOpen()) {
        return;
    }
    constexpr std::uint16_t kBenefitTexts = 0x93, kDialogLines = 0x94;
    constexpr std::size_t kAccept = 0, kNotYet = 1;
    constexpr std::uint32_t kMaxPictureSide = 256;
    auto& code = lotLife_->simulation().code();
    const std::uint32_t group = asked->textGroup;
    const auto text = [&](std::uint16_t table, std::size_t line) { return code.string(group, table, line).value_or(std::string{}); };
    app::VacationBenefitsDialog::Texts texts;
    texts.accept = text(kDialogLines, kAccept);
    texts.notYet = text(kDialogLines, kNotYet);
    for (std::size_t i = 1; i <= app::VacationBenefitsDialog::kBenefits; ++i) {
        texts.benefits.push_back(text(kBenefitTexts, i));
    }
    vacationBenefitPictures_.clear();
    const auto pictureOf = [this, &code, group](std::size_t benefit) -> const ts2::tga::Pixels* {
        auto it = vacationBenefitPictures_.find(benefit);
        if (it == vacationBenefitPictures_.end()) {
            it = vacationBenefitPictures_.emplace(benefit, code.image(group, static_cast<std::uint32_t>(benefit + 1), kMaxPictureSide)).first;
        }
        return it->second ? &*it->second : nullptr;
    };
    std::vector<app::VacationBenefitsDialog::Traveller> travellers;
    for (const auto& sim : asked->travellers) {
        const auto name = lotLife_->neighborName(sim.neighbor);
        travellers.push_back({sim.neighbor, name ? app::fullName(name->first, name->last) : std::string{}, pictureOfSim(sim.neighbor), {}});
    }
    if (vacationBenefits_.open(screen_, uiWidth_, uiHeight_, std::move(texts), asked->points, std::move(travellers), pictureOf)) {
        endCameraDrag();
        pausedBeforeVacationBenefits_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("vacation benefits: the window's UI script is missing, nobody gets one");
        world.answerVacationBenefits({});
    }
}

app::AspirationLists Game::aspirationLists() {
    app::AspirationLists lists;
    const auto* wants = lotLife_->simulation().world().wantDefinitions();
    for (const int flag : {1, 2, 4, 0x10, 0x20, 0x40, 0x80, 0x100}) {
        auto text = app::aspirationText(screen_.data(), flag);
        lists.descriptions[flag] = {std::move(text.title), std::move(text.description)};
        if (wants != nullptr) {
            lists.wants[flag] = app::lifetimeWants(*wants, flag);
        }
    }
    return lists;
}

void Game::updateAspiration() {
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.aspirationAsked();
    if (asked == nullptr) {
        closeAspiration();
        return;
    }
    if (aspiration_.isOpen() || dialogOpen()) {
        return;
    }
    constexpr std::size_t kAspiration = 0x2E, kGender = 0x41;
    constexpr int kGrowUp = 0x40;
    // The question for a man and a woman, as a child grows up and for a later change.
    constexpr std::uint32_t kGrownUp = 0x00910014, kLater = 0x00C90001;  // string ids, leakcheck: ok
    std::int16_t sim = 0;
    world.nextAfter(0, [&](const ts2::sim::SimObject& o) {
        sim = o.isPerson() && world.neighborIdOf(o) == asked->neighbor ? o.id : std::int16_t{0};
        return sim != 0;
    });
    const auto data = lotLife_->personData(sim);
    const auto value = [&](std::size_t index) { return index < data.size() ? static_cast<int>(data[index]) : 0; };
    const int secondary = ts2::sim::lifetime_benefits::secondaryFlag(world, asked->neighbor);
    app::AspirationDialog::Inputs in;
    in.turnOnsOnly = asked->turnOnsOnly;
    in.aspiration = value(kAspiration) ^ secondary;
    const std::uint32_t question = (value(kAspiration) == kGrowUp ? kGrownUp : kLater) + (value(kGender) == 1 ? 1 : 0);
    const auto name = lotLife_->neighborName(asked->neighbor);
    in.question = ts2::content::formatted(screen_.data().text(kLiveText, question), {name ? app::fullName(name->first, name->last) : std::string{}});
    ts2::content::listTurnOns(data, false, std::span(in.turnOns).first(2));
    ts2::content::listTurnOns(data, true, std::span(in.turnOns).last(1));
    in.portrait = lotUi_.portrait(sim);
    if (!in.turnOnsOnly) {
        in.lists = aspirationLists();
    }
    if (aspiration_.open(screen_, uiWidth_, uiHeight_, std::move(in))) {
        endCameraDrag();
        pausedBeforeAspiration_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("aspiration: the window's UI script is missing, the Sim keeps the one they have");
        world.answerAspiration(std::nullopt);
    }
}

void Game::aspirationClicked(int window) {
    if (!lotLife_ || !aspiration_.clicked(screen_, window)) {
        return;
    }
    lotLife_->simulation().world().answerAspiration(
        ts2::sim::World::AspirationPick{static_cast<std::int16_t>(aspiration_.aspiration()), aspiration_.turnOns()});
    closeAspiration();
}

void Game::closeAspiration() {
    if (lotLife_ && pausedBeforeAspiration_) {
        lotLife_->setPaused(*pausedBeforeAspiration_);
    }
    pausedBeforeAspiration_.reset();
    aspiration_.close(screen_);
}

void Game::updateVacationMementos() {
    if (!lotUi_.takeMementos() || vacationMementos_.isOpen()) {
        return;
    }
    const auto* sim = lotLife_->simulation().world().find(lotLife_->selected());
    if (sim == nullptr) {
        return;
    }
    const auto text = [&](std::uint32_t entry) { return data_.text(kUiText, entry); };
    if (vacationMementos_.open(screen_, uiWidth_, uiHeight_, sim->vacationCollectibles, text)) {
        endCameraDrag();
    }
}

void Game::vacationBenefitsClicked(int window) {
    constexpr std::uint32_t kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
    constexpr std::uint32_t kYes = 2, kNo = 3;
    constexpr std::uint16_t kDialogLines = 0x94;
    constexpr std::size_t kNoUse = 2, kTitle = 3;
    constexpr std::size_t kCharm = 3, kIndustrious = 4;  // no use to children, nor charm to Bigfoot
    if (!lotLife_) {
        return;
    }
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.vacationBenefitsAsked();
    if (asked == nullptr) {
        return;
    }
    if (vacationBenefitsAsk_.isOpen()) {
        const auto answer = vacationBenefitsAsk_.clicked(screen_, window);
        if (!answer) {
            return;
        }
        vacationBenefitsAsk_.close(screen_);
        if (*answer != kYes) {
            return;
        }
    } else {
        if (!vacationBenefits_.clicked(screen_, window)) {
            return;
        }
        const auto& sims = vacationBenefits_.travellers();
        bool noUse = false;
        for (std::size_t i = 0; i < sims.size() && i < asked->travellers.size(); ++i) {
            const auto& who = asked->travellers[i];
            noUse = noUse || (sims[i].chosen[kCharm] && (who.bigfoot || who.child)) || (sims[i].chosen[kIndustrious] && who.child);
        }
        if (noUse) {
            auto& code = lotLife_->simulation().code();
            const auto text = [&](std::size_t line) { return code.string(asked->textGroup, kDialogLines, line).value_or(std::string{}); };
            vacationBenefitsAsk_.open(screen_, uiWidth_, uiHeight_, text(kTitle), text(kNoUse),
                                      {{kYes, data_.text(kUiText, kYesText)}, {kNo, data_.text(kUiText, kNoText)}}, nullptr);
            return;
        }
    }
    std::vector<ts2::sim::World::VacationBenefits> chosen;
    for (const auto& sim : vacationBenefits_.travellers()) {
        chosen.push_back({sim.neighbor, sim.chosen});
    }
    world.answerVacationBenefits(std::move(chosen));
    closeVacationBenefits();
}

void Game::closeVacationBenefits() {
    if (lotLife_ && pausedBeforeVacationBenefits_) {
        lotLife_->setPaused(*pausedBeforeVacationBenefits_);
    }
    pausedBeforeVacationBenefits_.reset();
    vacationBenefitsAsk_.close(screen_);
    vacationBenefits_.close(screen_);
}

void Game::closeTripPlan() {
    if (lotLife_ && pausedBeforeTripPlan_) {
        lotLife_->setPaused(*pausedBeforeTripPlan_);
    }
    pausedBeforeTripPlan_.reset();
    tripPlanner_.close(screen_);
}

namespace {

// A lot's picture with roofs: the one its package keeps for it, or image 2 in some lots. Empty when it
// has none.
ts2::tga::Pixels lotPicture(const std::filesystem::path& folder, std::int32_t id) {
    constexpr std::uint32_t kImageType = 0x856DDBAC;
    constexpr std::array<std::uint32_t, 2> kLotPictures{ts2::content::kLotSnapshotWithRoof, 0x00000002};
    try {
        ts2::dbpf::Package package{folder / "Lots" / (folder.filename().string() + "_Lot" + std::to_string(id) + ".package")};
        for (const std::uint32_t instance : kLotPictures) {
            for (const auto& e : package.entries()) {
                if (e.key.type == kImageType && e.key.instance == instance) {
                    if (auto picture = ts2::image::decode(package.read(e))) {
                        return std::move(*picture);
                    }
                }
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("destination box: a lot's picture can't be read: ") + ex.what());
    }
    return {};
}

} // namespace

// "Where would you like to go?" (Dialog type 0x1E) and the other windows that pick a lot (see
// World::DestinationRequest). Pauses the game.
void Game::updateDestination() {
    constexpr std::uint16_t kDialogTexts = 0x12D;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.destinationAsked();
    if (asked == nullptr) {
        closeDestination();
        return;
    }
    if (destination_.isOpen() || dialogOpen()) {
        return;
    }
    constexpr std::uint32_t kBusyLot = 0x40;  // lot description flag: a household is there now
    struct Known {
        std::map<std::int32_t, ts2::nhood::LotDescription> lots;
        std::map<std::int32_t, app::DestinationDialog::Hood> hoods;
    };
    const std::filesystem::path folder = lotFile_.parent_path().parent_path();
    auto known = std::make_shared<Known>();
    std::error_code ec;
    for (const auto& file : std::filesystem::directory_iterator(folder, ec)) {
        if (file.path().extension() != ".package") {
            continue;
        }
        try {
            ts2::dbpf::Package package{file.path()};
            for (const auto& e : package.entries()) {
                if (e.key.type == ts2::nhood::kLotDescriptionType) {
                    known->lots[static_cast<std::int32_t>(e.key.instance)] = ts2::nhood::parseLotDescription(package.read(e));
                }
            }
            if (const auto identity = ts2::content::neighborhoodIdentity(file.path())) {
                app::DestinationDialog::Hood hood;
                hood.id = identity->id;
                hood.vacation = app::isVacationType(identity->type);
                hood.hidden = identity->isHobbyWorld() || identity->isMagicalWorld();
                if (identity->isMagicalWorld()) {
                    constexpr std::uint32_t kMagicalWorld = 0x00DF000E;  // a string id, leakcheck: ok
                    hood.listName = data_.text(kNeighborhoodText, kMagicalWorld);
                }
                auto named = app::namedNeighborhood(file.path());
                hood.name = std::move(named.name);
                hood.description = std::move(named.description);
                hood.picture = readImage(named.picture).value_or(ts2::tga::Pixels{});
                known->hoods[hood.id] = std::move(hood);
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("destination box: a neighborhood package that can't be read is left out: ") + ex.what());
        }
    }
    std::vector<app::DestinationDialog::Hood> hoods;
    std::vector<std::vector<std::int32_t>> lotsByHood;
    for (const auto& place : asked->places) {
        if (const auto it = known->hoods.find(place.neighborhood); it != known->hoods.end()) {
            hoods.push_back(it->second);
            lotsByHood.push_back(place.lots);
        }
    }
    const auto lotsOf = [known, folder, lotsByHood, &world](std::size_t index) {
        std::vector<app::DestinationDialog::Lot> lots;
        for (const std::int32_t id : lotsByHood[index]) {
            app::DestinationDialog::Lot lot;
            lot.id = id;
            if (const auto it = known->lots.find(id); it != known->lots.end()) {
                lot.name = it->second.name;
                lot.description = it->second.description;
                lot.width = it->second.width;
                lot.depth = it->second.depth;
                lot.busy = (it->second.flags & kBusyLot) != 0;
            }
            lot.owned = world.placedLotOwner(id) != 0;
            lot.picture = lotPicture(folder, id);
            lots.push_back(std::move(lot));
        }
        return lots;
    };
    auto& code = lotLife_->simulation().code();
    const std::string message = asked->message == 0 ? std::string{} : code.string(asked->textGroup, kDialogTexts, asked->message - 1u).value_or(std::string{});
    constexpr std::uint32_t kUponArrival = 15, kFromNeighborhood = 19, kLotSize = 0x00810018;  // string ids, leakcheck: ok
    using Purpose = app::DestinationDialog::Purpose;
    const Purpose purpose = [&] {
        using Kind = ts2::sim::World::DestinationRequest::Kind;
        switch (asked->kind) {
        case Kind::Grave:           return Purpose::Grave;
        case Kind::Lodging:         return Purpose::Lodging;
        case Kind::Anywhere:        return Purpose::Anywhere;
        case Kind::BuyCommunityLot:
        case Kind::BuyVacationHome: return Purpose::Buy;
        case Kind::OwnLot:          return Purpose::Own;
        case Kind::TransferLot:     return Purpose::Transfer;
        case Kind::Trip:            break;
        }
        return Purpose::Trip;
    }();
    app::DestinationDialog::Texts texts{message, data_.text(kUiText, kVacationTexts << 16 | (asked->onVacation ? kFromNeighborhood : kUponArrival)),
                                        data_.text(kNeighborhoodText, kLotSize)};
    const auto priceOf = [this](std::int32_t lot) {
        constexpr std::size_t kNeighborhoodTypeGlobal = 0x36;
        auto& simulation = lotLife_->simulation();
        const auto& globals = simulation.globals();
        const std::int16_t type = globals.size() > kNeighborhoodTypeGlobal ? globals[kNeighborhoodTypeGlobal] : std::int16_t{0};
        const auto worth = ts2::sim::lotWorth(simulation.world(), simulation.code(), type, lot, simulation.world().lotNumber() == lot);
        return worth ? ts2::content::moneyText(*worth) : std::string{};
    };
    if (destination_.open(screen_, uiWidth_, uiHeight_, std::move(hoods), lotsOf, priceOf, purpose, std::move(texts))) {
        endCameraDrag();
        pausedBeforeDestination_ = lotLife_->paused();
        lotLife_->setPaused(true);
    } else {
        ts2::diag::warnOnce("destination box: its UI script is missing, the trip is cancelled");
        world.answerDestination(std::nullopt);
    }
}

void Game::destinationClicked(int window) {
    constexpr std::uint32_t kOkText = 0x008E0001;  // a string id, leakcheck: ok
    constexpr std::uint32_t kNoLots = 0x00CE000A, kNoVacationLots = 0x00DD001F, kPickLot = 0x00CE0007, kLotBusy = 0x00D20015, kLotOwned = 0x00D20016;  // string ids, leakcheck: ok
    constexpr int kOkButton = 2;
    using Kind = app::DestinationDialog::Answer::Kind;
    const auto answer = destination_.clicked(screen_, window);
    if (!answer) {
        return;
    }
    if (answer->kind == Kind::Go || answer->kind == Kind::Cancel) {
        if (lotLife_) {
            lotLife_->simulation().world().answerDestination(
                answer->kind == Kind::Go ? std::optional(ts2::sim::World::Destination{answer->neighborhood, answer->lot}) : std::nullopt);
        }
        closeDestination();
        return;
    }
    const std::uint32_t text = answer->kind == Kind::PickLot    ? kPickLot
                               : answer->kind == Kind::LotBusy  ? kLotBusy
                               : answer->kind == Kind::LotOwned ? kLotOwned
                               : destination_.onVacation() ? kNoVacationLots : kNoLots;
    destinationNotice_.open(screen_, uiWidth_, uiHeight_, gameName(), data_.text(kNeighborhoodText, text), {{kOkButton, data_.text(kUiText, kOkText)}}, nullptr);
}

void Game::closeDestination() {
    if (lotLife_ && pausedBeforeDestination_) {
        lotLife_->setPaused(*pausedBeforeDestination_);
    }
    pausedBeforeDestination_.reset();
    destination_.close(screen_);
}

// Message boxes. Button ids start at 2, and an empty label reads OK, Yes, No or Cancel. Pauses the
// game.
void Game::updateMessage() {
    constexpr std::uint32_t kOkText = 0x008E0001, kCancelText = 0x008E0002, kYesText = 0x008E0003, kNoText = 0x008E0004;  // string ids, leakcheck: ok
    constexpr std::uint32_t kFirstButton = 2;
    auto& world = lotLife_->simulation().world();
    const auto* asked = world.messageAsked();
    if (asked == nullptr) {
        closeMessage();
        return;
    }
    if (messageBox_.isOpen() && (asked->asker != messageAsker_ || asked->message != messageText_)) {
        closeMessage();
    }
    if (messageBox_.isOpen()) {
        // Unanswered, it presses its last button, paused or not.
        if (messageTimeoutNs_ != 0 && ts2::platform::ticksNs() >= messageTimeoutNs_) {
            answerMessage(static_cast<std::uint8_t>(asked->buttons.empty() ? 0 : asked->buttons.size() - 1));
        }
        return;
    }
    std::optional<ts2::tga::Pixels> picture;
    if (asked->pictureNeighbor != 0 || asked->pictureType != 0) {
        picture = framedPicture(lotUi_.messagePicture(*lotLife_, asked->pictureNeighbor, asked->pictureType));
        constexpr std::uint64_t kMostWaitNs = 2'000'000'000;
        const std::uint64_t now = ts2::platform::ticksNs();
        if (!picture && messageAskedAt_ == 0) {
            messageAskedAt_ = now;
        }
        if (!picture && now - messageAskedAt_ < kMostWaitNs) {
            return;
        }
    }
    messageAskedAt_ = 0;
    const bool yesNo = asked->buttons.size() > 1;
    const std::array<std::uint32_t, 3> usual{yesNo ? kYesText : kOkText, kNoText, kCancelText};
    std::vector<app::DialogBox::Button> buttons;
    for (std::size_t i = 0; i < asked->buttons.size() && i < usual.size(); ++i) {
        const std::string& own = asked->buttons[i];
        buttons.push_back({kFirstButton + static_cast<std::uint32_t>(i), own.empty() ? data_.text(kUiText, usual[i]) : own});
    }
    messageBox_.open(screen_, uiWidth_, uiHeight_, asked->title, asked->message, buttons, picture ? &*picture : nullptr);
    messageAsker_ = asked->asker;
    messageText_ = asked->message;
    // Every type but 4 times out.
    constexpr std::uint64_t kNsPerMs = 1'000'000;
    constexpr std::uint8_t kMessageNoTimeout = 4;
    const auto* tunings = lotLife_->simulation().code().tunings();
    messageTimeoutNs_ = asked->type == kMessageNoTimeout
                            ? 0
                            : ts2::platform::ticksNs() + ts2::fcns::messageBoxMs(tunings, asked->message.size()) * kNsPerMs;
    endCameraDrag();
    pausedBeforeMessage_ = lotLife_->paused();
    lotLife_->setPaused(true);
}

// A 40 x 40 picture in the message box's 44 x 44 frame, its corners cut by the shape picture.
std::optional<ts2::tga::Pixels> Game::framedPicture(const std::optional<ts2::tga::Pixels>& picture) {
    constexpr std::uint32_t kBackground = 0xE9000005, kFrame = 0xE9000006, kShape = 0xE9000007;
    if (!picture) {
        return std::nullopt;
    }
    auto out = screen_.data().image(kImages, kBackground);
    const auto frame = screen_.data().image(kImages, kFrame);
    const auto shape = screen_.data().image(kImages, kShape);
    if (!out || !frame || !shape || frame->width != out->width || frame->height != out->height || shape->width != out->width ||
        shape->height != out->height || picture->width > out->width || picture->height > out->height) {
        ts2::diag::warnOnce("message box: its picture frame is missing, the picture is left out");
        return std::nullopt;
    }
    auto over = [&](const ts2::tga::Pixels& top, std::uint32_t x, std::uint32_t y) {
        for (std::uint32_t ty = 0; ty < top.height; ++ty) {
            for (std::uint32_t tx = 0; tx < top.width; ++tx) {
                const std::size_t from = (static_cast<std::size_t>(ty) * top.width + tx) * 4;
                const std::size_t to = (static_cast<std::size_t>(ty + y) * out->width + tx + x) * 4;
                const int a = top.rgba[from + 3];
                for (int c = 0; c < 3; ++c) {
                    out->rgba[to + c] = static_cast<std::uint8_t>((top.rgba[from + c] * a + out->rgba[to + c] * (255 - a) + 127) / 255);
                }
            }
        }
    };
    over(*picture, (out->width - picture->width) / 2, (out->height - picture->height) / 2);
    over(*frame, 0, 0);
    for (std::size_t i = 3; i < out->rgba.size(); i += 4) {
        out->rgba[i] = shape->rgba[i];
    }
    return out;
}

void Game::answerMessage(std::uint8_t button) {
    if (lotLife_) {
        lotLife_->simulation().world().answerMessage(button);
    }
    closeMessage();
}

void Game::closeMessage() {
    if (lotLife_ && pausedBeforeMessage_) {
        lotLife_->setPaused(*pausedBeforeMessage_);
    }
    pausedBeforeMessage_.reset();
    messageAskedAt_ = 0;
    messageTimeoutNs_ = 0;
    messageBox_.close(screen_);
}

void Game::updateBuildBuyBlock() {
    constexpr std::uint8_t kSecretSocietyLot = 4;
    const auto& world = lotLife_->simulation().world();
    const bool blocked = world.buildBuyBlocked();
    if (blocked != buildBuyBlocked_) {
        buildBuyBlocked_ = blocked;
        ts2::diag::step(blocked ? "Build/Buy blocked by the lot's scripts" : "Build/Buy open");
    }
    lotUi_.allowBuildBuy(!blocked);
    lotUi_.setFamily(lotLife_->familyHasMembers());
    const bool save = world.saveLotEnabled();
    lotUi_.allowSaving(save, save && world.lotType() != kSecretSocietyLot);
    updateBuildShop();
}

// The open neighborhood or a sub-neighborhood of it, by its id.
std::optional<Game::CollegePick> Game::neighborhoodById(std::int32_t id) const {
    std::error_code ec;
    for (const auto& file : std::filesystem::directory_iterator(openFolder_, ec)) {
        if (file.path().extension() != ".package") {
            continue;
        }
        try {
            const auto identity = ts2::content::neighborhoodIdentity(file.path());
            if (identity && identity->id == id) {
                return CollegePick{file.path(), app::namedNeighborhood(file.path()).name};
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("a neighborhood package can't be read: ") + ex.what());
        }
    }
    return std::nullopt;
}

// Leaves the lot for its own neighborhood, or for `other`.
void Game::leaveForNeighborhood(std::optional<CollegePick> other) {
    leaveToCollege_ = std::move(other);
    leaveFor(leaveToCollege_ ? std::optional(openHood_) : std::nullopt);
}

// A script's Exit Lot: saves a changed lot, then opens the neighborhood, with no question. A failed
// save stays on the lot. The main menu's id is not done yet.
void Game::updateExitLot() {
    constexpr std::size_t kCurrentNeighborhoodGlobal = 0x28;
    const auto id = lotLife_->simulation().world().takeExitLot();
    if (!id || !inLot_ || afterShownSave_) {
        return;
    }
    const auto globals = lotLife_->simulation().globals();
    if (globals.size() <= kCurrentNeighborhoodGlobal) {
        return;
    }
    std::optional<CollegePick> other;
    if (static_cast<std::uint16_t>(globals[kCurrentNeighborhoodGlobal]) != *id) {
        other = neighborhoodById(*id);
        if (!other) {
            ts2::diag::warnOnce(std::format("Exit Lot to neighborhood {} isn't done, as the lot's neighborhood has none with this id", *id));
            return;
        }
    }
    ts2::diag::step("Exit Lot (script)");
    if (!lotChanged()) {
        leaveForNeighborhood(std::move(other));
        return;
    }
    saveLotShown([this, other](const std::string& problem) {
        if (!problem.empty()) {
            ts2::diag::error("the lot could not be saved: " + problem);
            return;
        }
        if (inLot_) {
            leaveForNeighborhood(other);
        }
    });
}

// A script's trip to another lot. The lot is saved only when flags 0x7900 allow, else just the
// neighborhood. Lot 0 is the neighborhood. Lots open without a loading screen here on purpose.
void Game::updateTravel() {
    constexpr std::size_t kCurrentNeighborhoodGlobal = 0x28;
    constexpr std::uint32_t kSavedFlags = 0x7900;
    if (!inLot_ || afterShownSave_) {
        return;
    }
    ts2::sim::World& world = lotLife_->simulation().world();
    const auto request = world.takeTravel();
    if (!request) {
        return;
    }
    const auto globals = lotLife_->simulation().globals();
    if (globals.size() <= kCurrentNeighborhoodGlobal) {
        return;
    }
    // Going home asks for the neighborhood the trip is in, so the lot's own one counts.
    const std::int32_t to = world.placedLotNeighborhood(request->lot).value_or(request->neighborhood);
    std::optional<CollegePick> other;
    if (globals[kCurrentNeighborhoodGlobal] != to) {
        other = neighborhoodById(to);
        if (!other) {
            ts2::diag::warnOnce(std::format("travel to neighborhood {} isn't done, as the lot's neighborhood has none with this id", to));
            world.cancelTravel();
            return;
        }
    }
    const std::uint32_t lot = static_cast<std::uint32_t>(request->lot);
    constexpr std::size_t kCurrentFamily = 0x09;
    const auto choice = world.arrivalLots(to, static_cast<std::uint32_t>(static_cast<std::int32_t>(globals[kCurrentFamily])));
    const auto trip = world.tripEnded() ? std::nullopt : std::optional(world.lotTrip());
    ts2::diag::step(std::format("travel to lot {}", lot));
    constexpr std::uint32_t kSavesFlag = 0x800;
    if ((request->flags & kSavesFlag) != 0) {
        lotLife_->simulation().tellSaving(request->flags, 0);
    }
    if (const std::string problem = saveLot((request->flags & kSavedFlags) == kSavedFlags); !problem.empty()) {
        ts2::diag::error("the lot could not be saved: " + problem);
        world.cancelTravel();
        return;
    }
    if (lot != 0) {
        travelTo_ = lot;
        travelTrip_ = trip;
    } else if (trip) {
        arrival_ = Arrival{*trip, to, choice};
    }
    leaveForNeighborhood(std::move(other));
}

void Game::askToLeave(std::optional<std::size_t> hood, bool newNeighborhood) {
    if (!lotChanged()) {
        leaveFor(hood);
        return;
    }
    leaveTo_ = hood;
    openQuitBox(true, true, newNeighborhood);
}

void Game::leaveFor(std::optional<std::size_t> hood) {
    if (hood_.gpu.get() == nullptr && inLot_) {
        leavingFor_ = hood;
        if (!hoodPreparing_.valid()) {
            if (lotLife_) {
                lotLife_->setPaused(true);
            }
            hoodPreparing_ = std::async(std::launch::async, [&renderer = renderer_, &scene = hood_.scene] { return renderer.prepare(scene); });
        }
        return;
    }
    leaveLotFor(hood);
}

void Game::leaveLotFor(std::optional<std::size_t> hood) {
    leaveLot();
    if (const auto made = std::exchange(madeFamily_, std::nullopt)) {
        openFamilyScreen(*made);
    }
    if (!collegesAfterLot_.empty()) {
        lotAfterColleges_ = enteredLot_;
        const auto templates = app::neighborhoodTemplates(install_, openFolder_, makingType_);
        const auto first = std::find_if(templates.begin(), templates.end(), [&](const auto& t) { return t.id == collegesAfterLot_.front(); });
        const std::string name = first != templates.end()                                ? first->name
                                 : collegesAfterLot_.front().empty() && customOrder_ ? customOrder_->name
                                                                                     : std::string{};
        showNeighborhoodMaking(name, makingType_);
    }
    auto college = std::exchange(leaveToCollege_, std::nullopt);
    if (hood && college && *hood < hoods_.size()) {
        chosen_ = *hood;
        hoodFromLot_ = true;
        openNeighborhood(std::move(college));
    } else if (hood && *hood < hoods_.size() && (*hood != openHood_ || openPackage_ != ts2::content::neighborhoodPackage(openFolder_))) {
        chosen_ = *hood;
        hoodFromLot_ = true;
        openNeighborhood();
    }
}

void Game::closeQuitBox() {
    if (inLot_ && lotLife_ && quitBox_.isOpen() && pausedBeforeQuitBox_) {
        lotLife_->setPaused(*pausedBeforeQuitBox_);
    }
    pausedBeforeQuitBox_.reset();
    quitBox_.close(screen_);
    orbit_.keysOn = !chooserOpen();
}

void Game::openLifetimeBenefits() {
    namespace lb = ts2::sim::lifetime_benefits;
    if (!lotLife_ || lotLife_->selected() == 0 || lifetimeBenefits_.isOpen()) {
        return;
    }
    auto& code = lotLife_->simulation().code();
    const auto tables = lb::loadTables(code);
    const auto state = lb::load(lotLife_->simulation().world(), lotLife_->selected());
    if (!tables || !state) {
        return;
    }
    constexpr std::uint16_t kHeaders = 0x93, kAspirationNames = 0x94;
    constexpr std::size_t kNotToddlers = 0, kNotChildren = 1, kSecondary = 2, kPrimary = 3;
    const auto line = [&](std::uint16_t table, std::size_t index) { return code.string(lb::kControllerGroup, table, index).value_or(""); };
    const auto nameOf = [&](int aspiration) {
        const int entry = aspiration + 2;
        const int group = entry >= 0 && static_cast<std::size_t>(entry) < tables->translation.size() ? tables->translation[static_cast<std::size_t>(entry)] : 0;
        return line(kAspirationNames, static_cast<std::size_t>(group));
    };
    app::LifetimeBenefitsDialog::Texts texts;
    constexpr std::uint16_t kBenefits = 0x95;
    constexpr std::size_t kMaxBenefits = 256;  // far more than the game's 44, against a broken table
    for (std::size_t i = 0; i < kMaxBenefits; ++i) {
        auto text = code.string(lb::kControllerGroup, kBenefits, i);
        if (!text) {
            break;
        }
        texts.benefits.push_back(std::move(*text));
    }
    lifetimeBenefitLines_ = texts.benefits;
    const auto name = lotLife_->simName(state->sim);
    texts.name = name.last.empty() ? name.first : name.first + " " + name.last;
    if (state->toddler || state->child) {
        texts.aspiration = texts.secondary = line(kHeaders, state->toddler ? kNotToddlers : kNotChildren);
    } else {
        texts.aspiration = state->growUp ? line(kHeaders, kPrimary) : nameOf(state->primary);
        texts.secondary = state->secondary < 0 ? line(kHeaders, kSecondary) : nameOf(state->secondary);
    }
    constexpr std::uint32_t kMaxPictureSide = 256;
    lifetimePictures_.clear();
    auto pictureOf = [this, &code](int index) -> const ts2::tga::Pixels* {
        auto it = lifetimePictures_.find(index);
        if (it == lifetimePictures_.end()) {
            it = lifetimePictures_.emplace(index, code.image(lb::kControllerGroup, static_cast<std::uint32_t>(index), kMaxPictureSide)).first;
        }
        return it->second ? &*it->second : nullptr;
    };
    (void)lotLife_->simulation().askGlobalTree("CT - Tech Tree UI Opened", {});
    if (lifetimeBenefits_.open(screen_, uiWidth_, uiHeight_, *state, *tables, texts, pictureOf)) {
        endCameraDrag();
        pausedBeforeLifetimeBenefits_ = lotLife_->paused();
        lotLife_->setPaused(true);
    }
}

void Game::answerLifetimeBenefits(bool accepted) {
    namespace lb = ts2::sim::lifetime_benefits;
    if (lotLife_) {
        auto& simulation = lotLife_->simulation();
        auto state = lifetimeBenefits_.state();
        if (accepted) {
            lb::accept(simulation.world(), simulation.vm(), simulation.code(), lifetimeBenefits_.tables(), state);
        } else if (state.saved[4] == 0 && state.pending[4] > 0) {
            lb::dropSecondary(simulation.world(), state);
        }
    }
    secondaryAspiration_.close(screen_);
    lifetimeBenefits_.close(screen_);
    lifetimePictures_.clear();
    if (lotLife_ && pausedBeforeLifetimeBenefits_) {
        lotLife_->setPaused(*pausedBeforeLifetimeBenefits_);
    }
    pausedBeforeLifetimeBenefits_.reset();
}

void Game::lifetimeBenefitsClicked(int window) {
    namespace lb = ts2::sim::lifetime_benefits;
    bool accepted = false;
    if (secondaryAspiration_.isOpen()) {
        if (secondaryAspiration_.clicked(screen_, window, accepted)) {
            answerSecondaryAspiration(accepted);
        }
        return;
    }
    if (lifetimeBenefits_.clicked(screen_, window, accepted)) {
        answerLifetimeBenefits(accepted);
        return;
    }
    if (lifetimeBenefits_.takeSecondaryAsked()) {
        openSecondaryAspiration();
    }
    if (lotLife_) {
        auto& code = lotLife_->simulation().code();
        constexpr std::uint16_t kHeaders = 0x93;
        constexpr std::size_t kSecondaryHeader = 2;
        if (lifetimeBenefits_.takeSecondaryDropped(screen_, code.string(lb::kControllerGroup, kHeaders, kSecondaryHeader).value_or(""))) {
            auto state = lifetimeBenefits_.state();
            lb::dropSecondary(lotLife_->simulation().world(), state);
        }
    }
}

void Game::openSecondaryAspiration() {
    namespace lb = ts2::sim::lifetime_benefits;
    if (!lotLife_) {
        return;
    }
    const auto& state = lifetimeBenefits_.state();
    const auto data = lotLife_->personData(state.sim);
    const auto personValue = [&](std::size_t index) { return index < data.size() ? static_cast<int>(data[index]) : 0; };
    constexpr std::size_t kAspiration = 0x2E, kGender = 0x41, kFlags = 0x54;
    constexpr int kRomanceFamilyBlocked = 0x200;
    constexpr std::uint32_t kNightlife = 1u << 2;
    app::SecondaryAspirationDialog::Inputs in;
    const int secondary = state.secondary >= 0 ? 1 << state.secondary : -1;
    in.secondary = secondary;
    in.primary = personValue(kAspiration) ^ (secondary > 0 ? secondary : 0);
    in.romanceFamilyBlocked = (personValue(kFlags) & kRomanceFamilyBlocked) != 0;
    in.pleasureAvailable = (lotLife_->simulation().installedPacks() & kNightlife) != 0;
    // The question is line 10 for a woman, 9 for a man.
    constexpr std::uint32_t kQuestions = 0xC9;
    const auto name = lotLife_->simName(state.sim);
    const std::string full = app::fullName(name.first, name.last);
    const std::uint32_t questionLine = personValue(kGender) == 1 ? 10 : 9;
    in.question = ts2::content::formatted(screen_.data().text(kLiveText, kQuestions << 16 | questionLine), {full});
    in.lists = aspirationLists();
    if (const auto* portrait = lotUi_.portrait(state.sim)) {
        in.portrait = *portrait;
    }
    in.translation = lifetimeBenefits_.tables().translation;
    in.benefits = lifetimeBenefitLines_;
    auto& code = lotLife_->simulation().code();
    constexpr std::uint32_t kMaxPictureSide = 256;
    auto pictureOf = [this, &code](int index) -> const ts2::tga::Pixels* {
        auto it = lifetimePictures_.find(index);
        if (it == lifetimePictures_.end()) {
            it = lifetimePictures_.emplace(index, code.image(lb::kControllerGroup, static_cast<std::uint32_t>(index), kMaxPictureSide)).first;
        }
        return it->second ? &*it->second : nullptr;
    };
    secondaryAspiration_.open(screen_, uiWidth_, uiHeight_, std::move(in), pictureOf);
}

void Game::answerSecondaryAspiration(bool accepted) {
    namespace lb = ts2::sim::lifetime_benefits;
    const int flag = secondaryAspiration_.secondary();
    secondaryAspiration_.close(screen_);
    if (!accepted || flag <= 0 || !lotLife_) {
        lifetimeBenefits_.secondaryChosen(screen_, -1, "");
        return;
    }
    auto state = lifetimeBenefits_.state();
    lb::setSecondary(lotLife_->simulation().world(), state, flag);
    auto& code = lotLife_->simulation().code();
    const auto& translation = lifetimeBenefits_.tables().translation;
    const int entry = state.secondary + 2;
    const int group = entry >= 0 && static_cast<std::size_t>(entry) < translation.size() ? translation[static_cast<std::size_t>(entry)] : 0;
    constexpr std::uint16_t kAspirationNames = 0x94;
    lifetimeBenefits_.secondaryChosen(screen_, state.secondary, code.string(lb::kControllerGroup, kAspirationNames, static_cast<std::size_t>(group)).value_or(""));
}

// The selected Sim's Family Tree. Pauses the game.
void Game::openFamilyTree() {
    if (!lotLife_ || lotLife_->selected() == 0 || familyTree_.isOpen()) {
        return;
    }
    auto& world = lotLife_->simulation().world();
    app::FamilyTreeDialog::Family family;
    family.ties = [&world](std::int16_t id, ts2::famt::TieType type) { return world.familyTies(id, type); };
    family.hasTies = [&world](std::int16_t id) { return world.hasFamilyTies(id); };
    family.exists = [&world](std::int16_t id) { return world.neighbor(id) != nullptr; };
    family.name = [this](std::int16_t id) {
        const auto name = lotLife_->neighborName(id);
        return name ? app::fullName(name->first, name->last) : std::string{};
    };
    family.grey = [&world](std::int16_t id) {
        constexpr std::size_t kGreyPersonData = 0x44;
        const auto* n = world.neighbor(id);
        return n != nullptr && n->personData.size() > kGreyPersonData && (n->personData[kGreyPersonData] & 1) != 0;
    };
    family.picture = [this](std::int16_t id) { return lotUi_.familyTreePicture(*lotLife_, id); };
    lotUi_.clearFamilyTreePictures();
    if (familyTree_.open(screen_, uiWidth_, uiHeight_, lotLife_->neighborId(lotLife_->selected()), std::move(family))) {
        endCameraDrag();
        pausedBeforeFamilyTree_ = lotLife_->paused();
        lotLife_->setPaused(true);
    }
}

void Game::familyTreeClicked(int window) {
    if (familyTree_.clicked(screen_, window)) {
        closeFamilyTree();
    }
}

void Game::closeFamilyTree() {
    if (lotLife_ && pausedBeforeFamilyTree_) {
        lotLife_->setPaused(*pausedBeforeFamilyTree_);
    }
    pausedBeforeFamilyTree_.reset();
    familyTree_.close(screen_);
}

} // namespace app
