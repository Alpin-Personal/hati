#ifndef HATI_OPTIMIZER_H
#define HATI_OPTIMIZER_H

/* Post-compilation analysis.
 *
 * The optimizer never changes what a program matches; it only annotates the
 * Program with facts the search loop can exploit to skip work: whether the
 * pattern is anchored to the start of the subject, a literal byte prefix every
 * match must begin with, and the character class the first byte must belong to.
 * It also folds trivially chained jumps so the engines take fewer hops. */

#include "common.h"
#include "program.h"

namespace hati {

void optimize(Program &prog);

/* Compute the literal prefix a match must start with, if any.  Exposed for the
 * tests; optimize() calls it. */
std::string compute_prefix(const Program &prog);

}  // namespace hati

#endif  // HATI_OPTIMIZER_H
