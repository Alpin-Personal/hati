#ifndef HATI_MULTI_H
#define HATI_MULTI_H

/* Multi-pattern matching for hati.
 *
 * A MultiRegex holds a set of independently compiled patterns and answers
 * questions about a subject with respect to the whole set at once: which
 * patterns match, whether any matches, where the globally leftmost match sits,
 * and a left-to-right tokeniser-style scan that greedily picks a winner at each
 * position.  It is a thin composition over the single-pattern Regex class and
 * owns no matching machinery of its own — every decision is expressed in terms
 * of Regex::search / Regex::search_from.
 *
 * Patterns keep the identifier they were assigned by add(): ids are handed out
 * in insertion order starting at zero and never change.  A MultiRegex is
 * copyable and, once no more patterns are being added, safe to share between
 * threads for read-only matching (each query keeps its own scratch state). */

#include <string>
#include <vector>

#include "common.h"
#include "match.h"
#include "regex.h"

namespace hati {

class MultiRegex {
public:
    /* Compile `pattern` and append it to the set, returning its 0-based id.
     * Ids are dense and follow insertion order.  Throws CompileError (the same
     * exception Regex::compile raises) when the pattern is malformed; on that
     * path the set is left unchanged. */
    int add(const std::string &pattern, unsigned flags = F_None);

    /* How many patterns have been added. */
    size_t size() const { return res_.size(); }

    /* True when no pattern has been added yet. */
    bool empty() const { return res_.empty(); }

    /* The ids of every pattern that matches somewhere in `text`, using search
     * semantics (the pattern need not be anchored).  Results are ascending. */
    std::vector<int> which(Span text) const;

    /* True when at least one pattern matches somewhere in `text`. */
    bool any(Span text) const;

    /* The leftmost match across the whole set.  Fills *out (when non-null) with
     * the winning Match and returns the winner's id, or leaves *out untouched
     * and returns -1 when nothing matches.  Candidates are ranked by start
     * offset; ties are broken by the smaller end offset, then by the smaller
     * id. */
    int leftmost(Span text, Match *out = nullptr) const;

    /* A labelled hit produced by scan(): the pattern that won, the byte range
     * it covered, and a copy of the matched text. */
    struct Hit {
        int id;
        int begin;
        int end;
        std::string text;
    };

    /* Every non-overlapping hit, scanning left to right.  At each cursor the
     * pattern with the leftmost start wins; among equally leftmost patterns the
     * longest match wins, then the smallest id.  The cursor then advances past
     * the hit, moving one byte forward on a zero-width match so the scan always
     * makes progress. */
    std::vector<Hit> scan(Span text) const;

private:
    std::vector<Regex> res_;
};

}  // namespace hati

#endif  // HATI_MULTI_H
