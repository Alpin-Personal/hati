#ifndef HATI_DFA_MIN_H
#define HATI_DFA_MIN_H

/* An eagerly built, minimized DFA execution engine.
 *
 * Where the lazy Dfa in dfa.h discovers states on demand and caches transitions
 * as they are first taken, MinDfa does all of the work up front: it runs the
 * classic subset construction over the whole 256-byte alphabet to materialise a
 * *complete* deterministic automaton (every state has an outgoing edge for every
 * byte, with a shared dead state absorbing everything that cannot match), and
 * then collapses equivalent states with Hopcroft's partition-refinement
 * algorithm.  The result is a small, dense transition table that runs each input
 * byte through a single array lookup.
 *
 * This trades a heavier build for a leaner, cache-friendly run, and it gives the
 * engine the smallest possible state count — handy for dumping, comparing or
 * embedding automata.  Like the lazy DFA it answers only "does the pattern match
 * here, and how far", never capture positions, and it accepts a program only
 * when dfa_supported() is true (no assertions, back-references, look-around, and
 * not in Unicode mode). */

#include <array>
#include <cstdint>
#include <vector>

#include "common.h"
#include "program.h"

namespace hati {

class MinDfa {
public:
    /* Build and minimize the automaton for `prog`.  When the program uses
     * features the byte DFA cannot execute the object is left un-built and
     * built() returns false; callers should fall back to another engine. */
    explicit MinDfa(const Program &prog);

    /* False when the program is not DFA-executable (see dfa_supported) or when
     * construction hit the state cap. */
    bool built() const { return built_; }

    /* Number of states after minimization, including the dead state. */
    int state_count() const { return static_cast<int>(trans_.size()); }

    /* Longest match beginning exactly at `start`; returns the end offset, or -1
     * when nothing matches there (or the automaton was never built). */
    int run(Span text, int start) const;

    /* True when the pattern matches anywhere in `text`. */
    bool search(Span text) const;

private:
    /* A complete transition table: trans_[state][byte] is the next state, and is
     * always a valid index (dead_ for "no match continues from here"). */
    std::vector<std::array<int, 256>> trans_;
    std::vector<char> accept_;  /* accept_[state] != 0 when state is accepting */
    int start_ = 0;             /* start state id                              */
    int dead_ = 0;              /* absorbing non-accepting sink                */
    bool built_ = false;
};

}  // namespace hati

#endif  // HATI_DFA_MIN_H
