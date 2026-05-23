#include "nfa.h"

#include <sstream>
#include <vector>

#include "charset.h"
#include "common.h"

namespace hati {

namespace {

/* True when `pc` names a real instruction in `prog`.  Successors computed by pc
 * arithmetic (pc+1, an instruction's x/y) can in principle run off the end of a
 * malformed program; we drop those edges rather than fabricate states so the
 * graph never points at nowhere. */
bool valid_pc(const Program &prog, int pc) {
    return pc >= 0 && pc < prog.size();
}

/* Render a single code point for use inside a DOT label.  ASCII printables come
 * through as themselves; control bytes and non-ASCII code points fall back to a
 * short hex escape so the label stays 7-bit clean and unambiguous. */
std::string label_cp(uint32_t cp) {
    std::ostringstream o;
    switch (cp) {
        case '\n': return "\\\\n";
        case '\t': return "\\\\t";
        case '\r': return "\\\\r";
        case ' ':  return "' '";
        default:
            break;
    }
    if (cp >= 0x21 && cp < 0x7f) {
        o << static_cast<char>(cp);
        return o.str();
    }
    o << "\\\\x" << std::hex << cp;
    return o.str();
}

/* Escape a finished label for inclusion inside a double-quoted DOT string.  DOT
 * only needs backslashes and double quotes escaped; everything the label
 * builders produce above is already printable ASCII. */
std::string dot_escape(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

}  // namespace

Nfa::Nfa(const Program &prog) {
    const int n = prog.size();
    start_ = prog.start;

    /* One state per instruction index; ids equal program counters.  We reserve
     * up front so pushing back never reallocates a half-built graph. */
    states_.reserve(static_cast<size_t>(n));
    for (int pc = 0; pc < n; pc++) {
        NfaState st;
        st.pc = pc;
        states_.push_back(std::move(st));
    }

    /* Walk each instruction and lower it to the edges it induces.  The mapping
     * follows the Thompson program directly:
     *
     *   Split           -> two epsilon edges (to x, then to y)
     *   Jmp             -> one epsilon edge to x
     *   Save/Assert/Nop -> one epsilon edge to the fall-through pc+1
     *   Byte/Codepoint/Class/Any -> one consuming edge to pc+1
     *   Match           -> accepting, no out edges
     *   Backref/Look    -> one epsilon edge to pc+1 (annotated but simplified)
     */
    for (int pc = 0; pc < n; pc++) {
        const Inst &in = prog.code[static_cast<size_t>(pc)];
        NfaState &st = states_[static_cast<size_t>(pc)];

        switch (in.op) {
            case Op::Match:
                st.accept = true;
                break;

            case Op::Byte: {
                if (valid_pc(prog, pc + 1)) {
                    NfaEdge e(pc + 1, NfaEdge::Byte);
                    e.cp = in.cp;
                    st.edges.push_back(e);
                }
                break;
            }

            case Op::Uchar: {
                if (valid_pc(prog, pc + 1)) {
                    NfaEdge e(pc + 1, NfaEdge::Codepoint);
                    e.cp = in.cp;
                    st.edges.push_back(e);
                }
                break;
            }

            case Op::Class: {
                if (valid_pc(prog, pc + 1)) {
                    NfaEdge e(pc + 1, NfaEdge::Class);
                    e.class_id = in.x;
                    st.edges.push_back(e);
                }
                break;
            }

            case Op::Any:
                if (valid_pc(prog, pc + 1)) {
                    st.edges.push_back(NfaEdge(pc + 1, NfaEdge::Any));
                }
                break;

            case Op::Split:
                /* Preference order matters for the picture: x is tried first. */
                if (valid_pc(prog, in.x)) {
                    st.edges.push_back(NfaEdge(in.x, NfaEdge::Epsilon));
                }
                if (valid_pc(prog, in.y)) {
                    st.edges.push_back(NfaEdge(in.y, NfaEdge::Epsilon));
                }
                break;

            case Op::Jmp:
                if (valid_pc(prog, in.x)) {
                    st.edges.push_back(NfaEdge(in.x, NfaEdge::Epsilon));
                }
                break;

            case Op::Save:
            case Op::Assert:
            case Op::Nop:
            case Op::Backref:
            case Op::Look:
                /* All fall through to the next instruction with no input
                 * consumed; the distinctions live only in the DOT label. */
                if (valid_pc(prog, pc + 1)) {
                    st.edges.push_back(NfaEdge(pc + 1, NfaEdge::Epsilon));
                }
                break;
        }
    }
}

int Nfa::reachable_count() const {
    const int n = state_count();
    if (n == 0 || start_ < 0 || start_ >= n) return 0;

    /* Plain iterative DFS over epsilon and consuming edges alike; we only care
     * which states are structurally reachable, not what input reaches them. */
    std::vector<bool> seen(static_cast<size_t>(n), false);
    std::vector<int> stack;
    stack.push_back(start_);
    seen[static_cast<size_t>(start_)] = true;

    int count = 0;
    while (!stack.empty()) {
        int cur = stack.back();
        stack.pop_back();
        count++;
        for (const NfaEdge &e : states_[static_cast<size_t>(cur)].edges) {
            if (e.to < 0 || e.to >= n) continue;
            if (!seen[static_cast<size_t>(e.to)]) {
                seen[static_cast<size_t>(e.to)] = true;
                stack.push_back(e.to);
            }
        }
    }
    return count;
}

std::string Nfa::to_dot() const {
    std::ostringstream o;
    o << "digraph nfa {\n";
    o << "  rankdir=LR;\n";
    o << "  node [shape=circle];\n";

    /* A hidden entry point so the start state gets an incoming arrow. */
    if (start_ >= 0 && start_ < state_count()) {
        o << "  __start [shape=point];\n";
        o << "  __start -> " << start_ << ";\n";
    }

    /* Emit nodes.  Accepting states are drawn as double circles, the classic
     * automaton convention. */
    for (const NfaState &st : states_) {
        o << "  " << st.pc << " [";
        if (st.accept) o << "shape=doublecircle,";
        o << "label=\"" << st.pc << "\"];\n";
    }

    /* Emit edges with a label describing what each transition consumes. */
    for (const NfaState &st : states_) {
        for (const NfaEdge &e : st.edges) {
            std::string label;
            switch (e.kind) {
                case NfaEdge::Epsilon: label = "eps"; break;
                case NfaEdge::Any:     label = "."; break;
                case NfaEdge::Byte:
                case NfaEdge::Codepoint:    label = label_cp(e.cp); break;
                case NfaEdge::Class: {
                    std::ostringstream cl;
                    cl << "[class " << e.class_id << "]";
                    label = cl.str();
                    break;
                }
            }
            o << "  " << st.pc << " -> " << e.to
              << " [label=\"" << dot_escape(label) << "\"];\n";
        }
    }

    o << "}\n";
    return o.str();
}

}  // namespace hati
