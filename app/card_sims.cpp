#include "card_sims.hpp"

#include "content/neighborhood.hpp"
#include "content/target_pictures.hpp"
#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "content/wants.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/objd.hpp"
#include "formats/resource_types.hpp"
#include "formats/str.hpp"
#include "sim/want_refill.hpp"

#include <array>
#include <exception>

namespace app {

namespace {

namespace fs = std::filesystem;

using AspirationLevels = std::map<int, std::array<std::int32_t, 7>>;

const AspirationLevels& aspirationLevels(const fs::path& install) {
    static const AspirationLevels levels = [&] {
        const auto tuning = ts2::content::wantTuningPackage(install);
        return tuning ? ts2::content::parseAspirationLevels(ts2::content::loadWantTuning(*tuning)) : AspirationLevels{};
    }();
    return levels;
}

CharacterFiles characterFiles(const fs::path& neighborhood) {
    CharacterFiles files;
    for (const fs::path& file : ts2::content::characterFiles(neighborhood)) {
        try {
            ts2::dbpf::Package package{file};
            for (const auto& e : package.entries()) {
                if (e.key.type == ts2::types::kObjectDefinition) {
                    files.emplace(ts2::objd::parse(package.read(e)).guid(), file);
                    break;
                }
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("neighborhood: a character file that can't be read has no portrait: ") + ex.what());
        }
    }
    return files;
}

std::pair<std::string, std::string> nameIn(ts2::dbpf::Package& package) {
    constexpr std::size_t kFirstName = 0, kSurname = 2;
    std::optional<std::uint32_t> strings;
    for (const auto& e : package.entries()) {
        if (e.key.type == ts2::types::kObjectDefinition) {
            strings = static_cast<std::uint16_t>(ts2::objd::parse(package.read(e)).field(ts2::objd::field::kCatalogStringsId));
            break;
        }
    }
    for (const auto& e : package.entries()) {
        if (strings && e.key.type == ts2::types::kCatalogString && e.key.instance == *strings) {
            const auto table = ts2::str::parse(package.read(e));
            const auto lines = table.inLanguage(ts2::str::textLanguage());
            const auto line = [&](std::size_t n) { return n < lines.size() ? lines[n]->value : std::string{}; };
            return {line(kFirstName), line(kSurname)};
        }
    }
    return {};
}

} // namespace

std::pair<std::string, std::string> characterName(const fs::path& file) {
    ts2::dbpf::Package package{file};
    return nameIn(package);
}

std::shared_future<CharacterFiles> charactersOnDemand(const fs::path& neighborhood) {
    return std::async(std::launch::deferred, [neighborhood] { return characterFiles(neighborhood); }).share();
}

CardSim cardSim(const ts2::sdsc::SimDescription& sim, const ts2::ngbh::Inventory* inventory) {
    constexpr std::size_t kAspiration = 0x2E, kLifeStage = 0x3A, kGender = 0x41, kBodyFlags = 0x51, kLifeStates = 0x54, kScore = 0xA2, kYoungAdult = 0xAF, kSpecies = 0xBA;
    constexpr std::uint32_t kSecondaryAspiration = 0x53D08989;
    const auto value = [&](std::size_t n) -> std::int16_t { return n < sim.personData.size() ? sim.personData[n] : std::int16_t{0}; };
    CardSim out;
    out.guid = sim.guid;
    out.pet = value(kSpecies) != 0;
    out.woman = value(kGender) != 0;
    out.lifeStage = value(kLifeStage);
    out.bodyFlags = value(kBodyFlags);
    out.lifeStates = value(kLifeStates);
    out.points = value(kScore) * 10;
    if (sim.personData.size() > kLifeStage) {
        out.portraitImage = ts2::content::portraitImage(out.lifeStage, value(kYoungAdult) != 0);
    }
    if (out.pet) {
        return out;
    }
    // A Sim's aspiration holds both flags once it has a second one, whose token tells which it is.
    out.aspiration = value(kAspiration);
    if (inventory == nullptr) {
        return out;
    }
    for (const auto* tokens : {&inventory->singular, &inventory->counted}) {
        for (const auto& token : *tokens) {
            if (token.guid == kSecondaryAspiration && !token.properties.empty()) {
                if (token.properties[0] > 0) {
                    out.aspiration = static_cast<std::int16_t>(out.aspiration ^ token.properties[0]);
                }
                return out;
            }
        }
    }
    return out;
}

void completeCardSims(std::vector<CardSim>& sims, const CharacterFiles& files, const fs::path& install) {
    const AspirationLevels& levels = aspirationLevels(install);
    for (CardSim& sim : sims) {
        constexpr std::int32_t kNormal = 2;
        const auto age = levels.find(ts2::sim::wantAgeCode(sim.lifeStage));
        sim.level = age != levels.end() ? ts2::sim::aspirationBand(age->second, sim.points) : kNormal;
        sim.meter = age != levels.end() ? ts2::sim::aspirationLevel(age->second, sim.points) : 0;
        const auto file = files.find(sim.guid);
        if (file == files.end()) {
            continue;
        }
        sim.file = file->second;
        try {
            ts2::dbpf::Package package{sim.file};
            const auto [first, last] = nameIn(package);
            sim.name = ts2::content::fullName(first, last);
            if (!sim.portraitImage) {
                continue;
            }
            if (const auto portrait = ts2::content::readCharacterPortrait(sim.file, *sim.portraitImage)) {
                // Portraits keep premultiplied colour, which the screen takes straight.
                sim.portrait = ts2::content::unpremultiplied(ts2::content::cubicScaled(*portrait, kCardSimSide, kCardSimSide));
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("neighborhood: a Sim's name or portrait can't be read: ") + ex.what());
        }
    }
}

} // namespace app
