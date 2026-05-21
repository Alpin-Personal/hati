#include "analyze.h"

#include <algorithm>
#include <sstream>
#include <vector>

#include "charset.h"
#include "common.h"

/* The interesting part of this file is the width computation.  Everything else
 * is a straight pass over the instruction stream counting features.
 *
 * We model the program as a directed graph whose nodes are program counters
 * and whose edges are the successors of each instruction:
 *
 *   Byte/Codepoint/Class/Any   consume one unit and fall through to pc+1
 *   Split                 branches to both x and y (consumes nothing itself)
 *   Jmp                   an unconditional edge to x
 *   Save/Assert/Nop/Look  consume nothing and fall through to pc+1
 *   Backref               consumes nothing for the minimum, but its width is
 *                         data-dependent so the maximum is treated as unbounded
 *   Match                 a sink; the walk terminates here
 *
 * The minimum width is the shortest such path from prog.start to any Match; the
 * maximum is the longest.  If any cycle is reachable on a path that can still
 * reach Match the maximum is unbounded, since the loop can be taken any number
 * of times.
 *
 * A plain longest-path search is only well defined on an acyclic graph, so the
 * DFS below carries an "on stack" marker: encountering a pc that is currently
 * on the recursion stack is a back edge, and that signals an exploitable loop. */

namespace hati {
namespace {

/* Sentinel used inside the width search: a subtree that never reaches Match
 * contributes no path, so its cost is "infinity" and it is ignored by the
 * min/max combinators below. */
const long kNoPath = -2;   /* this branch cannot reach a Match          */
const long kUnbounded = -1; /* a Match is reachable but the width is not  */
                            /* bounded (a loop lies on the way)           */

/* The byte cost of executing a single instruction, ignoring its successors.
 * Split/Jmp/Save/Assert/Nop/Look are all zero-width; only the character
 * consumers cost one unit.  Backref is handled specially by the caller. */
int consume_cost(Op op) {
    switch (op) {
        case Op::Byte:
        case Op::Uchar:
        case Op::Class:
        case Op::Any:
            return 1;
        default:
            return 0;
    }
}

/* Combine two candidate widths for a fork.  A missing path (kNoPath) drops out;
 * once either side is unbounded the maximum is unbounded too. */
long min_combine(long a, long b) {
    if (a == kNoPath) return b;
    if (b == kNoPath) return a;
    /* kUnbounded never helps a minimum: a bounded alternative is always the
     * shorter of the two, and if both are unbounded the minimum is still the
     * length of the shortest lap, which we approximate as unbounded's partner.
     * In practice a Split's minimum is the smaller finite branch. */
    if (a == kUnbounded) return b;
    if (b == kUnbounded) return a;
    return std::min(a, b);
}

long max_combine(long a, long b) {
    if (a == kNoPath) return b;
    if (b == kNoPath) return a;
    if (a == kUnbounded || b == kUnbounded) return kUnbounded;
    return std::max(a, b);
}

/* Add the cost of the current instruction onto a successor's width, preserving
 * the sentinels. */
long add_cost(int cost, long rest) {
    if (rest == kNoPath) return kNoPath;
    if (rest == kUnbounded) return kUnbounded;
    return static_cast<long>(cost) + rest;
}

/* State shared by the recursive width walk.  `color` marks each pc as one of
 * White (unvisited), Grey (on the recursion stack) or Black (fully resolved);
 * `memo_*` caches the resolved widths so each pc is expanded once. */
struct WidthWalk {
    enum Color : uint8_t { White, Grey, Black };

    const Program &prog;
    std::vector<Color> color;
    std::vector<long> memo_min;
    std::vector<long> memo_max;
    /* Depth guard: pathological programs are rejected long before they reach
     * here, but the recursion is bounded anyway so a hostile input cannot blow
     * the stack. */
    int depth = 0;
    int depth_limit = 0;

    explicit WidthWalk(const Program &p)
        : prog(p),
          color(p.code.size(), White),
          memo_min(p.code.size(), kNoPath),
          memo_max(p.code.size(), kNoPath) {
        /* Any simple path visits each instruction at most once, so twice the
         * program size is a comfortable ceiling that still fails safe. */
        depth_limit = 2 * static_cast<int>(p.code.size()) + 16;
    }

    bool in_range(int pc) const {
        return pc >= 0 && pc < static_cast<int>(prog.code.size());
    }

    /* Resolve both widths for the sub-graph rooted at `pc`.  `*out_min` and
     * `*out_max` receive the shortest and longest byte counts from `pc` to a
     * reachable Match, using the sentinels above. */
    void resolve(int pc, long *out_min, long *out_max) {
        if (!in_range(pc)) {
            /* Walking off the end of the program is a dead branch, not a
             * match; treat it as unreachable. */
            *out_min = kNoPath;
            *out_max = kNoPath;
            return;
        }

        if (color[pc] == Black) {
            *out_min = memo_min[pc];
            *out_max = memo_max[pc];
            return;
        }
        if (color[pc] == Grey) {
            /* Back edge: we have re-entered a pc still on the stack, so a loop
             * exists here.  It contributes no *new* minimum (the caller's other
             * branches cover the finite case) but it does make the maximum
             * unbounded.  Returning kNoPath for the minimum keeps the loop from
             * being counted as a zero-length match by mistake. */
            *out_min = kNoPath;
            *out_max = kUnbounded;
            return;
        }
        if (depth >= depth_limit) {
            /* Give up conservatively rather than recurse without bound. */
            *out_min = kNoPath;
            *out_max = kUnbounded;
            return;
        }

        color[pc] = Grey;
        depth++;

        const Inst &in = prog.code[pc];
        long rmin = kNoPath;
        long rmax = kNoPath;

        switch (in.op) {
            case Op::Match:
                /* The accepting sink: a zero-length path ends here. */
                rmin = 0;
                rmax = 0;
                break;

            case Op::Split: {
                /* Fork: take the better of the two branches for each bound. */
                long amin, amax, bmin, bmax;
                resolve(in.x, &amin, &amax);
                resolve(in.y, &bmin, &bmax);
                rmin = min_combine(amin, bmin);
                rmax = max_combine(amax, bmax);
                break;
            }

            case Op::Jmp: {
                long jmin, jmax;
                resolve(in.x, &jmin, &jmax);
                rmin = jmin;
                rmax = jmax;
                break;
            }

            case Op::Backref: {
                /* A back-reference copies whatever the referenced group
                 * captured, which may be empty and may be arbitrarily long.
                 * The minimum contribution is zero; the maximum is unknown, so
                 * we treat it as unbounded and fall through to the successor. */
                long nmin, nmax;
                resolve(pc + 1, &nmin, &nmax);
                rmin = add_cost(0, nmin);
                rmax = (nmax == kNoPath) ? kNoPath : kUnbounded;
                break;
            }

            default: {
                /* Byte/Codepoint/Class/Any consume a unit; Save/Assert/Nop/Look
                 * consume nothing.  Either way control falls through to pc+1. */
                int cost = consume_cost(in.op);
                long nmin, nmax;
                resolve(pc + 1, &nmin, &nmax);
                rmin = add_cost(cost, nmin);
                rmax = add_cost(cost, nmax);
                break;
            }
        }

        depth--;
        color[pc] = Black;
        memo_min[pc] = rmin;
        memo_max[pc] = rmax;
        *out_min = rmin;
        *out_max = rmax;
    }
};

/* Count feature usage in a single linear pass.  Widths are computed separately
 * because they need the graph walk above. */
void count_features(const Program &prog, ProgramStats *st) {
    /* Track which class ids and look ids are actually referenced rather than
     * trusting the side-table sizes, which the optimizer may leave padded. */
    std::vector<char> class_seen(prog.classes.size(), 0);
    std::vector<char> look_seen(prog.looks.size(), 0);

    for (const Inst &in : prog.code) {
        switch (in.op) {
            case Op::Class:
                if (in.x >= 0 && in.x < static_cast<int>(prog.classes.size()))
                    class_seen[in.x] = 1;
                break;
            case Op::Backref:
                st->has_backref = true;
                break;
            case Op::Look:
                st->has_look = true;
                if (in.x >= 0 && in.x < static_cast<int>(prog.looks.size()))
                    look_seen[in.x] = 1;
                break;
            default:
                break;
        }
    }

    for (char c : class_seen) st->class_count += c ? 1 : 0;
    for (char c : look_seen) st->look_count += c ? 1 : 0;
}

}  // namespace

ProgramStats analyze(const Program &prog) {
    ProgramStats st;
    st.inst_count = prog.size();
    st.capture_count = prog.num_captures;
    st.anchored_start = prog.anchored_begin;

    count_features(prog, &st);
    st.has_look = st.has_look || !prog.looks.empty();

    /* An empty program (or one whose entry is out of range) matches nothing
     * meaningful; report a degenerate zero-width, unbounded result rather than
     * walking off the end. */
    if (prog.code.empty()) {
        st.min_width = 0;
        st.max_width = 0;
        st.matches_empty = true;
        return st;
    }

    WidthWalk walk(prog);
    long wmin = kNoPath;
    long wmax = kNoPath;
    walk.resolve(prog.start, &wmin, &wmax);

    /* If no Match is reachable at all the pattern can never accept.  Present
     * that as a zero-width, zero-max result so downstream formatting stays
     * simple; callers that care can notice inst_count without a Match. */
    if (wmin == kNoPath) {
        st.min_width = 0;
    } else if (wmin == kUnbounded) {
        /* A minimum should never come back unbounded — the shortest path
         * through a loop is to skip it — but guard against it defensively. */
        st.min_width = 0;
    } else {
        st.min_width = static_cast<int>(wmin);
    }

    if (wmax == kNoPath) {
        st.max_width = 0;
    } else if (wmax == kUnbounded) {
        st.max_width = -1;
    } else {
        st.max_width = wmax;
    }

    st.matches_empty = (st.min_width == 0);
    return st;
}

std::string explain(const Program &prog) {
    ProgramStats st = analyze(prog);
    std::vector<std::string> parts;

    if (st.anchored_start) parts.push_back("anchored at start");

    {
        std::ostringstream w;
        if (st.max_width < 0) {
            /* Unbounded upper end. */
            if (st.min_width == 0)
                w << "matches any length";
            else
                w << "matches " << st.min_width << "+ bytes";
        } else if (st.min_width == st.max_width) {
            if (st.max_width == 1)
                w << "matches exactly 1 byte";
            else
                w << "matches exactly " << st.max_width << " bytes";
        } else {
            w << "matches " << st.min_width << ".." << st.max_width << " bytes";
        }
        parts.push_back(w.str());
    }

    if (st.matches_empty) parts.push_back("can match the empty string");

    if (st.capture_count > 0) {
        std::ostringstream c;
        c << st.capture_count << " capture group"
          << (st.capture_count == 1 ? "" : "s");
        parts.push_back(c.str());
    }

    if (st.class_count > 0) {
        std::ostringstream c;
        c << st.class_count << " character class"
          << (st.class_count == 1 ? "" : "es");
        parts.push_back(c.str());
    }

    if (st.has_backref) parts.push_back("uses back-references");
    if (st.has_look) parts.push_back("uses look-around");

    std::string out;
    for (size_t i = 0; i < parts.size(); i++) {
        if (i) out += "; ";
        out += parts[i];
    }
    out += ".";
    return out;
}

}  // namespace hati
