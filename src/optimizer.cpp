#include "optimizer.h"

namespace hati {

/* Follow a chain of unconditional jumps starting at `pc` and return the first
 * non-jump instruction's index. */
static int skip_jumps(const Program &prog, int pc) {
    int guard = 0;
    while (pc >= 0 && pc < prog.size() && prog.code[pc].op == Op::Jmp) {
        pc = prog.code[pc].x;
        if (++guard > prog.size()) break;  /* defensive against a jump loop */
    }
    return pc;
}

/* Fold `jmp -> jmp` chains so control-flow instructions point at their final
 * destination.  This is a pure rewrite of targets; instruction positions are
 * left untouched so program counters printed elsewhere stay valid. */
static void thread_jumps(Program &prog) {
    for (Inst &in : prog.code) {
        switch (in.op) {
            case Op::Jmp:
            case Op::Split:
                in.x = skip_jumps(prog, in.x);
                if (in.op == Op::Split) in.y = skip_jumps(prog, in.y);
                break;
            default:
                break;
        }
    }
}

/* Walk the entry of the program past Save instructions and assertions to find
 * the first instruction that actually consumes input. */
static int first_consumer(const Program &prog, int pc, bool *anchored) {
    int guard = 0;
    while (pc >= 0 && pc < prog.size()) {
        const Inst &in = prog.code[pc];
        if (in.op == Op::Save) {
            pc = pc + 1;
        } else if (in.op == Op::Jmp) {
            pc = in.x;
        } else if (in.op == Op::Assert) {
            /* Only \A / a non-multiline ^ (both A_BeginText) pin the match to
             * the start of the subject.  A multiline ^ (A_BeginLine) can match
             * after any newline, so it does not anchor the search. */
            if (in.x == A_BeginText) *anchored = true;
            pc = pc + 1;
        } else {
            return pc;
        }
        if (++guard > prog.size()) break;
    }
    return pc;
}

std::string compute_prefix(const Program &prog) {
    std::string prefix;
    bool anchored = false;
    int pc = first_consumer(prog, prog.start, &anchored);
    while (pc >= 0 && pc < prog.size()) {
        const Inst &in = prog.code[pc];
        if (in.op == Op::Byte) {
            prefix.push_back(static_cast<char>(in.cp));
            pc = skip_jumps(prog, pc + 1);
            /* Step past any Save that sits between literals. */
            while (pc < prog.size() && prog.code[pc].op == Op::Save) pc++;
        } else {
            break;
        }
        if (prefix.size() >= 64) break;  /* long enough to be useful */
    }
    return prefix;
}

void optimize(Program &prog) {
    thread_jumps(prog);

    bool anchored = false;
    int pc = first_consumer(prog, prog.start, &anchored);
    prog.anchored_begin = anchored;

    if (pc >= 0 && pc < prog.size()) {
        const Inst &in = prog.code[pc];
        if (in.op == Op::Class) prog.prefix_class = in.x;
    }

    prog.required_prefix = compute_prefix(prog);
    if (has_flag(prog.flags, F_Anchored)) prog.anchored_begin = true;
}

}  // namespace hati
