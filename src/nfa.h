#ifndef HATI_NFA_H
#define HATI_NFA_H

/* An explicit NFA graph view over a compiled Program.
 *
 * The three execution engines all interpret a Program's flat instruction array
 * directly, threading control flow through Split and Jmp on the fly.  That form
 * is compact and fast to run, but it is awkward to look at: the graph structure
 * that Thompson's construction produces is implicit in the pc arithmetic.  This
 * module makes that structure explicit.
 *
 * Building an Nfa turns each instruction index into a state and each possible
 * transition into an edge.  Epsilon edges carry no input (Split, Jmp, Save,
 * Assert and friends); the consuming instructions (Byte, Codepoint, Class, Any)
 * become labelled edges.  The result is meant for visualization and analysis
 * rather than matching — it is a read-only projection of the Program that can
 * be walked, counted, or exported to Graphviz DOT for a picture. */

#include <string>
#include <vector>

#include "program.h"

namespace hati {

/* A single directed transition out of a state.  Epsilon edges consume no
 * input; the remaining kinds mirror the consuming opcodes.  `cp` is only
 * meaningful for Byte/Codepoint edges and `class_id` only for Class edges. */
struct NfaEdge {
    int to = -1;

    enum Kind {
        Epsilon,  /* zero-width move (Split/Jmp/Save/Assert/Nop/...)  */
        Byte,     /* consumes one byte equal to `cp`                */
        Codepoint,     /* consumes one code point equal to `cp`          */
        Class,    /* consumes one code point in classes[`class_id`]   */
        Any,      /* consumes any one byte / code point               */
    };

    Kind kind = Epsilon;
    uint32_t cp = 0;
    int class_id = -1;

    NfaEdge() = default;
    NfaEdge(int dst, Kind k) : to(dst), kind(k) {}
};

/* One node of the graph, corresponding to a single instruction index.  A state
 * is accepting when its instruction is Op::Match. */
struct NfaState {
    int pc = 0;
    bool accept = false;
    std::vector<NfaEdge> edges;
};

/* The graph itself.  Construction is the only work; everything else is a query
 * over the materialised states. */
class Nfa {
public:
    /* Build the graph from a compiled program.  One state is created per
     * instruction index, so state ids line up exactly with program counters. */
    explicit Nfa(const Program &prog);

    /* Total number of states, i.e. the size of the source program. */
    int state_count() const { return static_cast<int>(states_.size()); }

    /* Access a state by id.  `i` must be in [0, state_count()). */
    const NfaState &state(int i) const { return states_[static_cast<size_t>(i)]; }

    /* The entry state id (mirrors Program::start). */
    int start() const { return start_; }

    /* How many states are reachable from the start following any edge. */
    int reachable_count() const;

    /* A Graphviz DOT rendering of the graph, ready to feed to `dot`. */
    std::string to_dot() const;

private:
    std::vector<NfaState> states_;
    int start_ = 0;
};

}  // namespace hati

#endif  // HATI_NFA_H
