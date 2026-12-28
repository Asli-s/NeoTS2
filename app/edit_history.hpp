#pragma once

#include "edit_text.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace app::edit_text {

class History {
public:
    void replace(std::string& text, std::size_t& caret, std::size_t& anchor, std::size_t begin, std::size_t end, const std::string& inserted) {
        begin = std::min(begin, text.size());
        end = std::clamp(end, begin, text.size());
        if (begin == end && inserted.empty()) {
            return;
        }
        // Only an insertion makes room, as in the game.
        if (!inserted.empty() && done_.size() >= kMostEdits) {
            done_.erase(done_.begin(), done_.begin() + static_cast<std::ptrdiff_t>(done_.size() / 4));
        }
        done_.push_back({begin, inserted.size(), text.substr(begin, end - begin), caret, anchor});
        undone_.clear();
        text.replace(begin, end - begin, inserted);
        caret = anchor = begin + inserted.size();
    }

    bool undo(std::string& text, std::size_t& caret, std::size_t& anchor) { return step(done_, undone_, text, caret, anchor); }
    bool redo(std::string& text, std::size_t& caret, std::size_t& anchor) { return step(undone_, done_, text, caret, anchor); }

    void clear() {
        done_.clear();
        undone_.clear();
    }

private:
    static constexpr std::size_t kMostEdits = 0x4000;

    struct Edit {
        std::size_t at = 0;
        std::size_t inserted = 0;  // bytes
        std::string deleted;
        std::size_t caret = 0, anchor = 0;  // before the edit
    };

    static bool step(std::vector<Edit>& from, std::vector<Edit>& to, std::string& text, std::size_t& caret, std::size_t& anchor) {
        if (from.empty()) {
            return false;
        }
        Edit edit = std::move(from.back());
        from.pop_back();
        const std::size_t at = std::min(edit.at, text.size()), inserted = std::min(edit.inserted, text.size() - at);
        to.push_back({at, edit.deleted.size(), text.substr(at, inserted), caret, anchor});
        text.replace(at, inserted, edit.deleted);
        caret = std::min(edit.caret, text.size());
        anchor = std::min(edit.anchor, text.size());
        return true;
    }

    std::vector<Edit> done_, undone_;
};

} // namespace app::edit_text
