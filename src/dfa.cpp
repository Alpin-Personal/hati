#include "dfa.h"

#include <algorithm>

namespace hati {

bool dfa_supported(const Program &prog) {
    if (has_flag(prog.flags, F_Unicode)) return false;
    for (const Inst &in : prog.code) {
        switch (in.op) {
            case Op::Assert:
            case Op::Backref:
            case Op::Look:
                return false;
            default:
                break;
        }
    }
    return true;
}

/* Gather the consuming/Match instructions reachable from `pc` through the
 * epsilon instructions Jmp, Split and Save.  `seen` guards against cycles. */
void Dfa::closure(int pc, std::vector<int> *out, std::vector<char> *seen) const {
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
            out->push_back(pc);
            break;
    }
}

int Dfa::intern(const std::vector<int> &pcs_in) {
    std::vector<int> pcs = pcs_in;
    std::sort(pcs.begin(), pcs.end());
    pcs.erase(std::unique(pcs.begin(), pcs.end()), pcs.end());

    auto it = intern_.find(pcs);
    if (it != intern_.end()) return it->second;

    int id = static_cast<int>(states_.size());
    states_.push_back(DState());
    DState &st = states_[id];
    st.pcs = pcs;
    st.id = id;
    for (int pc : pcs) {
        if (prog_.code[pc].op == Op::Match) st.matched = true;
    }
    intern_.emplace(pcs, id);
    return id;
}

int Dfa::transition(int id, unsigned char b) {
    /* Collect the closures of every consuming instruction in `id` that accepts
     * byte `b`, then intern the union as the destination state. */
    std::vector<int> dst;
    std::vector<char> seen(prog_.size(), 0);
    const std::vector<int> pcs = states_[id].pcs;  /* copy: states_ may move */
    for (int pc : pcs) {
        const Inst &in = prog_.code[pc];
        bool take = false;
        switch (in.op) {
            case Op::Byte:
                take = (b == in.cp);
                break;
            case Op::Class:
                take = prog_.classes[in.x].contains(b);
                break;
            case Op::Any:
                take = true;
                break;
            default:
                break;  /* Match and others do not consume */
        }
        if (take) closure(pc + 1, &dst, &seen);
    }
    if (dst.empty()) return kDead;
    return intern(dst);
}

int Dfa::run(Span text, int start) {
    states_.clear();
    intern_.clear();
    /* Reserve room for the states a typical pattern discovers so the pool does
     * not reallocate while we are walking it. */
    states_.reserve(512);

    std::vector<int> init;
    std::vector<char> seen(prog_.size(), 0);
    closure(prog_.start, &init, &seen);
    int cur = intern(init);

    int last_match = states_[cur].matched ? start : -1;
    int n = static_cast<int>(text.size);

    for (int sp = start; sp < n; sp++) {
        unsigned char b = static_cast<unsigned char>(text.data[sp]);
        DState &cs = states_[cur];
        int nxt;
        if (cs.hot_byte == b && cs.hot_target != nullptr) {
            /* This state consumed `b` last time; follow the cached link and
             * skip the transition table entirely. */
            nxt = cs.hot_target->id;
        } else {
            nxt = cs.next[b];
            if (nxt == kUnknown) {
                /* transition() can intern new states and grow states_, so the
                 * cache slot is addressed by index after it returns. */
                nxt = transition(cur, b);
                states_[cur].next[b] = nxt;
            }
            if (nxt != kDead) {
                DState &s2 = states_[cur];
                s2.hot_byte = b;
                s2.hot_target = &states_[nxt];
            }
        }
        if (nxt == kDead) break;
        cur = nxt;
        if (states_[cur].matched) last_match = sp + 1;
    }
    return last_match;
}

}  // namespace hati
