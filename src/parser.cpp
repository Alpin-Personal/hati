#include "parser.h"

#include <cctype>

#include "error.h"
#include "utf8.h"

namespace hati {

Parser::Parser(const std::string &pattern, unsigned flags)
    : src_(pattern), flags_(flags) {}

/* Most patterns lower to well under this many AST nodes; priming the pool with
 * this budget keeps the common case free of reallocations while parsing. */
static const int kInitialNodes = 256;

void Parser::parse(Ast &out) {
    ast_ = &out;
    pos_ = 0;
    depth_ = 0;
    next_capture_ = 1;
    named_.clear();
    out.reserve(kInitialNodes);
    int root = parse_alternation();
    if (!eof()) {
        /* The only byte that stops parse_alternation short is an unbalanced
         * ')'; anything else would have been consumed as a literal. */
        fail("unbalanced parenthesis");
    }
    out.root = root;
    out.num_captures = next_capture_ - 1;
}

/* ------------------------------------------------------------------------- */
/* Cursor.                                                                   */

int Parser::peek() const {
    if (pos_ >= src_.size()) return -1;
    return static_cast<unsigned char>(src_[pos_]);
}

int Parser::peek2() const {
    if (pos_ + 1 >= src_.size()) return -1;
    return static_cast<unsigned char>(src_[pos_ + 1]);
}

int Parser::advance() {
    int c = peek();
    if (c >= 0) pos_++;
    return c;
}

bool Parser::eat(char c) {
    if (peek() == static_cast<unsigned char>(c)) {
        pos_++;
        return true;
    }
    return false;
}

void Parser::expect(char c, const char *what) {
    if (!eat(c)) fail(std::string("expected '") + c + "' " + what);
}

void Parser::skip_extended() {
    if (!has_flag(flags_, F_Extended)) return;
    for (;;) {
        int c = peek();
        if (c < 0) return;
        if (is_space_byte(static_cast<unsigned char>(c))) {
            pos_++;
            continue;
        }
        if (c == '#') {
            while (peek() >= 0 && peek() != '\n') pos_++;
            continue;
        }
        return;
    }
}

void Parser::fail(const std::string &msg) { fail_at(msg, pos_); }

void Parser::fail_at(const std::string &msg, size_t at) {
    throw CompileError(msg, at);
}

/* ------------------------------------------------------------------------- */
/* Productions.                                                              */

int Parser::parse_alternation() {
    if (++depth_ > kMaxParseDepth) fail("pattern nested too deeply");
    int first = parse_sequence();
    if (peek() != '|') {
        depth_--;
        return first;
    }
    int alt = ast_->alloc(NodeKind::Alternate);
    ast_->at(alt).kids.push_back(first);
    while (eat('|')) {
        int branch = parse_sequence();
        ast_->at(alt).kids.push_back(branch);
    }
    depth_--;
    return alt;
}

int Parser::parse_sequence() {
    int cat = ast_->alloc(NodeKind::Concat);
    for (;;) {
        skip_extended();
        int c = peek();
        if (c < 0 || c == '|' || c == ')') break;
        int piece = parse_repetition();
        if (piece >= 0) ast_->at(cat).kids.push_back(piece);
    }
    const std::vector<int> &kids = ast_->at(cat).kids;
    if (kids.empty()) {
        return ast_->alloc(NodeKind::Empty);
    }
    if (kids.size() == 1) {
        return kids[0];
    }
    return cat;
}

int Parser::parse_repetition() {
    int atom = parse_atom();
    if (atom < 0) return atom;
    return apply_quantifier(atom);
}

int Parser::apply_quantifier(int atom) {
    skip_extended();
    int c = peek();
    NodeKind kind;
    int rmin = 0, rmax = -1;
    bool counted = false;
    switch (c) {
        case '*':
            kind = NodeKind::Star;
            pos_++;
            break;
        case '+':
            kind = NodeKind::Plus;
            pos_++;
            break;
        case '?':
            kind = NodeKind::Quest;
            pos_++;
            break;
        case '{': {
            /* Could be a counted repeat or a literal brace.  Peek ahead: a
             * digit after '{' commits to a repeat. */
            if (!std::isdigit(peek2())) return atom;
            size_t save = pos_;
            pos_++;  /* '{' */
            rmin = parse_int(1000000);
            if (eat(',')) {
                if (peek() == '}')
                    rmax = -1;
                else
                    rmax = parse_int(1000000);
            } else {
                rmax = rmin;
            }
            if (!eat('}')) {
                /* Not a well-formed repeat; treat '{' as a literal. */
                pos_ = save;
                return atom;
            }
            if (rmax >= 0 && rmax < rmin) fail("quantifier range out of order");
            kind = NodeKind::Repeat;
            counted = true;
            break;
        }
        default:
            return atom;
    }

    int node = ast_->alloc(kind);
    Node &n = ast_->at(node);
    n.sub = atom;
    n.greedy = !has_flag(flags_, F_Ungreedy);
    if (counted) {
        n.min = rmin;
        n.max = rmax;
    }

    /* A trailing '?' flips greediness; a trailing '+' marks a possessive
     * quantifier, which hati treats as greedy (the distinction only affects
     * backtracking economy, not the matched language for these patterns). */
    if (eat('?')) {
        ast_->at(node).greedy = !ast_->at(node).greedy;
    } else if (eat('+')) {
        ast_->at(node).greedy = true;
    }
    return node;
}

int Parser::parse_atom() {
    skip_extended();
    int c = peek();
    switch (c) {
        case '(':
            return parse_group();
        case '[':
            return parse_class();
        case '.': {
            pos_++;
            int id = ast_->alloc(NodeKind::AnyChar);
            return id;
        }
        case '^':
            pos_++;
            return ast_->alloc(NodeKind::BeginLine);
        case '$':
            pos_++;
            return ast_->alloc(NodeKind::EndLine);
        case '\\':
            return parse_atom_escape();
        case '*':
        case '+':
        case '?':
            fail("quantifier with nothing to repeat");
        default:
            break;
    }
    /* A plain literal, possibly multi-byte in Unicode mode. */
    uint32_t r = decode_literal();
    int id = ast_->alloc(NodeKind::Literal);
    ast_->at(id).cp = r;
    return id;
}

uint32_t Parser::decode_literal() {
    if (has_flag(flags_, F_Unicode)) {
        Codepoint rn = utf8_decode(src_.data(), src_.size(), pos_);
        pos_ += rn.len;
        return rn.cp;
    }
    return static_cast<unsigned char>(src_[pos_++]);
}

int Parser::parse_int(int limit) {
    long v = 0;
    bool any = false;
    while (std::isdigit(peek())) {
        any = true;
        v = v * 10 + (advance() - '0');
        if (v > limit) v = limit;
    }
    if (!any) fail("expected a number");
    return static_cast<int>(v);
}

/* ------------------------------------------------------------------------- */
/* Groups.                                                                   */

int Parser::parse_group() {
    if (++depth_ > kMaxParseDepth) fail("pattern nested too deeply");
    expect('(', "to open a group");

    bool capturing = true;
    bool is_look = false;
    bool look_ahead = true;
    bool look_neg = false;
    std::string name;

    if (eat('?')) {
        int c = peek();
        if (c == ':') {
            pos_++;
            capturing = false;
        } else if (c == '=') {
            pos_++;
            is_look = true;
            look_ahead = true;
            look_neg = false;
        } else if (c == '!') {
            pos_++;
            is_look = true;
            look_ahead = true;
            look_neg = true;
        } else if (c == '<' && (peek2() == '=' || peek2() == '!')) {
            pos_++;  /* '<' */
            is_look = true;
            look_ahead = false;
            look_neg = (advance() == '!');
        } else if (c == '<' || c == 'P' || c == '\'') {
            /* Named capture: (?<name>...), (?P<name>...) or (?'name'...). */
            if (c == 'P') pos_++;
            char close = '>';
            if (peek() == '\'') close = '\'';
            pos_++;  /* '<' or '\'' */
            while (peek() >= 0 && peek() != close) {
                name.push_back(static_cast<char>(advance()));
            }
            expect(close, "to close a group name");
            capturing = true;
        } else {
            fail("unsupported group flavour");
        }
    }

    int cap_index = 0;
    if (capturing && !is_look) {
        cap_index = next_capture_++;
    }

    int body = parse_alternation();
    expect(')', "to close a group");
    depth_--;

    if (is_look) {
        int id = ast_->alloc(NodeKind::Look);
        Node &n = ast_->at(id);
        n.sub = body;
        n.ahead = look_ahead;
        n.negate = look_neg;
        return id;
    }
    if (!capturing) {
        int id = ast_->alloc(NodeKind::Group);
        ast_->at(id).sub = body;
        return id;
    }
    int id = ast_->alloc(NodeKind::Capture);
    Node &n = ast_->at(id);
    n.sub = body;
    n.cap_index = cap_index;
    n.name = name;
    /* Remember named captures so a later \k<name> can be linked to the group. */
    if (!name.empty()) named_.push_back(NamedGroup{name, id});
    return id;
}

void Parser::resolve_named(int backref_node, const std::string &name) {
    /* Point the back-reference at the group carrying `name`.  Names are matched
     * against the captures recorded so far, newest wins on a repeat. */
    for (size_t i = named_.size(); i-- > 0;) {
        if (named_[i].name == name) {
            ast_->at(backref_node).cap_index = ast_->at(named_[i].node_id).cap_index;
            return;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Character classes.                                                        */

int Parser::parse_class() {
    expect('[', "to open a character class");
    bool negate = eat('^');
    CharSet cs;

    /* A ']' immediately after '[' or '[^' is a literal ']'. */
    if (peek() == ']') {
        cs.add(']');
        pos_++;
    }

    while (peek() >= 0 && peek() != ']') {
        uint32_t lo;
        if (peek() == '\\') {
            bool is_class = false;
            uint32_t esc = parse_class_escape(&cs, &is_class);
            if (is_class) {
                /* The escape contributed a whole class (\d, \w, ...). */
                continue;
            }
            lo = esc;
        } else if (peek() == '[' && peek2() == ':') {
            /* POSIX class such as [:alpha:]. */
            pos_ += 2;
            bool pneg = eat('^');
            std::string pname;
            while (peek() >= 0 && peek() != ':') pname.push_back(static_cast<char>(advance()));
            expect(':', "in POSIX class");
            expect(']', "to close a POSIX class");
            CharSet pc;
            if (!class_by_name(pname, pneg, &pc)) fail("unknown POSIX class");
            cs.add_set(pc);
            continue;
        } else {
            lo = decode_literal();
        }

        if (peek() == '-' && peek2() != ']' && peek2() >= 0) {
            pos_++;  /* '-' */
            uint32_t hi;
            if (peek() == '\\') {
                bool is_class = false;
                hi = parse_class_escape(&cs, &is_class);
                if (is_class) {
                    /* Range endpoint was itself a class: treat '-' literally. */
                    cs.add(lo);
                    cs.add('-');
                    continue;
                }
            } else {
                hi = decode_literal();
            }
            if (hi < lo) fail("character class range out of order");
            cs.add_range(lo, hi);
        } else {
            cs.add(lo);
        }
    }
    expect(']', "to close a character class");

    cs.normalize();
    if (has_flag(flags_, F_IgnoreCase)) cs.fold_case();
    if (negate) cs.negate();

    int cid = ast_->add_class(cs);
    int id = ast_->alloc(NodeKind::Class);
    ast_->at(id).class_id = cid;
    return id;
}

/* ------------------------------------------------------------------------- */
/* Escapes.                                                                  */

/* Recognise the shorthand class escapes (\d \w \s and their negations, plus
 * \p{Name}/\P{Name}) and fill *out.  Assumes the escape letter is at peek().
 * Returns false for escapes that are not whole classes. */
bool Parser::read_class_shorthand(int c, CharSet *out) {
    bool uni = has_flag(flags_, F_Unicode);
    switch (c) {
        case 'd': *out = class_digit(false, uni); return true;
        case 'D': *out = class_digit(true, uni); return true;
        case 'w': *out = class_word(false, uni); return true;
        case 'W': *out = class_word(true, uni); return true;
        case 's': *out = class_space(false, uni); return true;
        case 'S': *out = class_space(true, uni); return true;
        case 'p':
        case 'P': {
            pos_++;  /* consume p/P */
            std::string name;
            if (eat('{')) {
                while (peek() >= 0 && peek() != '}') name.push_back(static_cast<char>(advance()));
                expect('}', "to close a \\p{...} property");
            } else if (peek() >= 0) {
                name.push_back(static_cast<char>(advance()));
            }
            if (!class_by_name(name, c == 'P', out)) fail("unknown Unicode property");
            return true;
        }
        default:
            return false;
    }
}

/* Decode a simple character escape (\n, \x41, \0, punctuation).  The escape
 * letter is at peek(); on return the cursor is past the whole escape. */
uint32_t Parser::read_escaped_char() {
    int c = advance();
    switch (c) {
        case 'n': return '\n';
        case 'r': return '\r';
        case 't': return '\t';
        case 'f': return '\f';
        case 'v': return '\v';
        case 'a': return '\a';
        case 'e': return 0x1B;
        case '0': return 0;
        case 'x': {
            uint32_t v = 0;
            if (eat('{')) {
                while (std::isxdigit(peek())) {
                    v = v * 16 + (std::isdigit(peek()) ? advance() - '0'
                                                       : (std::tolower(advance()) - 'a' + 10));
                }
                expect('}', "to close a \\x{...} escape");
            } else {
                for (int k = 0; k < 2 && std::isxdigit(peek()); k++) {
                    v = v * 16 + (std::isdigit(peek()) ? advance() - '0'
                                                       : (std::tolower(advance()) - 'a' + 10));
                }
            }
            return v;
        }
        default:
            /* Any other escaped byte stands for itself. */
            return static_cast<unsigned char>(c);
    }
}

int Parser::parse_atom_escape() {
    expect('\\', "for an escape");
    int c = peek();
    if (c < 0) fail("trailing backslash");

    /* Anchors. */
    switch (c) {
        case 'b': pos_++; return ast_->alloc(NodeKind::WordBoundary);
        case 'B': pos_++; return ast_->alloc(NodeKind::NoWordBound);
        case 'A': pos_++; return ast_->alloc(NodeKind::BeginText);
        case 'z':
        case 'Z': pos_++; return ast_->alloc(NodeKind::EndText);
        default:
            break;
    }

    /* Shorthand and property classes become Class nodes. */
    CharSet cs;
    if (read_class_shorthand(c, &cs)) {
        if (c != 'p' && c != 'P') pos_++;  /* single-letter shorthands */
        int cid = ast_->add_class(cs);
        int id = ast_->alloc(NodeKind::Class);
        ast_->at(id).class_id = cid;
        return id;
    }

    /* Numeric back-references. */
    if (c >= '1' && c <= '9') {
        int n = parse_int(kMaxCaptures);
        int id = ast_->alloc(NodeKind::Backref);
        ast_->at(id).cap_index = n;
        return id;
    }
    if (c == 'k') {
        pos_++;
        char close = '>';
        int open = peek();
        if (open == '<') close = '>';
        else if (open == '\'') close = '\'';
        else if (open == '{') close = '}';
        else fail("expected a name after \\k");
        pos_++;
        std::string name;
        while (peek() >= 0 && peek() != close) name.push_back(static_cast<char>(advance()));
        expect(close, "to close a \\k name");
        int id = ast_->alloc(NodeKind::Backref);
        ast_->at(id).name = name;
        resolve_named(id, name);
        return id;
    }

    /* Otherwise a literal code point. */
    uint32_t r = read_escaped_char();
    int id = ast_->alloc(NodeKind::Literal);
    ast_->at(id).cp = r;
    return id;
}

uint32_t Parser::parse_class_escape(CharSet *cls, bool *is_class) {
    expect('\\', "for an escape");
    int c = peek();
    if (c < 0) fail("trailing backslash");

    CharSet sub;
    if (read_class_shorthand(c, &sub)) {
        if (c != 'p' && c != 'P') pos_++;
        cls->add_set(sub);
        *is_class = true;
        return 0;
    }
    /* Inside a class, \b is a backspace rather than a word boundary. */
    if (c == 'b') {
        pos_++;
        *is_class = false;
        return 0x08;
    }
    *is_class = false;
    return read_escaped_char();
}

}  // namespace hati
