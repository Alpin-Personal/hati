#ifndef HATI_PREFILTER_H
#define HATI_PREFILTER_H

/* A cheap pre-filter for regex search.
 *
 * Running the full matcher over every subject is wasteful when a pattern is
 * pinned to some literal text: `error: .*` can only match a line that contains
 * the four bytes "error", so any subject lacking that run can be rejected
 * outright without ever entering the NFA.  This file lifts those required
 * literals out of a compiled Program and packs them into an Aho-Corasick
 * automaton, giving a single linear scan that answers "could this subject match
 * at all?".
 *
 * The filter is intentionally one-sided: a false answer is a guarantee that no
 * match exists, but a true answer is only a "maybe".  Correctness therefore
 * means never rejecting a subject that the real matcher would have accepted, so
 * every step below stays conservative and bails out to "cannot filter" the
 * moment it is unsure. */

#include <string>
#include <vector>

#include "common.h"   // Span
#include "program.h"  // Program, Inst, Op

namespace hati {

/* The literals distilled from a program.
 *
 * `literals` is a set of strings with the property that every match of the
 * pattern contains at least one of them as a substring.  `exhaustive` records
 * whether that property was actually proven: when it is true the set is safe to
 * use as a reject filter, and when it is false the extraction gave up part way
 * and the caller must fall back to running the full engine. */
struct LiteralSet {
    std::vector<std::string> literals;
    bool exhaustive = false;
};

/* Inspect a compiled program and return the literal strings a match must
 * contain.  See prefilter.cpp for the exact walk; the short version is that we
 * either find one required run of bytes, or an opening alternation whose
 * branches are all literal, and otherwise report `exhaustive = false`. */
LiteralSet extract_literals(const Program &prog);

/* A classic Aho-Corasick multi-string matcher.
 *
 * Strings are added one at a time, `build()` wires up the failure and output
 * links, and afterwards the automaton can scan a subject in a single pass.  The
 * trie is held in flat vectors so there is no per-node heap churn and nothing
 * to free by hand. */
class AhoCorasick {
public:
    AhoCorasick();

    /* Register a needle.  Empty strings are ignored: they would match at every
     * position and so carry no filtering power. */
    void add(const std::string &s);

    /* Compute failure links and merge output sets.  Must be called once, after
     * the last add() and before any query.  Calling it again is harmless. */
    void build();

    /* True if any registered string occurs as a substring of `text`.  An
     * automaton with no strings can filter nothing, so it reports true. */
    bool contains(Span text) const;

    /* The end offset (one past the last byte) of the first registered string to
     * finish while scanning `text`, or -1 if none matches.  With no strings it
     * returns 0, matching the "empty prefix at the start" convention. */
    int first_match_end(Span text) const;

    /* Number of distinct strings added (empties excluded). */
    size_t size() const { return num_strings_; }

private:
    /* One trie node.  `next` is a dense 256-way transition table; after build()
     * it holds the goto/failure-merged automaton so a scan never has to chase
     * failure links at query time.  `terminal` marks a node where at least one
     * needle ends, directly or via the output chain. */
    struct Node {
        int next[256];
        int fail = 0;
        bool terminal = false;
        int depth = 0;  // length of the string spelled out by this node
    };

    std::vector<Node> nodes_;
    size_t num_strings_ = 0;
    bool built_ = false;

    int new_node(int depth);
};

/* Ties the two pieces together: build the literals for a program once, and then
 * ask cheap yes/no questions per subject.
 *
 * When the extracted literals are exhaustive and non-empty the prefilter is
 * `active()` and `may_match` delegates to the automaton.  In every other case
 * it is inactive and `may_match` conservatively returns true, letting the real
 * matcher decide. */
class Prefilter {
public:
    explicit Prefilter(const Program &prog);

    /* False only when the automaton proves the subject cannot match. */
    bool may_match(Span text) const;

    /* True when the filter carries real rejecting power. */
    bool active() const { return active_; }

private:
    bool active_ = false;
    AhoCorasick ac_;
};

}  // namespace hati

#endif  // HATI_PREFILTER_H
