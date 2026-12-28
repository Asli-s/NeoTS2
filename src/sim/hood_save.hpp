#pragma once

#include "formats/camera_config.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/saved_camera.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <utility>

namespace ts2::sim {

class World;

// Whether a Sim's description in the neighborhood takes person data `index` from the Sim on the lot
// when the lot is saved. The fields it does not take are the ones only the lot uses, such as the
// running interaction, routing, look-at and selection state, and the description keeps its own
// value of those.
bool descriptionTakesPersonData(std::size_t index);

// The person data a Sim's description holds after a save: the Sim's own where the description
// takes it, else `description`'s. Missing values count as 0.
std::array<std::int16_t, 231> savedDescriptionPersonData(std::span<const std::int16_t> description,
                                                         std::span<const std::int16_t> sim);

// The neighbors made since the neighborhood loaded that a save leaves out, with every relationship, member
// and tie naming them. The others are written, which needs their character files (see newCharacterFiles), as
// the game would load a description with no character file behind it. Without a value all are left out.
using LeftOutNeighbors = std::optional<std::set<std::int16_t>>;

// Which records of a lot's save a neighborhood package takes. A lot a sub-neighborhood places (a
// college's) saves its Sims, families and relationships into the main neighborhood's package, where
// they live. Its own description, inventory and weather go into the sub-neighborhood's package.
enum class HoodPart { All, Sims, Place };

struct HoodSaveCounts {
    int descriptions = 0;     // Sim descriptions rewritten
    bool lotDescription = false;  // the lot's description rewritten
    int changedLots = 0;          // lot descriptions and businesses that took what scripts changed
    bool family = false;          // the lot's family rewritten
    // The lot's family and the funds it saved, which become its last saved funds.
    std::optional<std::pair<std::uint32_t, std::int32_t>> savedFunds;
    int relationships = 0;        // relationship records rewritten or added
    int newNeighbors = 0;         // descriptions added for Sims made this run
    int newDna = 0;               // DNA records added for them
    int changedDna = 0;           // DNA records of pets whose look changed
    int familyMembers = 0;        // families whose member list changed
    bool familyTies = false;      // the family ties record rewritten
    bool neighborCounter = false; // the counter new neighbor ids start from rewritten
    int groupNames = 0;           // outing group names written
    int inventories = 0;          // inventories written into the neighborhood record
    int wants = 0;                // wants records written
    int dataTables = 0;           // neighbors whose script data tables were written
    int dataTablesRemoved = 0;    // data table records taken out, their neighbors holding no tables
    bool weather = false;         // the weather record rewritten
};

// Writes into `hood`, the neighborhood package, what the game's save of a lot changes there: the
// description of each Sim on the lot (see savedDescriptionPersonData, starting from the neighbor's
// working copy), and lot `lotId`'s description, whose lot info block becomes the one `lot`, the
// lot's saved package, now holds. The family living on the lot gets the funds the Budget globals in
// `globals` hold, as both its funds and its last saved funds, and another family keeps funds a
// script gave it (World::familyFundsSet). A family keeps the telephone, baby and computer flags this
// run found for it (World::familyHomeFlags). Each relationship record takes the
// values the neighbor's working copy holds now, and a relationship made since that holds values
// gets a new record. The description of a neighbor whose relationships changed is saved again too,
// with its list in the game's table order (see relationship_table.hpp). A Sim made this run gets a
// description and DNA, joins its family's member list and family ties, and the counter new neighbor
// ids start from is saved. Records of another version stay as they are. `part` picks which of these
// records the package takes.
HoodSaveCounts fillNeighborhoodPackage(dbpf::PackageImage& hood, const dbpf::PackageImage& lot, std::uint32_t lotId,
                                       const World& world, std::span<const std::int16_t> globals,
                                       const LeftOutNeighbors& notWritten = std::nullopt, HoodPart part = HoodPart::All);

// The records of a household Create Family saves. No other neighbor's records change, so every
// neighbor made this run must belong to the household.
HoodSaveCounts fillMadeHouseholdPackage(dbpf::PackageImage& hood, const World& world);

std::set<std::int32_t> lotsWithChangedInventories(const World& world);

int saveLotChanges(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut = {}, std::int16_t place = 0);

// Returns whether the package changed. A record that can't be read is left alone.
bool putNeighborhoodCamera(dbpf::PackageImage& hood, const camera::Config& rig, const savedcamera::ViewState& state);

} // namespace ts2::sim
