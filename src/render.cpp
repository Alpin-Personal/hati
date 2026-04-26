#include "render.h"

#include <sstream>

#include "ast.h"
#include "parser.h"

namespace hati {

namespace {

const char *kind_name(NodeKind k) {
    switch (k) {
        case NodeKind::Empty: return "Empty";
        case NodeKind::Literal: return "Literal";
        case NodeKind::Class: return "Class";
        case NodeKind::AnyChar: return "AnyChar";
        case NodeKind::BeginText: return "BeginText";
        case NodeKind::EndText: return "EndText";
        case NodeKind::BeginLine: return "BeginLine";
        case NodeKind::EndLine: return "EndLine";
        case NodeKind::WordBoundary: return "WordBoundary";
        case NodeKind::NoWordBound: return "NoWordBound";
        case NodeKind::Concat: return "Concat";
        case NodeKind::Alternate: return "Alternate";
        case NodeKind::Star: return "Star";
        case NodeKind::Plus: return "Plus";
        case NodeKind::Quest: return "Quest";
        case NodeKind::Repeat: return "Repeat";
        case NodeKind::Capture: return "Capture";
        case NodeKind::Group: return "Group";
        case NodeKind::Backref: return "Backref";
        case NodeKind::Look: return "Look";
    }
    return "?";
}

/* Render a code point as it would appear in a pattern, escaping the regex
 * metacharacters and rendering control bytes with a short escape. */
std::string render_cp(uint32_t cp) {
    std::string out;
    switch (cp) {
        case '\n': return "\\n";
        case '\t': return "\\t";
        case '\r': return "\\r";
        case '\f': return "\\f";
        case '\v': return "\\v";
        default:
            break;
    }
    static const std::string meta = ".^$|?*+()[]{}\\";
    if (cp < 0x80) {
        char c = static_cast<char>(cp);
        if (meta.find(c) != std::string::npos) out.push_back('\\');
        if (cp < 0x20) {
            std::ostringstream o;
            o << "\\x" << std::hex << cp;
            return o.str();
        }
        out.push_back(c);
        return out;
    }
    /* Non-ASCII: emit a \x{...} escape so the rendering stays 7-bit clean. */
    std::ostringstream o;
    o << "\\x{" << std::hex << cp << "}";
    return o.str();
}

std::string render_class(const CharSet &cs) {
    std::ostringstream o;
    o << "[";
    for (const Range &r : cs.ranges()) {
        if (r.lo == r.hi) {
            o << render_cp(r.lo);
        } else {
            o << render_cp(r.lo) << "-" << render_cp(r.hi);
        }
    }
    o << "]";
    return o.str();
}

class Renderer {
public:
    explicit Renderer(const Ast &ast) : ast_(ast) {}

    void dump(int id, int depth, std::ostream &out) {
        const Node &n = ast_.at(id);
        for (int i = 0; i < depth; i++) out << "  ";
        out << kind_name(n.kind);
        switch (n.kind) {
            case NodeKind::Literal:
                out << " '" << render_cp(n.cp) << "'";
                break;
            case NodeKind::Class:
                out << " " << render_class(ast_.class_at(n.class_id));
                break;
            case NodeKind::Capture:
                out << " #" << n.cap_index;
                if (!n.name.empty()) out << " <" << n.name << ">";
                break;
            case NodeKind::Backref:
                out << " \\" << n.cap_index;
                break;
            case NodeKind::Repeat:
                out << " {" << n.min << "," << (n.max < 0 ? std::string("inf") : std::to_string(n.max)) << "}";
                break;
            case NodeKind::Star:
            case NodeKind::Plus:
            case NodeKind::Quest:
                out << (n.greedy ? " greedy" : " lazy");
                break;
            case NodeKind::Look:
                out << (n.ahead ? " ahead" : " behind") << (n.negate ? " neg" : " pos");
                break;
            default:
                break;
        }
        out << "\n";
        for (int kid : n.kids) dump(kid, depth + 1, out);
        if (n.sub >= 0) dump(n.sub, depth + 1, out);
    }

    void render(int id, std::ostream &out) {
        const Node &n = ast_.at(id);
        switch (n.kind) {
            case NodeKind::Empty:
                break;
            case NodeKind::Literal:
                out << render_cp(n.cp);
                break;
            case NodeKind::Class:
                out << render_class(ast_.class_at(n.class_id));
                break;
            case NodeKind::AnyChar:
                out << ".";
                break;
            case NodeKind::BeginText:
            case NodeKind::BeginLine:
                out << "^";
                break;
            case NodeKind::EndText:
            case NodeKind::EndLine:
                out << "$";
                break;
            case NodeKind::WordBoundary:
                out << "\\b";
                break;
            case NodeKind::NoWordBound:
                out << "\\B";
                break;
            case NodeKind::Concat:
                for (int kid : n.kids) render(kid, out);
                break;
            case NodeKind::Alternate:
                for (size_t i = 0; i < n.kids.size(); i++) {
                    if (i) out << "|";
                    render(n.kids[i], out);
                }
                break;
            case NodeKind::Star:
                render_quant(n, out, "*");
                break;
            case NodeKind::Plus:
                render_quant(n, out, "+");
                break;
            case NodeKind::Quest:
                render_quant(n, out, "?");
                break;
            case NodeKind::Repeat: {
                std::ostringstream q;
                q << "{" << n.min;
                if (n.max != n.min) {
                    q << ",";
                    if (n.max >= 0) q << n.max;
                }
                q << "}";
                render_quant(n, out, q.str());
                break;
            }
            case NodeKind::Capture:
                out << "(";
                if (!n.name.empty()) out << "?<" << n.name << ">";
                render(n.sub, out);
                out << ")";
                break;
            case NodeKind::Group:
                out << "(?:";
                render(n.sub, out);
                out << ")";
                break;
            case NodeKind::Backref:
                out << "\\" << n.cap_index;
                break;
            case NodeKind::Look:
                out << "(?" << (n.ahead ? "" : "<") << (n.negate ? "!" : "=");
                render(n.sub, out);
                out << ")";
                break;
        }
    }

private:
    void render_quant(const Node &n, std::ostream &out, const std::string &op) {
        /* Wrap the operand in a non-capturing group when it is not a single
         * atom, so the quantifier binds correctly. */
        const Node &sub = ast_.at(n.sub);
        bool wrap = sub.kind == NodeKind::Concat || sub.kind == NodeKind::Alternate;
        if (wrap) out << "(?:";
        render(n.sub, out);
        if (wrap) out << ")";
        out << op;
        if (!n.greedy) out << "?";
    }

    const Ast &ast_;
};

}  // namespace

std::string render_ast(const std::string &pattern, unsigned flags) {
    Ast ast;
    Parser parser(pattern, flags);
    parser.parse(ast);
    Renderer r(ast);
    std::ostringstream out;
    if (ast.root >= 0) r.dump(ast.root, 0, out);
    return out.str();
}

std::string canonical(const std::string &pattern, unsigned flags) {
    Ast ast;
    Parser parser(pattern, flags);
    parser.parse(ast);
    Renderer r(ast);
    std::ostringstream out;
    if (ast.root >= 0) r.render(ast.root, out);
    return out.str();
}

}  // namespace hati
