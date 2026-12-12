#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <utility>
#include <vector>

namespace ts2::scene {

template <class State>
class EditHistory {
public:
    static constexpr std::size_t kMost = 100;

    struct Step {
        State state;
        std::uint32_t changed = 0;  // what differs from the Sim before this undo or redo
    };

    void push(State state, std::uint32_t changed) {
        done_.push_back({std::move(state), changed});
        undone_.clear();
        if (done_.size() > kMost) {
            done_.pop_front();
        }
    }

    bool canUndo() const { return done_.size() > 1; }
    bool canRedo() const { return !undone_.empty(); }

    std::optional<Step> undo() {
        if (!canUndo()) {
            return std::nullopt;
        }
        const std::uint32_t changed = done_.back().changed;
        undone_.push_back(std::move(done_.back()));
        done_.pop_back();
        return Step{done_.back().state, changed};
    }

    std::optional<Step> redo() {
        if (!canRedo()) {
            return std::nullopt;
        }
        done_.push_back(std::move(undone_.back()));
        undone_.pop_back();
        return done_.back();
    }

private:
    std::deque<Step> done_;
    std::vector<Step> undone_;
};

} // namespace ts2::scene
