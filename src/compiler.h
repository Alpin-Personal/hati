#ifndef HATI_COMPILER_H
#define HATI_COMPILER_H

/* Lower an Ast into a Program.
 *
 * The compiler is a straightforward Thompson construction with back-patching.
 * Each AST node emits a contiguous run of instructions whose entry point is
 * the first instruction emitted for it; control leaves the run by falling
 * through to whatever is emitted next, so concatenation needs no glue.
 * Alternation and the quantifiers introduce Split/Jmp instructions whose
 * targets are patched once the branch lengths are known. */

#include "ast.h"
#include "common.h"
#include "program.h"

namespace hati {

class Compiler {
public:
    Compiler(const Ast &ast, unsigned flags) : ast_(ast), flags_(flags) {}

    /* Emit the whole program into `out`.  Wraps the pattern in the implicit
     * Save 0 / Save 1 that record the overall match extent. */
    void compile(Program &out);

private:
    int emit(Op op, int x = 0, int y = 0, uint32_t cp = 0);
    void emit_node(int node);

    void emit_concat(int node);
    void emit_alternate(int node);
    void emit_star(int node);
    void emit_plus(int node);
    void emit_quest(int node);
    void emit_repeat(int node);
    void emit_capture(int node);
    void emit_look(int node);
    void emit_literal(uint32_t cp);

    /* Patch the pending jump target `slot` to point at the next instruction. */
    int here() const;
    void patch_x(int at, int target);
    void patch_y(int at, int target);

    const Ast &ast_;
    unsigned flags_;
    Program *prog_ = nullptr;
    int depth_ = 0;
};

}  // namespace hati

#endif  // HATI_COMPILER_H
