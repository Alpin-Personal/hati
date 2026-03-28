#include "program.h"

#include <sstream>

namespace hati {

static const char *op_name(Op op) {
    switch (op) {
        case Op::Match: return "match";
        case Op::Byte: return "byte";
        case Op::Uchar: return "uchar";
        case Op::Class: return "class";
        case Op::Any: return "any";
        case Op::Split: return "split";
        case Op::Jmp: return "jmp";
        case Op::Save: return "save";
        case Op::Assert: return "assert";
        case Op::Backref: return "backref";
        case Op::Look: return "look";
        case Op::Nop: return "nop";
    }
    return "?";
}

static const char *assert_name(int k) {
    switch (k) {
        case A_BeginText: return "\\A";
        case A_EndText: return "\\z";
        case A_BeginLine: return "^";
        case A_EndLine: return "$";
        case A_WordBoundary: return "\\b";
        case A_NoWordBound: return "\\B";
    }
    return "?";
}

std::string Program::disassemble() const {
    std::ostringstream out;
    for (size_t i = 0; i < code.size(); i++) {
        const Inst &in = code[i];
        out << (static_cast<int>(i) == start ? "> " : "  ");
        out.width(4);
        out << i << "  " << op_name(in.op);
        switch (in.op) {
            case Op::Byte:
                out << " '" << static_cast<char>(in.cp) << "' (0x" << std::hex
                    << in.cp << std::dec << ")";
                break;
            case Op::Uchar:
                out << " U+" << std::hex << in.cp << std::dec;
                break;
            case Op::Class:
                out << " #" << in.x << " (" << classes[in.x].range_count()
                    << " ranges)";
                break;
            case Op::Split:
                out << " -> " << in.x << ", " << in.y;
                break;
            case Op::Jmp:
                out << " -> " << in.x;
                break;
            case Op::Save:
                out << " slot " << in.x;
                break;
            case Op::Assert:
                out << " " << assert_name(in.x);
                break;
            case Op::Backref:
                out << " \\" << in.x;
                break;
            case Op::Look:
                out << " #" << in.x << ((in.y & L_Negate) ? " neg" : " pos")
                    << ((in.y & L_Ahead) ? " ahead" : " behind");
                break;
            default:
                break;
        }
        out << "\n";
    }
    return out.str();
}

}  // namespace hati
