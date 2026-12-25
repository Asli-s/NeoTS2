#include "sim/vm_execution.hpp"

#include <cstdint>
#include <optional>
#include <utility>

namespace ts2::sim::vm_detail {

// "Sims Available for Hire" lists the neighbors in the stack object's array 0, and temp 0 says how
// many more the business may have. OK leaves those hired in the array, sets temp 0 to -1 and is true.
// The script then gives them their jobs. Cancel is false.
std::optional<bool> Execution::hireDialog(Frame& f) {
    SimObject* list = world().find(stackObject());
    if (!f.dialogOpen) {
        World::HireRequest request;
        request.asker = me().id;
        request.most = thread_.temps[0];
        if (list != nullptr && !list->arrays.empty()) {
            request.neighbors = list->arrays[0];
        }
        world().askHire(std::move(request));
        f.dialogOpen = true;
        return std::nullopt;
    }
    auto answer = world().takeHireAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    if (!*answer) {
        return false;
    }
    if (list != nullptr && !list->arrays.empty()) {
        list->arrays[0] = std::move(**answer);
    }
    thread_.temps[0] = -1;
    return true;
}

// "Would you like to hire?" about the stack object, a Sim offered a job in person. True for OK.
std::optional<bool> Execution::jobOfferDialog(Frame& f) {
    if (!f.dialogOpen) {
        const SimObject* sim = world().find(stackObject());
        const std::int16_t neighbor = sim != nullptr ? world().neighborIdOf(*sim) : std::int16_t{0};
        if (neighbor == 0) {
            return false;
        }
        world().askHire({me().id, {neighbor}, 1, true});
        f.dialogOpen = true;
        return std::nullopt;
    }
    const auto answer = world().takeHireAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    return answer->has_value();
}

} // namespace ts2::sim::vm_detail
