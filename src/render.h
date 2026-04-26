#ifndef HATI_RENDER_H
#define HATI_RENDER_H

/* Turning a pattern back into text.
 *
 * These helpers parse a pattern and then walk the resulting AST to produce two
 * readable forms: an indented tree dump (useful for understanding how a pattern
 * groups and quantifies) and a canonical re-rendering of the pattern (useful
 * for normalising equivalent spellings).  Both throw CompileError when the
 * pattern does not parse. */

#include <string>

namespace hati {

/* An indented, one-node-per-line dump of the parse tree. */
std::string render_ast(const std::string &pattern, unsigned flags = 0);

/* A canonical re-rendering of the pattern reconstructed from its AST.  The
 * result is an equivalent pattern with redundant grouping normalised. */
std::string canonical(const std::string &pattern, unsigned flags = 0);

}  // namespace hati

#endif  // HATI_RENDER_H
