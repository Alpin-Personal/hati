#include "match.h"

namespace hati {

void Match::set_slots(const std::vector<int> &slots) {
    groups_.clear();
    groups_.reserve(slots.size() / 2);
    for (size_t i = 0; i + 1 < slots.size(); i += 2) {
        Group g;
        g.begin = slots[i];
        g.end = slots[i + 1];
        groups_.push_back(g);
    }
    matched = !groups_.empty() && groups_[0].valid();
}

std::string Match::str(size_t i) const {
    if (i >= groups_.size()) return std::string();
    const Group &g = groups_[i];
    if (!g.valid()) return std::string();
    if (static_cast<size_t>(g.end) > subject_.size || g.begin > g.end)
        return std::string();
    return std::string(subject_.data + g.begin, g.end - g.begin);
}

const Group *Match::by_name(const std::string &name) const {
    for (size_t i = 0; i < names_.size() && i < groups_.size(); i++) {
        if (names_[i] == name) return &groups_[i];
    }
    return nullptr;
}

}  // namespace hati
