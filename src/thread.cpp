#include "thread.h"

#include "utf8.h"

namespace hati {

static uint32_t input_at(const Program &prog, Span text, int sp, unsigned *len) {
    if (has_flag(prog.flags, F_Unicode)) {
        Codepoint r = utf8_decode(text.data, text.size, sp);
        *len = r.len;
        return r.cp;
    }
    *len = 1;
    return static_cast<unsigned char>(text.data[sp]);
}

bool ThreadVM::assertion_holds(int kind, Span text, int sp) const {
    int n = static_cast<int>(text.size);
    switch (kind) {
        case A_BeginText: return sp == 0;
        case A_EndText: return sp == n;
        case A_BeginLine: return sp == 0 || text.data[sp - 1] == '\n';
        case A_EndLine: return sp == n || text.data[sp] == '\n';
        case A_WordBoundary:
        case A_NoWordBound: {
            bool l = sp > 0 && is_word_byte(static_cast<unsigned char>(text.data[sp - 1]));
            bool r = sp < n && is_word_byte(static_cast<unsigned char>(text.data[sp]));
            bool boundary = (l != r);
            return kind == A_WordBoundary ? boundary : !boundary;
        }
        default:
            return false;
    }
}

/* Follow epsilon transitions from `pc`, adding consuming instructions to the
 * thread list.  Captures are copied down each branch so priority order is the
 * order in which threads are appended. */
void ThreadVM::add_thread(ThreadList &list, int pc, int sp, std::vector<int> caps,
                        Span text) {
    if (list.seen[pc] == list.gen) return;  /* already queued this step */
    list.seen[pc] = list.gen;

    const Inst &in = prog_.code[pc];
    switch (in.op) {
        case Op::Jmp:
            add_thread(list, in.x, sp, std::move(caps), text);
            break;
        case Op::Split: {
            std::vector<int> copy = caps;
            add_thread(list, in.x, sp, std::move(copy), text);
            add_thread(list, in.y, sp, std::move(caps), text);
            break;
        }
        case Op::Save: {
            int slot = in.x;
            std::vector<int> next = caps;
            if (slot < static_cast<int>(next.size())) next[slot] = sp;
            add_thread(list, pc + 1, sp, std::move(next), text);
            break;
        }
        case Op::Assert:
            if (assertion_holds(in.x, text, sp))
                add_thread(list, pc + 1, sp, std::move(caps), text);
            break;
        case Op::Nop:
            add_thread(list, pc + 1, sp, std::move(caps), text);
            break;
        default:
            /* A consuming instruction (or Match): park it for this step. */
            Thread t;
            t.pc = pc;
            t.caps = std::move(caps);
            list.threads.push_back(std::move(t));
            break;
    }
}

bool ThreadVM::run(Span text, int start, std::vector<int> &slots) {
    int nslots = prog_.slot_count();
    ThreadList clist, nlist;
    clist.seen.assign(prog_.size(), -1);
    nlist.seen.assign(prog_.size(), -1);

    bool matched = false;
    std::vector<int> matched_caps;

    int n = static_cast<int>(text.size);
    int sp = start;

    clist.gen = 0;
    std::vector<int> init(nslots, -1);
    add_thread(clist, prog_.start, sp, init, text);

    for (;; ) {
        if (clist.threads.empty() && matched) break;
        if (clist.threads.empty() && sp > n) break;

        unsigned adv = 1;
        uint32_t cp = 0;
        if (sp < n) cp = input_at(prog_, text, sp, &adv);

        nlist.threads.clear();
        nlist.gen++;

        bool cut = false;
        for (size_t i = 0; i < clist.threads.size() && !cut; i++) {
            Thread &t = clist.threads[i];
            const Inst &in = prog_.code[t.pc];
            switch (in.op) {
                case Op::Match:
                    matched = true;
                    matched_caps = t.caps;
                    /* Lower-priority threads cannot win; drop them. */
                    cut = true;
                    break;
                case Op::Byte:
                    if (sp < n && static_cast<unsigned char>(text.data[sp]) == in.cp)
                        add_thread(nlist, t.pc + 1, sp + adv, t.caps, text);
                    break;
                case Op::Uchar:
                    if (sp < n && cp == in.cp)
                        add_thread(nlist, t.pc + 1, sp + adv, t.caps, text);
                    break;
                case Op::Class:
                    if (sp < n && prog_.classes[in.x].contains(cp))
                        add_thread(nlist, t.pc + 1, sp + adv, t.caps, text);
                    break;
                case Op::Any:
                    if (sp < n)
                        add_thread(nlist, t.pc + 1, sp + adv, t.caps, text);
                    break;
                default:
                    break;
            }
        }

        std::swap(clist.threads, nlist.threads);
        std::swap(clist.seen, nlist.seen);
        clist.gen = nlist.gen;

        if (sp >= n) {
            /* Drain the final epsilon closure for a trailing Match. */
            for (size_t i = 0; i < clist.threads.size(); i++) {
                if (prog_.code[clist.threads[i].pc].op == Op::Match) {
                    matched = true;
                    matched_caps = clist.threads[i].caps;
                    break;
                }
            }
            break;
        }
        sp += adv;
    }

    if (matched) slots = matched_caps;
    return matched;
}

}  // namespace hati
