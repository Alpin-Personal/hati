#include "prefilter.h"

#include <cstdint>
#include <queue>

namespace hati {

/* ------------------------------------------------------------------------- *
 * Literal extraction
 *
 * The instruction stream produced by the compiler is mostly linear: a literal
 * "abc" lowers to three consecutive Op::Byte instructions, optionally with a
 * Save instruction wedged in between when a capture boundary lands there.  The
 * job here is to walk that stream and pull out the bytes a match is forced to
 * contain, being careful to stop the moment control flow makes a byte optional.
 * ------------------------------------------------------------------------- */

namespace {

/* Follow a run of unconditional jumps and skip past any Save markers, so the
 * caller sees the next instruction that carries semantic weight.  Save is
 * transparent for our purposes: it records a position but never consumes or
 * constrains input.  A bounded guard keeps a malformed jmp loop from spinning
 * forever. */
int skip_transparent(const Program &prog, int pc) {
    int guard = 0;
    while (pc >= 0 && pc < prog.size()) {
        const Inst &in = prog.code[pc];
        if (in.op == Op::Jmp) {
            pc = in.x;
        } else if (in.op == Op::Save || in.op == Op::Nop) {
            pc = pc + 1;
        } else {
            break;
        }
        if (++guard > prog.size()) return -1;  // cycle: give up on this path
    }
    return pc;
}

/* Collect the maximal run of Op::Byte instructions starting at `pc`.
 *
 * The run ends as soon as we hit anything that is not a plain byte consumer:
 * a Split makes the following text optional or alternative, a Class/Codepoint/Any
 * consumes something we cannot pin to an exact byte, and Match/Assert/etc.
 * simply are not literals.  `end_pc` is set to the first instruction past the
 * run so a caller can decide whether the run reconverges cleanly. */
std::string collect_byte_run(const Program &prog, int pc, int *end_pc) {
    std::string run;
    int guard = 0;
    while (pc >= 0 && pc < prog.size()) {
        const Inst &in = prog.code[pc];
        if (in.op == Op::Byte) {
            run.push_back(static_cast<char>(in.cp & 0xFF));
            pc = skip_transparent(prog, pc + 1);
        } else {
            break;
        }
        if (++guard > prog.size()) {  // defensive; runs are never this long
            pc = -1;
            break;
        }
    }
    if (end_pc) *end_pc = pc;
    return run;
}

/* Recognise an opening alternation of pure literal branches.
 *
 * The compiler lowers `foo|bar|baz` to a cascade of Split instructions: each
 * Split prefers one branch (a literal run) and falls through to the next Split,
 * with every branch jumping to a shared join point afterwards.  If every branch
 * is a non-empty byte run that lands on the same join, then one of those
 * literals must appear in any match, and the set is exhaustive.
 *
 * We are deliberately strict.  The instant a branch is empty, contains
 * non-literal instructions, or fails to reconverge on the common join, we
 * abandon the whole attempt and let the caller report a non-exhaustive result
 * rather than risk an unsound reject. */
bool collect_alternation(const Program &prog, int pc,
                         std::vector<std::string> *out) {
    std::vector<std::string> branches;
    int join = -1;          // the shared reconvergence point, discovered lazily
    int guard = 0;

    while (pc >= 0 && pc < prog.size()) {
        const Inst &in = prog.code[pc];
        if (in.op != Op::Split) break;

        /* `x` is the preferred branch, `y` the fallthrough alternative.  Each
         * literal branch is a byte run that then jumps to the join. */
        int branch_end = -1;
        std::string lit = collect_byte_run(prog, in.x, &branch_end);
        if (lit.empty()) return false;  // an empty branch matches anything

        int landing = skip_transparent(prog, branch_end);
        if (landing < 0) return false;
        if (join == -1) {
            join = landing;
        } else if (landing != join) {
            return false;  // branches disagree on where they reconverge
        }
        branches.push_back(lit);

        /* Walk into the fallthrough.  When it is another Split we keep peeling
         * branches; otherwise it is the final alternative of the chain. */
        int next = skip_transparent(prog, in.y);
        if (next < 0) return false;
        if (next < prog.size() && prog.code[next].op == Op::Split) {
            pc = next;
        } else {
            int tail_end = -1;
            std::string tail = collect_byte_run(prog, next, &tail_end);
            if (tail.empty()) return false;
            int landing = skip_transparent(prog, tail_end);
            if (landing < 0) return false;
            if (join != -1 && landing != join) return false;
            branches.push_back(tail);
            break;  // the chain is closed
        }
        if (++guard > prog.size()) return false;
    }

    if (branches.size() < 2) return false;  // not really an alternation
    *out = std::move(branches);
    return true;
}

}  // namespace

LiteralSet extract_literals(const Program &prog) {
    LiteralSet result;
    if (prog.size() == 0) return result;  // exhaustive stays false

    int pc = skip_transparent(prog, prog.start);
    if (pc < 0 || pc >= prog.size()) return result;

    /* Case 1: the program opens with an alternation of literal branches.  If
     * the whole prologue is such a chain, each branch is a required literal and
     * the set fully covers every match. */
    const Inst &first = prog.code[pc];
    if (first.op == Op::Split) {
        std::vector<std::string> branches;
        if (collect_alternation(prog, pc, &branches)) {
            result.literals = std::move(branches);
            result.exhaustive = true;
            return result;
        }
        /* An alternation we could not fully prove tells us nothing safe about a
         * required literal, so we report "unknown" rather than guess. */
        return result;
    }

    /* Case 2: a single required run of bytes at the front.  Even when the run
     * does not reach the end of the pattern (a trailing `.*`, say), the bytes
     * we gathered are still forced to appear, so we can filter on them.  The
     * one thing we must not do is call a *partial* run exhaustive when the run
     * length is zero — with no bytes there is nothing to reject on. */
    int run_end = -1;
    std::string run = collect_byte_run(prog, pc, &run_end);
    if (!run.empty()) {
        result.literals.push_back(std::move(run));
        result.exhaustive = true;
        return result;
    }

    return result;  // no literal foothold — cannot filter
}

/* ------------------------------------------------------------------------- *
 * Aho-Corasick
 * ------------------------------------------------------------------------- */

AhoCorasick::AhoCorasick() {
    new_node(0);  // node 0 is the root
}

int AhoCorasick::new_node(int depth) {
    Node n;
    for (int i = 0; i < 256; ++i) n.next[i] = -1;
    n.fail = 0;
    n.terminal = false;
    n.depth = depth;
    nodes_.push_back(n);
    return static_cast<int>(nodes_.size()) - 1;
}

void AhoCorasick::add(const std::string &s) {
    if (s.empty()) return;  // an empty needle would match everywhere
    built_ = false;         // structure changed; force a rebuild before queries

    int cur = 0;
    for (unsigned char uc : s) {
        int c = static_cast<int>(uc);
        if (nodes_[cur].next[c] == -1) {
            int created = new_node(nodes_[cur].depth + 1);
            /* new_node may reallocate `nodes_`, so re-index rather than hold a
             * reference across the push_back above. */
            nodes_[cur].next[c] = created;
        }
        cur = nodes_[cur].next[c];
    }
    nodes_[cur].terminal = true;
    ++num_strings_;
}

void AhoCorasick::build() {
    /* Standard BFS over the trie.  We convert the sparse goto function into a
     * total transition table in place: every -1 edge is redirected to where the
     * failure link would have sent us, which lets `contains` run as a plain
     * table walk with no failure chasing.  Output/terminal information is
     * folded along the failure links in the same pass. */
    std::queue<int> work;

    /* Depth-1 nodes fail to the root, and any missing root edge loops back to
     * the root (so an unmatched byte simply restarts the scan). */
    for (int c = 0; c < 256; ++c) {
        int child = nodes_[0].next[c];
        if (child == -1) {
            nodes_[0].next[c] = 0;
        } else {
            nodes_[child].fail = 0;
            work.push(child);
        }
    }

    while (!work.empty()) {
        int u = work.front();
        work.pop();

        /* Inherit terminality from the failure target: if the suffix reachable
         * via `fail` ends a needle, so does this position. */
        int f = nodes_[u].fail;
        if (nodes_[f].terminal) nodes_[u].terminal = true;

        for (int c = 0; c < 256; ++c) {
            int v = nodes_[u].next[c];
            if (v == -1) {
                /* No real edge: fall through to the failure node's edge, which
                 * has already been made total earlier in the BFS. */
                nodes_[u].next[c] = nodes_[f].next[c];
            } else {
                nodes_[v].fail = nodes_[f].next[c];
                work.push(v);
            }
        }
    }

    built_ = true;
}

int AhoCorasick::first_match_end(Span text) const {
    /* With nothing registered we have no filtering power; report a match at
     * offset 0 so the caller treats every subject as a possible hit. */
    if (num_strings_ == 0) return 0;

    int state = 0;
    for (size_t i = 0; i < text.size; ++i) {
        unsigned char uc = static_cast<unsigned char>(text.data[i]);
        state = nodes_[state].next[static_cast<int>(uc)];
        if (nodes_[state].terminal) {
            return static_cast<int>(i) + 1;  // one past the matching byte
        }
    }
    return -1;
}

bool AhoCorasick::contains(Span text) const {
    if (num_strings_ == 0) return true;  // cannot filter — assume present
    return first_match_end(text) >= 0;
}

/* ------------------------------------------------------------------------- *
 * Prefilter
 * ------------------------------------------------------------------------- */

Prefilter::Prefilter(const Program &prog) {
    LiteralSet ls = extract_literals(prog);
    if (!ls.exhaustive || ls.literals.empty()) {
        active_ = false;
        return;
    }

    for (const std::string &lit : ls.literals) {
        ac_.add(lit);
    }
    /* add() drops empty strings, so it is possible for an "exhaustive" set to
     * leave the automaton without a single usable needle.  Guard against that:
     * an empty automaton filters nothing, and pretending otherwise would reject
     * everything. */
    if (ac_.size() == 0) {
        active_ = false;
        return;
    }

    ac_.build();
    active_ = true;
}

bool Prefilter::may_match(Span text) const {
    if (!active_) return true;      // inactive filter never rejects
    return ac_.contains(text);
}

}  // namespace hati
