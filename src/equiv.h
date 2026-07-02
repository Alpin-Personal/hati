#ifndef HATI_EQUIV_H
#define HATI_EQUIV_H

/* Bounded regular-expression equivalence and containment.
 *
 * Deciding whether two regular expressions describe the same language is, in
 * the general case, a product-automaton construction away — doable, but a fair
 * amount of machinery.  This file takes the pragmatic route instead: it asks
 * the two compiled patterns the same question over and over, feeding both every
 * string up to some small length over a shared alphabet and watching for the
 * first input the two disagree on.
 *
 * The result is *bounded* and therefore only approximate.  If a distinguishing
 * string is found within the length bound the answer is exact — that string is
 * a concrete witness that the two languages differ.  If none is found the most
 * we can honestly say is "equivalent within the bound": a longer string might
 * still separate them.  For the everyday cases the checker is aimed at (test
 * fixtures, refactoring a pattern and confirming it still means the same thing,
 * spotting that one pattern is stricter than another) a handful of characters
 * is plenty, and the bound keeps the whole thing fast and predictable.
 *
 * Both patterns are matched with whole-string semantics (Regex::match), so a
 * string "belongs" to a pattern when the pattern consumes it end to end. */

#include <string>
#include <vector>

#include "common.h"
#include "match.h"
#include "regex.h"

namespace hati {

/* The outcome of a bounded equivalence check.
 *
 * `equivalent` is true when no string up to the length bound was matched by one
 * pattern and rejected by the other.  When a difference *is* found the offending
 * string is reported in `witness`, and `witness_in_a` records which side liked
 * it: true means A matched it and B did not, false means the reverse.
 *
 * `strings_tested` counts how many candidate strings were actually run through
 * both patterns, which is useful both as a rough confidence signal and to tell
 * whether the search hit its internal cap before exhausting the bound. */
struct EquivResult {
    bool equivalent = true;      /* no difference found up to max_len          */
    bool witness_found = false;  /* a distinguishing string exists in the bound */
    std::string witness;         /* accepted by one pattern but not the other  */
    bool witness_in_a = false;   /* true = witness matched A not B, else B not A */
    long strings_tested = 0;
};

/* Decide whether patterns `a` and `b` accept the same language, up to strings
 * of length `max_len` over `alphabet`.
 *
 * When `alphabet` is empty a small alphabet is derived automatically from the
 * literal letters and digits that appear in the two patterns, plus a few common
 * extras ('a', 'b', '0', ' '), so that even patterns built purely out of
 * metacharacters get something meaningful to chew on.
 *
 * Every string of length 0..max_len over the alphabet is enumerated; the first
 * one where A.match and B.match disagree becomes the witness and the search
 * stops.  If the alphabet raised to max_len would blow past an internal cap the
 * enumeration stops early and reports `equivalent` for everything it managed to
 * try — the answer is then only as strong as the strings actually tested. */
EquivResult equivalent(const std::string &a, const std::string &b,
                       int max_len = 6, const std::string &alphabet = "");

/* Bounded language containment: is A's language a subset of B's?
 *
 * Returns true when every string within the bound (over the derived or supplied
 * alphabet) that A matches is also matched by B.  Like `equivalent`, this is a
 * bounded judgement: a false answer is backed by a concrete counterexample,
 * while a true answer means "no counterexample up to the bound". */
bool subset_of(const std::string &a, const std::string &b, int max_len = 6,
               const std::string &alphabet = "");

}  // namespace hati

#endif  // HATI_EQUIV_H
