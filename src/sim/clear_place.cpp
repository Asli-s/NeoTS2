#include "sim/clear_place.hpp"

#include "formats/business.hpp"
#include "formats/fami.hpp"
#include "formats/neighborhood_id.hpp"
#include "formats/qfs.hpp"
#include "formats/simi.hpp"
#include "sim/house_move.hpp"
#include "sim/lot_bulldoze.hpp"
#include "sim/move_in_rules.hpp"
#include "sim/move_out.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace ts2::sim {

namespace {

constexpr std::int32_t kCollege = 2, kFirstVacation = 5, kLastPlace = 7;

using Families = std::map<std::uint32_t, fami::Family>;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

std::int32_t typeOf(const dbpf::PackageImage& place) {
    const auto identity = std::ranges::find_if(place.resources, [](const auto& r) { return r.key.type == nhoodid::kType; });
    const std::int32_t type = identity != place.resources.end() ? nhoodid::parse(bodyOf(*identity)).type : 0;
    if (type < kCollege || type > kLastPlace) {
        throw std::runtime_error("it is not a place added to a neighborhood");
    }
    return type;
}

std::vector<nhood::LotDescriptionRecord> lotsOf(const dbpf::PackageImage& place) {
    std::map<std::uint32_t, nhood::LotDescriptionRecord> lots;
    for (const dbpf::StoredResource& r : place.resources) {
        if (r.key.type != nhood::kLotDescriptionType) {
            continue;
        }
        const auto body = bodyOf(r);
        auto lot = nhood::readLotDescriptionRecord(body);
        if (!lot) {
            lot = nhood::readOlderLotDescriptionRecord(body);
        }
        if (!lot) {
            throw std::runtime_error("the description of one of its lots can't be read");
        }
        if (r.key.instance == 0 || r.key.instance > static_cast<std::uint32_t>(std::numeric_limits<std::int16_t>::max())) {
            throw std::runtime_error("one of its lots has a number no lot can have");
        }
        lot->id = static_cast<std::int32_t>(r.key.instance);
        if (!lots.emplace(r.key.instance, std::move(*lot)).second) {
            throw std::runtime_error("it lists a lot twice");
        }
    }
    std::vector<nhood::LotDescriptionRecord> out;
    for (auto& [id, lot] : lots) {
        out.push_back(std::move(lot));
    }
    return out;
}

Families familiesOf(const dbpf::PackageImage& main) {
    Families out;
    for (const dbpf::StoredResource& r : main.resources) {
        if (r.key.type == fami::kType) {
            out.insert_or_assign(r.key.instance, fami::parse(bodyOf(r)));
        }
    }
    return out;
}

// Not in the original game. The household's record would go on naming a deleted lot. What the original
// makes of such a household is not known yet.
void refuseAwayHouseholds(const Families& families, const content::Neighborhood& hood, const std::set<std::int32_t>& lots) {
    for (const auto& [id, family] : families) {
        const bool visits = !lots.contains(family.lot) && lots.contains(family.currentLot);
        if (hood.emptyFamilies.contains(id) || (!visits && !lots.contains(family.vacationLot))) {
            continue;
        }
        const auto name = hood.familyNames.find(id);
        throw std::runtime_error((name != hood.familyNames.end() ? "the " + name->second + " household" : std::string("a household")) +
                                 " is away there and has to go home first");
    }
}

// The one the game takes for the lot's household comes first, those without Sims last.
std::vector<std::uint32_t> householdsOn(const Families& families, const content::Neighborhood& hood, std::int32_t lot) {
    std::vector<std::uint32_t> out;
    for (const auto& [id, family] : families) {
        if (family.lot == lot) {
            out.push_back(id);
        }
    }
    std::ranges::sort(out, [&](std::uint32_t a, std::uint32_t b) {
        const bool aEmpty = hood.emptyFamilies.contains(a), bEmpty = hood.emptyFamilies.contains(b);
        return aEmpty != bEmpty ? bEmpty : fami::comesBefore(families.at(a), a, families.at(b), b);
    });
    return out;
}

struct LotBusiness {
    std::optional<business::Business> record;
    bool unreadable = false;
};

LotBusiness businessOn(const dbpf::PackageImage& place, std::int32_t lot) {
    const auto stored = std::ranges::find_if(
        place.resources, [&](const auto& r) { return r.key.type == business::kType && r.key.instance == static_cast<std::uint32_t>(lot); });
    if (stored == place.resources.end()) {
        return {};
    }
    try {
        return {business::parse(bodyOf(*stored)), false};
    } catch (const std::exception&) {
        return {std::nullopt, true};
    }
}

// In a college only part of a lot's value counts.
std::optional<std::int64_t> worthOf(const nhood::LotDescriptionRecord& lot, std::int32_t placeType, const LotBusiness& own, const fcns::Tunings* tunings,
                                    const PlaceLotReader& reader) {
    if (own.unreadable) {
        return std::nullopt;
    }
    const std::int32_t value = reader.value(lot);
    const std::int64_t home = placeType == kCollege ? simi::collegeLotValue(value, lot.own.type, tunings) : value;
    return home + (own.record ? business::value(*own.record, tunings) : 0);
}

void moveOut(dbpf::PackageImage& main, const dbpf::PackageImage& place, const MoveOut& out) {
    if (const std::string why = moveHouseholdOut(main, place, out); !why.empty()) {
        throw std::runtime_error(why);
    }
}

// Only the lot's own household is paid. A broken neighborhood can have more on it.
void moveHouseholdsOut(dbpf::PackageImage& main, const dbpf::PackageImage& place, const nhood::LotDescriptionRecord& lot,
                       const std::vector<std::uint32_t>& households, bool livedIn, std::optional<std::int64_t> worth) {
    for (std::size_t i = 0; i < households.size(); ++i) {
        const bool lotsOwn = livedIn && i == 0;
        MoveOut out{households[i], lot.id, lot_type::kResidential, 0, 0};
        if (lotsOwn && lot.own.type == lot_type::kApartment) {
            // The place's own package keeps the deposit.
            const auto deposit = apartmentDeposit(place, lot.id);
            if (!deposit) {
                throw std::runtime_error("its inventories could not be read");
            }
            out.worth = worth ? *deposit : 0;
        } else if (lotsOwn) {
            out.lotType = lot.own.type;
            out.worth = static_cast<std::int32_t>(std::clamp<std::int64_t>(worth.value_or(0), 0, std::numeric_limits<std::int32_t>::max()));
        }
        moveOut(main, place, out);
    }
}

} // namespace

ClearedPlace clearPlace(dbpf::PackageImage& main, const dbpf::PackageImage& place, content::Neighborhood hood, const fcns::Tunings* tunings,
                        const PlaceLotReader& reader) {
    ClearedPlace out;
    try {
        const std::int32_t type = typeOf(place);
        const auto lots = lotsOf(place);
        std::set<std::int32_t> ids;
        for (const auto& lot : lots) {
            ids.insert(lot.id);
            out.lots.push_back(lot.id);
            // No grave may go to another lot of the place.
            hood.lotTypes.erase(lot.id);
        }
        if (std::ranges::any_of(main.resources, [&](const auto& r) {
                return r.key.type == nhood::kLotDescriptionType && ids.contains(static_cast<std::int32_t>(r.key.instance));
            })) {
            throw std::runtime_error("the main neighborhood has one of its lots too");
        }
        const Families families = familiesOf(main);
        refuseAwayHouseholds(families, hood, ids);
        for (const auto& lot : lots) {
            const LotBusiness own = businessOn(place, lot.id);
            const auto worth = worthOf(lot, type, own, tunings, reader);
            const auto households = householdsOn(families, hood, lot.id);
            const bool livedIn = !households.empty() && !hood.emptyFamilies.contains(households.front());
            moveHouseholdsOut(main, place, lot, households, livedIn, worth);
            out.households += households.size();
            if (!livedIn && worth) {
                payLotOwner(main, lot, type >= kFirstVacation, *worth);
            }
            const auto saved = reader.lot(lot.id);
            const auto graves = moveGraves(main, hood, static_cast<std::int16_t>(lot.id), saved ? &*saved : nullptr);
            if (!graves) {
                throw std::runtime_error("the neighborhood's list of graves could not be read");
            }
            out.graves += *graves;
        }
    } catch (const std::exception& ex) {
        out.problem = ex.what();
    }
    return out;
}

} // namespace ts2::sim
