#ifndef HATI_DFA_H
#define HATI_DFA_H

/* The lazily-constructed DFA execution engine.
 *
 * For patterns without captures, back-references, look-around or positional
 * assertions, hati can run a deterministic automaton that visits each input
 * byte exactly once with no per-step allocation.  The automaton is built on
 * demand: a DFA state is the epsilon-closure of a set of NFA instructions, and
 * a state's outgoing transitions are computed the first time they are taken and
 * then cached.  Newly discovered states are appended to a growing pool and
 * interned so identical NFA-state sets share one DFA state.
 *
 * The engine answers "does the pattern match starting here, and if so how far"
 * — it does not record capture positions; the public API pairs it with the
 * backtracker when the caller wants groups. */

#include <cstdint>
#include <map>
#include <vector>

#include "match.h"
#include "program.h"

namespace hati {

/* True when `prog` uses only features the DFA can execute. */
bool dfa_supported(const Program &prog);

class Dfa {
public:
    explicit Dfa(const Program &prog) : prog_(prog) {}

    /* Longest match beginning exactly at `start`; returns the end offset, or
     * -1 when the pattern does not match there.  Builds states lazily. */
    int run(Span text, int start);

private:
    static const int kUnknown = -1;  /* transition not yet computed  */
    static const int kDead = -2;     /* transition leads nowhere     */

    struct DState {
        std::vector<int> pcs;      /* sorted consuming/Match NFA pcs  */
        int next[256];             /* cached byte transitions         */
        bool matched = false;      /* closure contains Op::Match      */
        int id = 0;                /* this state's index in states_   */

        /* Fast-path link for the byte this state most recently consumed:
         * repeated bytes are common, so caching the destination lets the run
         * loop skip the next[] lookup. */
        DState *hot_target = nullptr;
        int hot_byte = -1;

        DState() {
            for (int i = 0; i < 256; i++) next[i] = kUnknown;
        }
    };

    /* Expand the epsilon-closure of `pcs` (following Jmp/Split/Save) into the
     * set of consuming/Match instructions, and intern the resulting state. */
    int intern(const std::vector<int> &pcs);
    void closure(int pc, std::vector<int> *out, std::vector<char> *seen) const;

    /* Compute (and return) the state reached from state `id` on byte `b`. */
    int transition(int id, unsigned char b);

    const Program &prog_;
    std::vector<DState> states_;
    std::map<std::vector<int>, int> intern_;
};

}  // namespace hati

#endif  // HATI_DFA_H
