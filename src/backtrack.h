#ifndef HATI_BACKTRACK_H
#define HATI_BACKTRACK_H

/* The backtracking execution engine.
 *
 * This is the most capable of the three engines: it supports capturing groups,
 * back-references and look-around, at the cost of worst-case exponential time
 * on adversarial patterns (bounded here by a step budget).  It interprets the
 * compiled Program with an explicit choice-point stack rather than native
 * recursion, so deeply nested quantifiers do not risk the C++ call stack.
 *
 * A run records capture positions into a caller-supplied slot vector.  The same
 * engine object may be reused across matches; each run() resets its state. */

#include <vector>

#include "match.h"
#include "program.h"

namespace hati {

class BacktrackVM {
public:
    explicit BacktrackVM(const Program &prog) : prog_(prog) {}

    /* Try to match the program against `text` beginning exactly at `start`.
     * On success returns true and fills `slots` (size prog.slot_count()) with
     * capture offsets; on failure returns false and leaves `slots` unspecified.
     * `budget` bounds the number of instructions executed before the match is
     * abandoned (reported as no-match). */
    bool run(Span text, int start, std::vector<int> &slots, long budget);

private:
    /* A saved snapshot of the capture slots, taken when a choice point is
     * created.  Restoring it rolls every capture back to the split. */
    struct CapFrame {
        std::vector<int> slots;
    };

    /* A deferred alternative: resume at `pc`/`sp` with the captures restored
     * from `frame` (its snapshot index in savestack_). */
    struct Choice {
        int pc;
        int sp;
        size_t frame;
    };

    bool assertion_holds(int kind, Span text, int sp) const;
    bool run_look(int look_index, bool ahead, Span text, int sp);

    const Program &prog_;
    std::vector<int> caps_;
    std::vector<Choice> choices_;
    std::vector<CapFrame> savestack_;
};

}  // namespace hati

#endif  // HATI_BACKTRACK_H
