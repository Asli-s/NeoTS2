#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace ts2::dbpf {
class Package;
}

namespace ts2::sim {

class CodeSource;
class Vm;
class World;

// What the global objects of the neighborhood view still have to do in a neighborhood.
struct HoodObjectsDue {
    bool badges = false;
    bool bestFriends = false;
    std::set<std::int16_t> withoutHobby;  // Sims in a family only

    [[nodiscard]] bool any() const { return badges || bestFriends || !withoutHobby.empty(); }
    [[nodiscard]] bool within(const HoodObjectsDue& other) const;
};

// `main` is the main neighborhood's package. Nothing is due when its inventories can't be read.
HoodObjectsDue hoodObjectsDue(dbpf::Package& main);

struct HoodObjectsRun {
    std::size_t objects = 0;
    // How many Sims got one. For best friends, how many had their list gone through.
    int favoriteHobbies = 0, badges = 0, bestFriends = 0;
    std::vector<std::string> problems;
};

// Makes the types with bit 2 of OBJD field 0x2A, as the game does on every entry. Their Init gives favorite
// hobbies, townies' badges and best friends forever, and notes it with a token. `world` holds no lot.
// Left out are the types for businesses and graves (see dismissEmployees and moveGraves), the in-game help,
// the object patcher, whose changes are not known yet, and types mods add.
HoodObjectsRun runHoodObjects(World& world, CodeSource& code, Vm& vm);

// Returns how many descriptions, inventories and tables changed. A Sim whose description can't be written
// gets nothing.
int writeHoodObjects(dbpf::PackageImage& main, const World& world);

// Returns the main package to write, or nothing when nothing changed. It is slow, as it reads the game's
// object code, so ask hoodObjectsDue first.
std::optional<dbpf::PackageImage> openHoodObjects(const std::filesystem::path& install, const std::filesystem::path& opened, std::uint32_t seed,
                                                  HoodObjectsRun& run);

} // namespace ts2::sim
