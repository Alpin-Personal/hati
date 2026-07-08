#include "backtrack.h"

#include <cstring>

#include "utf8.h"

namespace hati {

/* Choice points a match keeps live before the snapshot stack has to grow.
 * Ordinary patterns never approach this. */
static const int kChoiceSeed = 64;

/* Decode one input unit at `sp`, honouring the Unicode flag.  Returns the code
 * point and advances `len`. */
static uint32_t input_at(const Program &prog, Span text, int sp, unsigned *len) {
    if (has_flag(prog.flags, F_Unicode)) {
        Codepoint r = utf8_decode(text.data, text.size, sp);
        *len = r.len;
        return r.cp;
    }
    *len = 1;
    return static_cast<unsigned char>(text.data[sp]);
}

bool BacktrackVM::assertion_holds(int kind, Span text, int sp) const {
    int n = static_cast<int>(text.size);
    switch (kind) {
        case A_BeginText:
            return sp == 0;
        case A_EndText:
            return sp == n;
        case A_BeginLine:
            return sp == 0 || text.data[sp - 1] == '\n';
        case A_EndLine:
            return sp == n || text.data[sp] == '\n';
        case A_WordBoundary:
        case A_NoWordBound: {
            bool left = sp > 0 && is_word_byte(static_cast<unsigned char>(text.data[sp - 1]));
            bool right = sp < n && is_word_byte(static_cast<unsigned char>(text.data[sp]));
            bool boundary = (left != right);
            return kind == A_WordBoundary ? boundary : !boundary;
        }
        default:
            return false;
    }
}

bool BacktrackVM::run_look(int look_index, bool ahead, Span text, int sp) {
    const std::shared_ptr<Program> &sub = prog_.looks[look_index];
    BacktrackVM inner(*sub);
    std::vector<int> slots;
    if (ahead) {
        /* Look-ahead: does the sub-pattern match starting at sp?  Zero-width,
         * so we do not care how far it reaches. */
        return inner.run(text, sp, slots, 200000);
    }
    /* Look-behind: does the sub-pattern match some span that ends exactly at
     * sp?  Try each earlier start, over the prefix text[0, sp). */
    Span prefix(text.data, sp);
    for (int j = sp; j >= 0; j--) {
        if (inner.run(prefix, j, slots, 200000) && slots.size() >= 2 && slots[1] == sp)
            return true;
    }
    return false;
}

bool BacktrackVM::run(Span text, int start, std::vector<int> &slots, long budget) {
    const int nslots = prog_.slot_count();
    caps_.assign(nslots, -1);
    choices_.clear();
    savestack_.clear();
    /* Reserve room for the choice points a typical pattern keeps live so the
     * snapshot stack does not reallocate while a match is in flight. */
    savestack_.reserve(kChoiceSeed);

    int pc = prog_.start;
    int sp = start;
    const int n = static_cast<int>(text.size);
    long steps = 0;

    for (;;) {
        if (++steps > budget) return false;
        const Inst &in = prog_.code[pc];
        bool fail = false;

        switch (in.op) {
            case Op::Byte: {
                if (sp < n && static_cast<unsigned char>(text.data[sp]) == in.cp) {
                    sp++;
                    pc++;
                } else {
                    fail = true;
                }
                break;
            }
            case Op::Uchar: {
                if (sp < n) {
                    unsigned len;
                    uint32_t cp = input_at(prog_, text, sp, &len);
                    if (cp == in.cp) {
                        sp += len;
                        pc++;
                    } else {
                        fail = true;
                    }
                } else {
                    fail = true;
                }
                break;
            }
            case Op::Class: {
                if (sp < n) {
                    unsigned len;
                    uint32_t cp = input_at(prog_, text, sp, &len);
                    if (prog_.classes[in.x].contains(cp)) {
                        sp += len;
                        pc++;
                    } else {
                        fail = true;
                    }
                } else {
                    fail = true;
                }
                break;
            }
            case Op::Any: {
                if (sp < n) {
                    unsigned len;
                    input_at(prog_, text, sp, &len);
                    sp += len;
                    pc++;
                } else {
                    fail = true;
                }
                break;
            }
            case Op::Save: {
                caps_[in.x] = sp;
                pc++;
                break;
            }
            case Op::Split: {
                /* Prefer x, defer y.  Snapshot the captures as they stand at
                 * the split so the deferred branch can be resumed against them,
                 * and record that snapshot's index for the choice. */
                size_t fi = savestack_.size();
                savestack_.push_back(CapFrame{caps_});
                choices_.push_back(Choice{in.y, sp, fi});
                pc = in.x;
                break;
            }
            case Op::Jmp:
                pc = in.x;
                break;
            case Op::Assert:
                if (assertion_holds(in.x, text, sp))
                    pc++;
                else
                    fail = true;
                break;
            case Op::Backref: {
                if (2 * in.x + 1 >= nslots) {
                    /* A back-reference to a group the pattern never defines has
                     * no captured span and cannot match. */
                    fail = true;
                    break;
                }
                int b = caps_[2 * in.x];
                int e = caps_[2 * in.x + 1];
                if (b < 0 || e < 0) {
                    /* An unset group back-reference matches the empty string. */
                    pc++;
                    break;
                }
                int len = e - b;
                if (len >= 0 && sp + len <= n && std::memcmp(text.data + sp, text.data + b, len) == 0) {
                    sp += len;
                    pc++;
                } else {
                    fail = true;
                }
                break;
            }
            case Op::Look: {
                bool ok = run_look(in.x, (in.y & L_Ahead) != 0, text, sp);
                if (in.y & L_Negate) ok = !ok;
                if (ok)
                    pc++;
                else
                    fail = true;
                break;
            }
            case Op::Match:
                slots = caps_;
                return true;
            case Op::Nop:
                pc++;
                break;
        }

        if (fail) {
            if (choices_.empty()) return false;
            Choice c = choices_.back();
            choices_.pop_back();
            /* Roll the captures back to the snapshot taken at this choice. */
            caps_ = savestack_[c.frame].slots;
            savestack_.pop_back();
            pc = c.pc;
            sp = c.sp;
        }
    }
}

}  // namespace hati
