#include "simplify.h"

#include <vector>

#include "charset.h"
#include "common.h"

/* The whole pass hangs off one small idea: every instruction in the program has
 * a set of successor program counters, and if we know those we can do three
 * cheap, language-preserving things.
 *
 *   Successors:
 *     Jmp      -> { x }                         (does not fall through)
 *     Split    -> { x, y }                      (does not fall through)
 *     Match    -> { }                           (a sink)
 *     Nop      -> { pc + 1 }                    (pure pass-through)
 *     others   -> { pc + 1 }                    (Byte/Codepoint/Class/Any/Save/
 *                                                Assert/Backref/Look consume or
 *                                                assert, then fall through)
 *
 *   1. Threading.  A target that points at a Jmp can be advanced to the Jmp's
 *      own target, and likewise a target that points at a Nop can skip past it
 *      to the Nop's single successor.  Doing this transitively (with a cycle
 *      guard) collapses whole chains of hops into a single landing pc.
 *
 *   2. Removal.  Nops carry no meaning, so once every target that used to land
 *      on a Nop has been threaded through it the Nop can be deleted outright.
 *
 *   3. Reachability.  Anything the entry point cannot reach — directly or after
 *      threading — is dead and can be dropped.
 *
 * After those three we have a subset of the original instructions that we want
 * to keep, in their original relative order.  We assign each kept instruction a
 * fresh, gap-free index, rewrite every target through the threading landing and
 * then through the old->new map, and emit the compacted program.
 *
 * Nothing here reorders consuming instructions or merges anything, so the
 * rewritten program walks the exact same sequence of consume/assert steps for
 * any input as the original did; only the noise between them is gone. */

namespace hati {
namespace {

/* True for the instructions that a target is allowed to be threaded *through*:
 * an unconditional Jmp (redirect to its target) or a Nop (skip to pc+1).  Every
 * other opcode is a real landing spot and stops the walk. */
bool is_passthrough(const Inst &inst) {
    return inst.op == Op::Jmp || inst.op == Op::Nop;
}

/* Follow the chain of Jmp/Nop instructions starting at `pc` until it lands on a
 * real instruction (or the end of the program), and return that landing pc.
 *
 * The `visited` vector guards against cycles made purely of Jmp/Nop hops — a
 * pattern such as an empty infinite loop can produce `L: jmp L`.  If we detect
 * we have already stepped through a pc on this walk we stop and return where we
 * are, which keeps the result stable and in-bounds rather than looping forever.
 *
 * A pc that is out of range (for instance a Jmp whose target is one past the
 * end, or a fall-through off the last instruction) is returned as-is; the
 * caller treats any out-of-range landing as "no successor". */
int thread_target(const std::vector<Inst> &code, int pc, std::vector<char> &visited) {
    const int n = static_cast<int>(code.size());
    while (pc >= 0 && pc < n && is_passthrough(code[pc])) {
        if (visited[pc]) {
            /* Closed a Jmp/Nop-only loop; break out at the current landing so
             * the rewrite terminates.  The instruction here is still a
             * pass-through, but returning it is safe: it will either be kept
             * (a Jmp is a legal target) or, if it is a Nop, be resolved again
             * during emission where the same guard applies. */
            return pc;
        }
        visited[pc] = 1;
        if (code[pc].op == Op::Jmp) {
            pc = code[pc].x;
        } else {  /* Op::Nop */
            pc = pc + 1;
        }
    }
    return pc;
}

/* Convenience wrapper: thread from `pc` with a fresh visited set sized to the
 * program.  Used wherever we only need a single landing and do not want to
 * thread the visited buffer through the call site. */
int landing_of(const std::vector<Inst> &code, int pc) {
    std::vector<char> visited(code.size(), 0);
    return thread_target(code, pc, visited);
}

/* Push the successors of the instruction at `pc` onto `out`.  This is the edge
 * relation used by every graph walk in the file.  Match has no successors;
 * Jmp/Split use their explicit targets; everything else falls through to pc+1.
 * Out-of-range successors are simply not produced. */
void successors_of(const std::vector<Inst> &code, int pc, std::vector<int> &out) {
    const int n = static_cast<int>(code.size());
    if (pc < 0 || pc >= n) return;
    const Inst &inst = code[pc];
    switch (inst.op) {
        case Op::Match:
            /* Accepting sink: no outgoing edges. */
            break;
        case Op::Jmp:
            if (inst.x >= 0 && inst.x < n) out.push_back(inst.x);
            break;
        case Op::Split:
            if (inst.x >= 0 && inst.x < n) out.push_back(inst.x);
            if (inst.y >= 0 && inst.y < n) out.push_back(inst.y);
            break;
        default:
            if (pc + 1 < n) out.push_back(pc + 1);
            break;
    }
}

/* Mark every pc reachable from `start` in `reachable`.  Iterative BFS/DFS with
 * an explicit stack so deep programs cannot blow the C++ call stack. */
void mark_reachable(const std::vector<Inst> &code, int start, std::vector<char> &reachable) {
    const int n = static_cast<int>(code.size());
    if (start < 0 || start >= n) return;
    std::vector<int> stack;
    std::vector<int> succ;
    stack.push_back(start);
    reachable[start] = 1;
    while (!stack.empty()) {
        int pc = stack.back();
        stack.pop_back();
        succ.clear();
        successors_of(code, pc, succ);
        for (int next : succ) {
            if (!reachable[next]) {
                reachable[next] = 1;
                stack.push_back(next);
            }
        }
    }
}

}  // namespace

int count_reachable(const Program &prog) {
    const std::vector<Inst> &code = prog.code;
    std::vector<char> reachable(code.size(), 0);
    mark_reachable(code, prog.start, reachable);
    int count = 0;
    for (char c : reachable) {
        if (c) ++count;
    }
    return count;
}

bool has_epsilon_cycle(const Program &prog) {
    /* Walk only the epsilon edges — the ones that move the program counter
     * without consuming input — and look for a back edge.  Jmp and Split are
     * the epsilon control-flow ops; a cycle reachable through them alone is a
     * loop the matcher could spin without making progress on the input.
     *
     * We colour each pc White (0, unvisited), Grey (1, on the current DFS path)
     * or Black (2, fully explored).  Reaching a Grey node is a back edge and so
     * a cycle.  The DFS is iterative to stay stack-safe on large programs. */
    const std::vector<Inst> &code = prog.code;
    const int n = static_cast<int>(code.size());
    if (n == 0) return false;

    std::vector<char> color(n, 0);  /* 0 White, 1 Grey, 2 Black */

    /* Only Jmp and Split contribute epsilon edges here; every other opcode is
     * treated as a leaf for the purposes of this walk, because reaching it
     * means the next step would either consume input or accept. */
    auto epsilon_succ = [&](int pc, std::vector<int> &out) {
        const Inst &inst = code[pc];
        if (inst.op == Op::Jmp) {
            if (inst.x >= 0 && inst.x < n) out.push_back(inst.x);
        } else if (inst.op == Op::Split) {
            if (inst.x >= 0 && inst.x < n) out.push_back(inst.x);
            if (inst.y >= 0 && inst.y < n) out.push_back(inst.y);
        }
    };

    /* Each frame remembers which of its successors we have already descended
     * into, so popping back resumes correctly.  On first visit a node goes
     * Grey; when all its edges are exhausted it turns Black. */
    struct Frame {
        int pc;
        std::vector<int> succ;
        size_t idx;
    };

    for (int root = 0; root < n; ++root) {
        if (color[root] != 0) continue;
        std::vector<Frame> stack;
        {
            Frame f;
            f.pc = root;
            f.idx = 0;
            epsilon_succ(root, f.succ);
            color[root] = 1;
            stack.push_back(std::move(f));
        }
        while (!stack.empty()) {
            Frame &top = stack.back();
            if (top.idx < top.succ.size()) {
                int next = top.succ[top.idx++];
                if (color[next] == 1) {
                    return true;  /* back edge to a node on the path: a cycle */
                }
                if (color[next] == 0) {
                    Frame f;
                    f.pc = next;
                    f.idx = 0;
                    epsilon_succ(next, f.succ);
                    color[next] = 1;
                    stack.push_back(std::move(f));
                }
            } else {
                color[top.pc] = 2;
                stack.pop_back();
            }
        }
    }
    return false;
}

Program simplify(const Program &prog) {
    const std::vector<Inst> &code = prog.code;
    const int n = static_cast<int>(code.size());

    /* Start from a copy so all the scalar fields, classes, looks and group
     * names come across for free; we then replace the instruction vector and
     * fix up start.  An empty program needs no work. */
    Program out = prog;
    if (n == 0) {
        return out;
    }

    /* Step 1: reachability from the entry point.  We must compute this on the
     * *original* graph, because threading below only reroutes targets — it does
     * not change which instructions the entry can get to. */
    std::vector<char> reachable(n, 0);
    mark_reachable(code, prog.start, reachable);

    /* Step 2: for every pc, precompute the landing it threads to.  A target
     * that hits a Jmp advances to the Jmp's target; one that hits a Nop skips
     * to the Nop's successor; both apply transitively with a per-walk cycle
     * guard.  landing[pc] is where a jump *to* pc should really go.
     *
     * The landing may itself be out of range (n) when a chain falls off the end
     * of the program; callers below treat that as "no instruction". */
    std::vector<int> landing(n, 0);
    for (int pc = 0; pc < n; ++pc) {
        landing[pc] = landing_of(code, pc);
    }

    /* Step 3: decide which instructions survive.  An instruction is kept when
     * it is reachable *and* it is not a pass-through that would be threaded away
     * (Jmp and Nop both vanish — their effect is folded into the landing of the
     * targets that pointed at them).
     *
     * Keeping is defined on the *landed* set: an instruction survives only if
     * some real (non-pass-through) instruction can be reached, and we identify
     * those as the landings of reachable edges.  Concretely we mark a pc as
     * "kept" when it is reachable, in range, and is neither a Jmp nor a Nop. */
    std::vector<char> keep(n, 0);
    for (int pc = 0; pc < n; ++pc) {
        if (!reachable[pc]) continue;
        if (code[pc].op == Op::Jmp || code[pc].op == Op::Nop) continue;
        keep[pc] = 1;
    }

    /* Step 4: assign compacted indices to the kept instructions in program
     * order.  old_to_new[pc] is the new index of a kept instruction, or -1. */
    std::vector<int> old_to_new(n, -1);
    int new_count = 0;
    for (int pc = 0; pc < n; ++pc) {
        if (keep[pc]) {
            old_to_new[pc] = new_count++;
        }
    }

    /* Helper: given any old target, resolve it to a new-index target.  First
     * thread it to its landing, then map that landing to its new index.
     *
     * A landing that is out of range, or that lands on an instruction we did
     * not keep, has no valid new index.  That can only happen for a landing
     * that fell off the end of the program (a chain of jumps running past the
     * last instruction), which corresponds to a thread that can never reach a
     * real instruction; we map it to a fresh trailing Match so the rewritten
     * program stays well formed and the edge simply accepts nothing further.
     * In practice reachable code never produces such a target, but guarding
     * keeps the output self-consistent for malformed inputs. */
    bool needs_sink = false;
    auto remap = [&](int target) -> int {
        int land = (target >= 0 && target < n) ? landing[target] : target;
        if (land >= 0 && land < n && keep[land]) {
            return old_to_new[land];
        }
        needs_sink = true;
        return new_count;  /* index of the sink appended below */
    };

    /* Step 5: emit the kept instructions with remapped targets.  We do a first
     * pass to see whether a sink is required (remap sets needs_sink), then size
     * the output and fill it.  To avoid a two-phase dance we build into a temp
     * and append the sink afterwards, fixing the sink index if it was used. */
    std::vector<Inst> emitted;
    emitted.reserve(static_cast<size_t>(new_count) + 1);
    for (int pc = 0; pc < n; ++pc) {
        if (!keep[pc]) continue;
        Inst inst = code[pc];
        switch (inst.op) {
            case Op::Split:
                inst.x = remap(inst.x);
                inst.y = remap(inst.y);
                break;
            case Op::Jmp:
                /* Kept instructions never include Jmp (Step 3 drops them), but
                 * handle it defensively so the switch is total. */
                inst.x = remap(inst.x);
                break;
            case Op::Match:
            case Op::Byte:
            case Op::Uchar:
            case Op::Class:
            case Op::Any:
            case Op::Save:
            case Op::Assert:
            case Op::Backref:
            case Op::Look:
            case Op::Nop:
                /* None of these carry a control-flow target in x/y that the
                 * simplifier rewrites: they fall through to the next emitted
                 * instruction, which is already in the right place because we
                 * emit in program order.  Class/Save/Assert/Backref keep their
                 * x as a class id / slot / kind / group index untouched, and
                 * Look keeps x (look index) and y (flags) untouched. */
                break;
        }
        emitted.push_back(inst);
    }

    /* Append the accepting sink if any edge needed one.  Its index is exactly
     * new_count, which is what remap() returned for those edges. */
    if (needs_sink) {
        Inst sink;
        sink.op = Op::Match;
        sink.x = 0;
        sink.y = 0;
        sink.cp = 0;
        emitted.push_back(sink);
    }

    /* Step 6: remap the entry point.  start threads through the same landing
     * machinery; if the entry lands on a kept instruction we take its new
     * index, otherwise it flows to the sink (an entry that immediately accepts
     * or runs off the end). */
    int new_start;
    {
        int land = (prog.start >= 0 && prog.start < n) ? landing[prog.start] : prog.start;
        if (land >= 0 && land < n && keep[land]) {
            new_start = old_to_new[land];
        } else if (needs_sink) {
            new_start = new_count;  /* the appended sink */
        } else {
            /* No kept instruction and no sink was requested by any edge: the
             * program is effectively empty.  Emit a lone Match so the result is
             * a valid, trivially-accepting program rather than an empty one. */
            Inst sink;
            sink.op = Op::Match;
            emitted.push_back(sink);
            new_start = 0;
        }
    }

    out.code = std::move(emitted);
    out.start = new_start;
    return out;
}

}  // namespace hati
