#ifndef HATI_ANALYZE_H
#define HATI_ANALYZE_H

/* Static analysis of a compiled Program.
 *
 * Once a pattern has been lowered to a flat instruction program the shape of
 * every possible match is fixed, so a number of useful properties can be read
 * straight off the code without ever touching a subject string.  This module
 * answers two questions:
 *
 *   - How wide is a match?  By treating the program as a control-flow graph we
 *     find the shortest and longest path (measured in consumed bytes) from the
 *     entry point to an accepting Match instruction.  The result is a lower
 *     bound, and either an upper bound or "unbounded" when a loop can pump an
 *     arbitrary amount of input.
 *
 *   - Which features does the pattern use?  Back-references and look-around
 *     force the backtracking engine and rule out the linear-time simulations,
 *     so callers routinely want a quick feature summary.
 *
 * Everything here is read-only; a Program is never modified. */

#include <string>

#include "program.h"

namespace hati {

/* A digest of everything the analyzer learns about a program.  All widths are
 * in bytes of consumed input. */
struct ProgramStats {
    int inst_count = 0;      /* number of instructions in the program        */
    int class_count = 0;     /* distinct character classes referenced        */
    int capture_count = 0;   /* capturing groups, excluding the whole match  */
    int look_count = 0;      /* look-around sub-programs referenced          */

    int min_width = 0;       /* fewest bytes any match can consume           */
    long max_width = 0;      /* most bytes a match can consume, or -1 if      */
                             /* unbounded (a loop lies on a path to Match)    */

    bool matches_empty = false;  /* the pattern can match the empty string   */
    bool has_backref = false;    /* uses at least one back-reference         */
    bool has_look = false;       /* uses at least one look-around            */
    bool anchored_start = false; /* every match is pinned to the start       */
};

/* Compute the statistics above for `prog`.  Runs in time linear in the program
 * size and never allocates proportional to the subject. */
ProgramStats analyze(const Program &prog);

/* Render a short, human-readable summary of `prog`'s statistics — a handful of
 * clauses such as "anchored at start; matches 3..8 bytes; 2 capture groups;
 * uses back-references".  Intended for the CLI's --explain output and for
 * diagnostics, not for machine consumption. */
std::string explain(const Program &prog);

}  // namespace hati

#endif  // HATI_ANALYZE_H
