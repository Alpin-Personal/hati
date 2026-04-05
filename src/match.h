#ifndef HATI_MATCH_H
#define HATI_MATCH_H

/* The result of a successful match.
 *
 * Positions are byte offsets into the subject string; a group that did not
 * participate in the match has both endpoints set to -1.  Group 0 is always
 * the overall match.  A Match keeps a view of the subject so callers can pull
 * the captured text back out without repeating the offsets. */

#include <string>
#include <vector>

#include "common.h"

namespace hati {

struct Group {
    int begin = -1;
    int end = -1;
    bool valid() const { return begin >= 0 && end >= 0; }
};

class Match {
public:
    Match() = default;

    bool matched = false;

    /* Number of groups including group 0. */
    size_t size() const { return groups_.size(); }

    const Group &group(size_t i) const { return groups_[i]; }
    int begin() const { return groups_.empty() ? -1 : groups_[0].begin; }
    int end() const { return groups_.empty() ? -1 : groups_[0].end; }

    /* The captured text of group `i`, or "" when unset. */
    std::string str(size_t i = 0) const;

    /* Look up a named group by name; returns npos-sized group when absent. */
    const Group *by_name(const std::string &name) const;

    /* Internal: build from a slot vector produced by an engine. */
    void set_subject(Span text) { subject_ = text; }
    void set_slots(const std::vector<int> &slots);
    void set_names(const std::vector<std::string> &names) { names_ = names; }

private:
    Span subject_;
    std::vector<Group> groups_;
    std::vector<std::string> names_;  /* parallel to groups_, may be empty */
};

}  // namespace hati

#endif  // HATI_MATCH_H
