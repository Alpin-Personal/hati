#ifndef HATI_PROGRAM_H
#define HATI_PROGRAM_H

/* The compiled form of a pattern: a flat array of instructions that any of the
 * three execution engines can interpret.
 *
 * The instruction set is deliberately small.  Literals lower to Byte (for a
 * single ASCII byte) or Codepoint (for a decoded code point); everything set-like
 * lowers to Class, which indexes a side table of CharSets.  Control flow is
 * expressed with Jmp and the two-way Split, exactly as in Thompson's original
 * construction, so the same program drives both the backtracking matcher and
 * the NFA simulations. */

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "charset.h"

namespace hati {

struct Program;

enum class Op : uint8_t {
    Match,    /* accept the current match attempt                  */
    Byte,     /* consume one byte equal to `arg`                   */
    Uchar,    /* consume one code point equal to `cp`              */
    Class,    /* consume one code point in classes[`arg`]          */
    Any,      /* consume any one byte / code point                 */
    Split,    /* fork: prefer `x`, then `y`                        */
    Jmp,      /* continue at `x`                                   */
    Save,     /* store the input position into capture slot `arg`  */
    Assert,   /* zero-width assertion of kind `arg` (AssertKind)   */
    Backref,  /* match text equal to captured group `arg`          */
    Look,     /* zero-width look-around; `x` indexes Program::looks */
    Nop,      /* no operation (peephole placeholder)               */
};

/* Flag bits packed into Inst::y for Op::Look. */
enum LookFlag {
    L_Ahead = 1,   /* look-ahead when set, look-behind when clear  */
    L_Negate = 2,  /* negative assertion                           */
};

/* Zero-width assertion kinds, stored in Inst::x for Op::Assert. */
enum AssertKind {
    A_BeginText,    /* \A — start of subject                        */
    A_EndText,      /* \z — end of subject                          */
    A_BeginLine,    /* ^  — start of subject or after a newline     */
    A_EndLine,      /* $  — end of subject or before a newline      */
    A_WordBoundary, /* \b                                           */
    A_NoWordBound,  /* \B                                           */
};

struct Inst {
    Op op = Op::Nop;
    int32_t x = 0;      /* jump target / class id / slot / assert / group  */
    int32_t y = 0;      /* second target for Split                          */
    uint32_t cp = 0;  /* code point for Op::Uchar / byte for Op::Byte      */
};

/* A fully compiled pattern.  Immutable once built; safe to share for reads. */
struct Program {
    std::vector<Inst> code;
    std::vector<CharSet> classes;
    std::vector<std::shared_ptr<Program>> looks;  /* compiled look-arounds  */
    std::vector<std::string> group_names;         /* by group index, "" if  */
                                                  /* anonymous              */

    int start = 0;          /* entry program counter                        */
    int num_captures = 0;   /* highest group index; slots = 2*(n+1)         */
    unsigned flags = 0;

    /* Search optimisation hints filled in by the optimizer. */
    bool anchored_begin = false;  /* pattern can only match at position 0    */
    std::string required_prefix;  /* a literal every match must begin with   */
    int prefix_class = -1;        /* class id every match's first byte is in  */

    bool needs_backtrack = false;  /* uses back-references / look-around      */
    bool needs_captures = false;   /* records more than the whole match       */

    int size() const { return static_cast<int>(code.size()); }
    int slot_count() const { return 2 * (num_captures + 1); }

    /* Human-readable disassembly, used by the CLI's --dump and by tests. */
    std::string disassemble() const;
};

}  // namespace hati

#endif  // HATI_PROGRAM_H
