#pragma once

namespace ts2::content {
class ResourceIndex;
}

// simrun <install> --check-made-household <neighborhood package before> <the game's after> <household id>...:
// makes the game's new households again in the order given and returns 0 when all match.
int checkMadeHouseholds(ts2::content::ResourceIndex& index, const char* install, int count, char** args);
