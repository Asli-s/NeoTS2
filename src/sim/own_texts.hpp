#pragma once

#include "sim/data_tables.hpp"

#include <string>

namespace ts2::sim {

struct SimObject;

// The texts a player gave an object, such as a novel or sewn clothes. They are kept in its data table
// 1 ("Sales Info"): the name as value 3 and the description as value 4. Empty when it has none, and
// its catalog texts are shown.
std::string ownName(const SimObject& object);
std::string ownName(const DataTables& tables);
std::string ownDescription(const SimObject& object);
// A line shown under the description, value 5 of the same table.
std::string descriptionNote(const SimObject& object);
void setOwnName(SimObject& object, std::string name);
void setOwnTexts(SimObject& object, std::string name, std::string description);

} // namespace ts2::sim
