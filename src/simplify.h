#ifndef HATI_SIMPLIFY_H
#define HATI_SIMPLIFY_H

/* Peephole simplification of a compiled Program.
 *
 * The compiler and the optimizer both leave a little slack in the instruction
 * stream: Nop placeholders that were never patched out, jumps that land on
 * other jumps, and the occasional block that nothing can reach any more once a
 * higher pass has rewired the control flow.  None of that changes what the
 * program matches, but it makes the code longer to disassemble, slower to walk
 * in the analysis passes, and generally harder to read.
 *
 * simplify() produces a fresh Program that accepts exactly the same language as
 * its input but is smaller: jump chains are threaded to their eventual landing,
 * Nop instructions are folded out, and anything unreachable from the entry
 * point is dropped.  The remaining instructions are renumbered into a compact,
 * gap-free array and every target is rewritten to the new indexing.
 *
 * This is deliberately an offline utility — the CLI's --dump path and the test
 * suite use it, but the execution engines run the un-simplified program, so the
 * only thing that matters here is that the rewrite is faithful.  We never merge,
 * reorder, or otherwise "improve" instructions; we only remove pure noise and
 * renumber.  That keeps the transformation obviously language-preserving.
 *
 * Everything in this header treats the input Program as read-only. */

#include "program.h"

namespace hati {

/* Return a new Program equivalent to `prog` with jump chains threaded, Nops
 * removed, and unreachable instructions dropped, then all targets renumbered to
 * the compacted indexing.  Classes, look-arounds, group names and every scalar
 * field are carried across unchanged.  The consuming instructions (Byte, Codepoint,
 * Class, Any, Backref) and the zero-width ones that must stay in place relative
 * to them (Save, Assert, Look) keep their order, so the language is identical. */
Program simplify(const Program &prog);

/* Number of instructions reachable from `prog.start`, following Jmp to its
 * target, Split to both targets, and every other instruction to pc+1 (Match is
 * a sink).  Nops are counted while they are still present in the program. */
int count_reachable(const Program &prog);

/* Rough test for a zero-width loop: true when some cycle in the control-flow
 * graph is made up only of epsilon instructions (Jmp and Split), i.e. a loop
 * the matcher could spin around without ever consuming a byte of input.  This
 * is a conservative warning aid, not a proof — it looks only at Jmp/Split edges
 * and ignores whether the surrounding quantifier would actually take the loop. */
bool has_epsilon_cycle(const Program &prog);

}  // namespace hati

#endif  // HATI_SIMPLIFY_H
