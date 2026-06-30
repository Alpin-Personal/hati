/* Implementation of the multi-pattern matcher.
 *
 * The design keeps a plain vector of compiled Regex objects and treats each of
 * them as a black box: we ask a single pattern for its own leftmost match with
 * Regex::search / Regex::search_from and combine the answers.  Because every
 * single pattern already returns *its* leftmost occurrence, the global leftmost
 * is simply the best of those per-pattern answers — there is no need to sweep
 * start positions by hand. */

#include "multi.h"

namespace hati {

/* A small internal record describing one pattern's answer for a query: the id
 * of the pattern, whether it matched, and the winning byte range.  Keeping the
 * comparison logic here rather than inline makes the two different tie-breaking
 * policies (leftmost vs. scan) easier to read. */
namespace {

struct Candidate {
    int id = -1;
    int begin = 0;
    int end = 0;
    bool valid = false;
};

/* leftmost() ordering: earlier start wins; on a tie the shorter match wins;
 * on a further tie the smaller id wins.  Returns true when `a` should be
 * preferred over the incumbent `b`. */
bool better_leftmost(const Candidate &a, const Candidate &b) {
    if (!b.valid) return a.valid;
    if (!a.valid) return false;
    if (a.begin != b.begin) return a.begin < b.begin;
    if (a.end != b.end) return a.end < b.end;
    return a.id < b.id;
}

/* scan() ordering: earlier start wins; on a tie the *longer* match wins (greedy
 * tokenising); on a further tie the smaller id wins. */
bool better_scan(const Candidate &a, const Candidate &b) {
    if (!b.valid) return a.valid;
    if (!a.valid) return false;
    if (a.begin != b.begin) return a.begin < b.begin;
    if (a.end != b.end) return a.end > b.end;
    return a.id < b.id;
}

}  // namespace

int MultiRegex::add(const std::string &pattern, unsigned flags) {
    /* Regex::compile throws CompileError on a bad pattern.  We build the Regex
     * first and only touch res_ once compilation has succeeded, so a throw
     * leaves the set exactly as it was and the returned ids stay dense. */
    Regex re = Regex::compile(pattern, flags);
    int id = static_cast<int>(res_.size());
    res_.push_back(std::move(re));
    return id;
}

std::vector<int> MultiRegex::which(Span text) const {
    std::vector<int> ids;
    /* Patterns are stored in id order, so walking the vector yields ascending
     * ids for free — no sort needed. */
    for (size_t i = 0; i < res_.size(); ++i) {
        if (res_[i].search(text)) {
            ids.push_back(static_cast<int>(i));
        }
    }
    return ids;
}

bool MultiRegex::any(Span text) const {
    for (size_t i = 0; i < res_.size(); ++i) {
        if (res_[i].search(text)) {
            return true;
        }
    }
    return false;
}

int MultiRegex::leftmost(Span text, Match *out) const {
    Candidate best;      /* current winner across all patterns              */
    Match best_match;    /* the Match backing `best`, copied out on success */

    for (size_t i = 0; i < res_.size(); ++i) {
        Match m;
        if (!res_[i].search(text, &m)) {
            continue;
        }

        Candidate cand;
        cand.id = static_cast<int>(i);
        cand.begin = m.begin();
        cand.end = m.end();
        cand.valid = true;

        if (better_leftmost(cand, best)) {
            best = cand;
            best_match = m;
        }
    }

    if (!best.valid) {
        return -1;
    }
    if (out != nullptr) {
        *out = best_match;
    }
    return best.id;
}

std::vector<MultiRegex::Hit> MultiRegex::scan(Span text) const {
    std::vector<Hit> hits;

    /* `cursor` is the byte offset we resume scanning from.  We keep it as an
     * int to line up with Regex::search_from, whose `from` argument is signed.
     * The subject can be larger than INT_MAX in theory, but the engine already
     * works in ints throughout, so we follow suit and stop once we run off the
     * end. */
    const int len = static_cast<int>(text.size);
    int cursor = 0;

    while (cursor <= len) {
        Candidate best;
        Match best_match;

        /* Ask every pattern for its leftmost match at or after the cursor and
         * keep the overall winner under the scan tie-break rules. */
        for (size_t i = 0; i < res_.size(); ++i) {
            Match m;
            if (!res_[i].search_from(text, cursor, &m)) {
                continue;
            }

            Candidate cand;
            cand.id = static_cast<int>(i);
            cand.begin = m.begin();
            cand.end = m.end();
            cand.valid = true;

            if (better_scan(cand, best)) {
                best = cand;
                best_match = m;
            }
        }

        if (!best.valid) {
            /* No pattern matches anywhere at or after the cursor; we are done. */
            break;
        }

        Hit hit;
        hit.id = best.id;
        hit.begin = best.begin;
        hit.end = best.end;
        hit.text = best_match.str(0);
        hits.push_back(std::move(hit));

        /* Advance past the hit.  A normal match moves the cursor to its end; a
         * zero-width match (end == begin) would otherwise pin the cursor in
         * place forever, so we step one byte past its start instead.  Because
         * best.begin >= cursor, begin + 1 is always strictly greater than the
         * old cursor, which guarantees the loop terminates. */
        if (best.end > best.begin) {
            cursor = best.end;
        } else {
            cursor = best.begin + 1;
        }
    }

    return hits;
}

}  // namespace hati
