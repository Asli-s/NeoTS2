#include "sim/move_out.hpp"

#include "diag/log.hpp"
#include "formats/business.hpp"
#include "formats/fami.hpp"
#include "formats/lot_description.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"
#include "formats/sdsc.hpp"
#include "sim/move_in_rules.hpp"
#include "sim/send_to_college.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kPackageGroup = 0xFFFFFFFF;

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

dbpf::StoredResource* find(dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance) {
    const auto it = std::ranges::find(hood.resources, dbpf::ResourceKey{type, kPackageGroup, instance, 0}, &dbpf::StoredResource::key);
    return it != hood.resources.end() ? &*it : nullptr;
}

// The deposit the apartment's inventory keeps, in a token whose property 1 is at least 2. Properties 3
// and 4 are its tens of thousands and the rest.
std::int32_t deposit(const ngbh::Record& record, std::int32_t home) {
    constexpr std::uint32_t kDeposit = 0x14602CE5;
    constexpr std::int32_t kTenThousand = 10000;
    for (const auto& [lot, inventory] : record.lots) {
        if (lot != home) {
            continue;
        }
        const auto token = std::ranges::find(inventory.singular, kDeposit, &xobj::Token::guid);
        if (token != inventory.singular.end() && token->properties.size() > 4 && token->properties[1] >= 2) {
            return token->properties[3] * kTenThousand + token->properties[4];
        }
    }
    return 0;
}

// Takes the Greek house's tokens from every Sim. Property 0 of such a token is the lot. True when any
// was taken.
bool leaveGreekHouse(ngbh::Record& record, std::int32_t home) {
    // Static, as Microsoft's newest compiler can make a second copy of a local list for a lambda. A
    // search that found nothing then looks like a match.
    static constexpr std::array<std::uint32_t, 2> kGreekHouseTokens{0x0EAA2454, 0x2EAA244C};
    bool any = false;
    for (auto& [neighbor, inventory] : record.neighbors) {
        any |= std::erase_if(inventory.singular, [&](const xobj::Token& token) {
                   return std::ranges::find(kGreekHouseTokens, token.guid) != kGreekHouseTokens.end() && !token.properties.empty() && token.properties[0] == home;
               }) > 0;
    }
    return any;
}

std::optional<business::Business> businessOf(const dbpf::PackageImage& placing, std::int32_t home) {
    const auto saved = std::ranges::find_if(placing.resources, [home](const auto& r) {
        return r.key.type == business::kType && r.key.instance == static_cast<std::uint32_t>(home);
    });
    return saved != placing.resources.end() ? std::optional(business::parse(bodyOf(*saved))) : std::nullopt;
}

// False for a Sim who works elsewhere.
bool endJobAt(dbpf::StoredResource& description, std::int32_t home) {
    constexpr std::size_t kWorkplace = 0xC3;
    // Workplace, pay, employee flags, assignment and job level.
    static constexpr std::array<std::size_t, 5> kJob{kWorkplace, 0xC4, 0xC5, 0xC6, 0x39};
    std::optional<sdsc::Record> sim = sdsc::readUpgradedRecord(bodyOf(description));
    if (!sim || sim->personData[kWorkplace] != home) {
        return false;
    }
    for (const std::size_t value : kJob) {
        sim->personData[value] = 0;
    }
    description = dbpf::storeResource(description.key, sdsc::writeRecord(*sim));
    return true;
}

} // namespace

std::optional<std::int32_t> apartmentDeposit(const dbpf::PackageImage& hood, std::int32_t home) {
    const auto tokens = std::ranges::find_if(hood.resources, [](const auto& r) { return r.key.type == ngbh::kType; });
    const auto record = tokens != hood.resources.end() ? ngbh::readAnyRecord(bodyOf(*tokens)) : std::nullopt;
    return record ? std::optional(deposit(*record, home)) : std::nullopt;
}

std::string moveHouseholdOut(dbpf::PackageImage& main, const dbpf::PackageImage& placing, const MoveOut& out) {
    try {
        dbpf::StoredResource* household = find(main, fami::kType, out.family);
        if (household == nullptr) {
            return "the household is not in the neighborhood";
        }
        fami::Family family = fami::parse(bodyOf(*household));
        if (family.extraBytes != 0) {
            return "the household's record holds bytes that can't be written back";
        }
        std::int64_t paid = out.lotType == lot_type::kDorm || out.lotType == lot_type::kGreekHouse ? 0 : out.worth;
        if (out.lotType == lot_type::kApartment) {
            const auto given = apartmentDeposit(placing, out.home);
            if (!given) {
                return "the inventories of its neighborhood could not be read";
            }
            paid = *given;
        } else if (out.lotType == lot_type::kGreekHouse) {
            const auto tokens = std::ranges::find_if(main.resources, [](const auto& r) { return r.key.type == ngbh::kType; });
            std::optional<ngbh::Record> record;
            if (tokens != main.resources.end()) {
                const auto body = bodyOf(*tokens);
                record = ngbh::readRecord(body);
                if (!record) {
                    record = ngbh::readOlderRecord(body);
                }
            }
            if (!record) {
                return "the neighborhood's inventories could not be read";
            }
            if (leaveGreekHouse(*record, out.home)) {
                *tokens = dbpf::storeResource(tokens->key, ngbh::writeRecord(*record));
            }
        }
        family.lot = 0;
        family.currentLot = 0;
        family.funds = static_cast<std::int32_t>(std::clamp<std::int64_t>(family.funds + paid, 0, std::numeric_limits<std::int32_t>::max()));
        family.funds2 = family.funds;
        *household = dbpf::storeResource(household->key, fami::write(family));
        return {};
    } catch (const std::exception& ex) {
        return ex.what();
    }
}

bool emptyHome(dbpf::PackageImage& hood, const MoveOut& out) {
    constexpr std::uint32_t kChanged = 0x20;
    const bool marked = !markMovedOut(hood, {out.home}).empty();
    const auto edit = [&](std::int32_t lot, const auto& change) {
        dbpf::StoredResource* resource = lot != 0 ? find(hood, nhood::kLotDescriptionType, static_cast<std::uint32_t>(lot)) : nullptr;
        if (resource == nullptr) {
            return false;
        }
        const auto body = bodyOf(*resource);
        auto record = nhood::readLotDescriptionRecord(body);
        if (!record) {
            record = nhood::readOlderLotDescriptionRecord(body);
        }
        if (!record) {
            throw std::runtime_error("a lot's description is of a version that can't be written");
        }
        change(*record);
        *resource = dbpf::storeResource(resource->key, nhood::writeLotDescriptionRecord(*record));
        return true;
    };
    if (marked && out.lotType == lot_type::kGreekHouse) {
        edit(out.home, [](nhood::LotDescriptionRecord& lot) { lot.own.type = 0; });
    }
    std::string buildingName;
    const bool building = edit(out.building, [&](nhood::LotDescriptionRecord& lot) {
        buildingName = lot.own.name;
        std::erase_if(lot.entries, [&](const auto& tenant) { return tenant[0] == static_cast<std::uint32_t>(out.home); });
        lot.own.flags |= kChanged;
    });
    if (building && marked) {
        edit(out.home, [&](nhood::LotDescriptionRecord& lot) {
            nhood::correctApartment(lot.value1 != 0, lot.own.type, lot.own.flags);
            if (lot.own.type == lot_type::kApartment && lot.own.name == buildingName) {
                lot.own.name = apartmentName(buildingName, out.family);
            }
        });
    }
    return marked || building;
}

int dismissEmployees(dbpf::PackageImage& main, const dbpf::PackageImage& placing, std::int32_t home) {
    std::optional<business::Business> business;
    try {
        business = businessOf(placing, home);
    } catch (const std::exception& ex) {
        diag::warning(std::format("the business on lot {} could not be read, so its employees keep their jobs: {}", home, ex.what()));
    }
    if (!business) {
        return 0;
    }
    int dismissed = 0;
    for (const auto& [id, employee] : business->employees) {
        dbpf::StoredResource* description = find(main, sdsc::kType, static_cast<std::uint16_t>(id));
        try {
            dismissed += description != nullptr && endJobAt(*description, home) ? 1 : 0;
        } catch (const std::exception& ex) {
            diag::warning(std::format("Sim {} could not be read and keeps the job on lot {}: {}", id, home, ex.what()));
        }
    }
    return dismissed;
}

} // namespace ts2::sim
