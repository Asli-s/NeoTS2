#pragma once

#include <cstdint>

// simrun <install> --check-lot-household <neighborhood folder before> <the game's after> <catalog lot
// package> <lot id> <first wardrobe entry>: places a lived-in catalog lot's household into the
// neighborhood as importLotHousehold does, with the GUIDs the game gave the Sims (read from the
// family record it wrote), and prints each record of the neighborhood package, the lot file and the
// character files that differs from the game's.
int checkLotHousehold(const char* install, const char* before, const char* after, const char* catalogLot, std::int32_t lotId,
                      std::uint32_t firstWardrobeEntry);
