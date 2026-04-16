#ifndef HATI_THREAD_H
#define HATI_THREAD_H

/* The thread-based NFA execution engine.
 *
 * This engine simulates all NFA threads in lock-step, advancing one input unit
 * at a time, so it runs in time linear in the subject length regardless of how
 * the pattern is written.  Threads carry their capture slots with them and the
 * leftmost-highest-priority thread to reach Match wins, which reproduces the
 * usual leftmost-greedy capture semantics without backtracking.
 *
 * It cannot evaluate back-references or look-around (those need the
 * backtracker); the public API only routes a pattern here when it is free of
 * both. */

#include <vector>

#include "match.h"
#include "program.h"

namespace hati {

class ThreadVM {
public:
    explicit ThreadVM(const Program &prog) : prog_(prog) {}

    /* Match beginning at `start`.  Fills `slots` on success. */
    bool run(Span text, int start, std::vector<int> &slots);

private:
    struct Thread {
        int pc;
        std::vector<int> caps;
    };

    struct ThreadList {
        std::vector<Thread> threads;
        std::vector<int> seen;  /* generation stamp per pc, for dedup */
        int gen = 0;
    };

    void add_thread(ThreadList &list, int pc, int sp, std::vector<int> caps,
                    Span text);
    bool assertion_holds(int kind, Span text, int sp) const;

    const Program &prog_;
};

}  // namespace hati

#endif  // HATI_THREAD_H
