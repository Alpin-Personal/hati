#include "dfa_min.h"

#include <algorithm>
#include <map>

#include "charset.h"
#include "dfa.h"

/* Eager subset construction plus Hopcroft minimization.
 *
 * The build proceeds in two phases held in local scratch structures, and only
 * the minimized product is copied into the member fields:
 *
 *   1. Subset construction turns the NFA program into a complete DFA.  A DFA
 *      state is the epsilon-closure of a set of NFA program counters, reduced to
 *      the consuming instructions (Byte/Class/Any) plus a flag recording whether
 *      Op::Match sits in the closure.  We intern those pc-sets so identical sets
 *      share one state, and we compute *all* 256 transitions for every state so
 *      the automaton is total.  An explicit dead state absorbs failure.
 *
 *   2. Hopcroft refines a partition of the states, starting from
 *      {accepting, non-accepting}, until no block can be split by any symbol.
 *      Each surviving block becomes one minimized state.
 */

namespace hati {

namespace {

/* Cap on the number of DFA states we are willing to enumerate before giving up
 * and letting the caller fall back to a lazy engine.  Pathological patterns
 * (large bounded repetitions of wide classes) can blow up the subset
 * construction, so we bound it rather than exhaust memory. */
const int kStateCap = 200000;

/* One raw DFA state produced by subset construction: its consuming pcs, whether
 * its closure accepts, and its complete byte-transition row. */
struct RawState {
    std::vector<int> pcs;
    bool accept = false;
    std::array<int, 256> next;
    RawState() { next.fill(-1); }
};

/* The subset-construction machine.  It owns the interned states and the work of
 * expanding closures; the caller drives it and then reads back `states`. */
class Builder {
public:
    explicit Builder(const Program &prog) : prog_(prog) {}

    /* Run the construction.  Returns false if the state cap was exceeded, in
     * which case `states` is left in an unusable partial state. */
    bool build();

    const std::vector<RawState> &states() const { return states_; }
    int start() const { return start_; }
    int dead() const { return dead_; }

private:
    /* Follow epsilon edges (Jmp, Split, Save, Nop) from `pc`, collecting the
     * consuming/Match pcs into `out`.  `seen` guards against cycles. */
    void closure(int pc, std::vector<int> *out, std::vector<char> *seen) const;

    /* Intern a pc-set as a state, creating it (and marking acceptance) on first
     * sight.  Returns the state id, or -1 when the cap has been hit. */
    int intern(std::vector<int> pcs);

    const Program &prog_;
    std::vector<RawState> states_;
    std::map<std::vector<int>, int> interned_;
    int start_ = 0;
    int dead_ = 0;
};

void Builder::closure(int pc, std::vector<int> *out, std::vector<char> *seen) const {
    if (pc < 0 || pc >= prog_.size()) return;
    if ((*seen)[pc]) return;
    (*seen)[pc] = 1;
    const Inst &in = prog_.code[pc];
    switch (in.op) {
        case Op::Jmp:
            closure(in.x, out, seen);
            break;
        case Op::Split:
            closure(in.x, out, seen);
            closure(in.y, out, seen);
            break;
        case Op::Save:
        case Op::Nop:
            closure(pc + 1, out, seen);
            break;
        default:
            /* Byte / Class / Any / Match: a leaf of the closure. */
            out->push_back(pc);
            break;
    }
}

int Builder::intern(std::vector<int> pcs) {
    std::sort(pcs.begin(), pcs.end());
    pcs.erase(std::unique(pcs.begin(), pcs.end()), pcs.end());

    auto it = interned_.find(pcs);
    if (it != interned_.end()) return it->second;

    if (static_cast<int>(states_.size()) >= kStateCap) return -1;

    int id = static_cast<int>(states_.size());
    states_.push_back(RawState());
    RawState &st = states_.back();
    st.pcs = pcs;
    for (int pc : pcs) {
        if (prog_.code[pc].op == Op::Match) st.accept = true;
    }
    interned_.emplace(std::move(pcs), id);
    return id;
}

bool Builder::build() {
    states_.clear();
    interned_.clear();

    /* State 0 is the shared dead state: it accepts nothing and every byte loops
     * back to itself, so the automaton stays total without special-casing. */
    dead_ = intern(std::vector<int>{});
    states_[dead_].next.fill(dead_);

    /* The start state is the closure of the program entry point. */
    {
        std::vector<int> init;
        std::vector<char> seen(prog_.size(), 0);
        closure(prog_.start, &init, &seen);
        start_ = intern(std::move(init));
        if (start_ < 0) return false;
    }

    /* Worklist over states whose transitions are not yet filled.  `dead_` is
     * already complete, so we begin from `start_`. */
    std::vector<int> work;
    work.push_back(start_);

    while (!work.empty()) {
        int id = work.back();
        work.pop_back();

        /* Snapshot the consuming pcs; states_ may reallocate as we intern. */
        std::vector<int> pcs = states_[id].pcs;

        for (int b = 0; b < 256; b++) {
            std::vector<int> dst;
            std::vector<char> seen(prog_.size(), 0);
            for (int pc : pcs) {
                const Inst &in = prog_.code[pc];
                bool take = false;
                switch (in.op) {
                    case Op::Byte:
                        take = (static_cast<uint32_t>(b) == in.cp);
                        break;
                    case Op::Class:
                        take = prog_.classes[in.x].contains(static_cast<uint32_t>(b));
                        break;
                    case Op::Any:
                        take = true;
                        break;
                    default:
                        break;  /* Match consumes nothing. */
                }
                if (take) closure(pc + 1, &dst, &seen);
            }

            int to;
            if (dst.empty()) {
                to = dead_;
            } else {
                /* Was this pc-set already a state?  If not, interning creates it
                 * and we must schedule its transitions. */
                size_t before = states_.size();
                to = intern(std::move(dst));
                if (to < 0) return false;
                if (states_.size() != before) work.push_back(to);
            }
            /* `states_[id]` is stable across the interning above only if no
             * reallocation happened for *this* row; re-index to be safe. */
            states_[id].next[b] = to;
        }
    }
    return true;
}

}  // namespace

/* -------------------------------------------------------------------------- */
/* Hopcroft minimization                                                      */
/* -------------------------------------------------------------------------- */

MinDfa::MinDfa(const Program &prog) {
    if (!dfa_supported(prog)) {
        built_ = false;
        return;
    }

    Builder builder(prog);
    if (!builder.build()) {
        built_ = false;
        return;
    }

    const std::vector<RawState> &raw = builder.states();
    const int n = static_cast<int>(raw.size());

    /* block_of[s] = index of the block state s currently belongs to.  We seed
     * the partition with two blocks: accepting (0) and non-accepting (1).  If
     * either turns out empty we drop it below. */
    std::vector<int> block_of(n, 0);
    for (int s = 0; s < n; s++) block_of[s] = raw[s].accept ? 0 : 1;

    /* Members of each block, kept so we can split them cheaply. */
    std::vector<std::vector<int>> blocks;
    blocks.resize(2);
    for (int s = 0; s < n; s++) blocks[block_of[s]].push_back(s);
    /* Drop an empty seed block (e.g. no accepting states) and renumber. */
    {
        std::vector<std::vector<int>> kept;
        for (int b = 0; b < static_cast<int>(blocks.size()); b++) {
            if (blocks[b].empty()) continue;
            int nb = static_cast<int>(kept.size());
            for (int s : blocks[b]) block_of[s] = nb;
            kept.push_back(std::move(blocks[b]));
        }
        blocks.swap(kept);
    }

    /* Refine until a full pass makes no split.  For each block and each symbol,
     * partition the block's members by the block their b-transition lands in;
     * any group beyond the first becomes a new block. */
    bool changed = true;
    while (changed) {
        changed = false;
        for (int bi = 0; bi < static_cast<int>(blocks.size()); bi++) {
            if (blocks[bi].size() < 2) continue;

            for (int b = 0; b < 256; b++) {
                /* Map "target block id" -> "new sub-block index" for this split. */
                std::map<int, std::vector<int>> groups;
                for (int s : blocks[bi]) {
                    int tgt = block_of[raw[s].next[b]];
                    groups[tgt].push_back(s);
                }
                if (groups.size() < 2) continue;  /* symbol does not distinguish */

                /* Keep the first group in place; spin the rest into new blocks. */
                bool first = true;
                std::vector<int> keep;
                for (auto &kv : groups) {
                    if (first) {
                        keep = std::move(kv.second);
                        first = false;
                        continue;
                    }
                    int nb = static_cast<int>(blocks.size());
                    for (int s : kv.second) block_of[s] = nb;
                    blocks.push_back(std::move(kv.second));
                }
                blocks[bi].swap(keep);
                changed = true;
                break;  /* block bi changed; re-scan symbols on next outer pass */
            }
        }
    }

    /* Materialise the minimized automaton.  Each block is one state; its
     * transition row is any representative's row mapped through block_of, and it
     * accepts iff its representative accepts. */
    const int m = static_cast<int>(blocks.size());
    trans_.assign(m, std::array<int, 256>());
    accept_.assign(m, 0);
    for (int bi = 0; bi < m; bi++) {
        int rep = blocks[bi].front();
        accept_[bi] = raw[rep].accept ? 1 : 0;
        for (int b = 0; b < 256; b++) {
            trans_[bi][b] = block_of[raw[rep].next[b]];
        }
    }
    start_ = block_of[builder.start()];
    dead_ = block_of[builder.dead()];
    built_ = true;
}

int MinDfa::run(Span text, int start) const {
    if (!built_) return -1;
    if (start < 0 || start > static_cast<int>(text.size)) return -1;

    int cur = start_;
    int last_match = accept_[cur] ? start : -1;
    int n = static_cast<int>(text.size);

    for (int sp = start; sp < n; sp++) {
        unsigned char c = static_cast<unsigned char>(text.data[sp]);
        cur = trans_[cur][c];
        if (cur == dead_) break;
        if (accept_[cur]) last_match = sp + 1;
    }
    return last_match;
}

bool MinDfa::search(Span text) const {
    if (!built_) return false;
    int n = static_cast<int>(text.size);
    /* Try to match starting at every position.  A start that immediately lands
     * on an accepting state matches the empty string, which run() reports as a
     * non-negative end offset. */
    for (int start = 0; start <= n; start++) {
        if (run(text, start) >= 0) return true;
    }
    return false;
}

}  // namespace hati
