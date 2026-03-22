#ifndef HATI_PARSER_H
#define HATI_PARSER_H

/* Recursive-descent parser from pattern text to an Ast.
 *
 * The grammar is the familiar Perl-style one:
 *
 *   alternation := sequence ('|' sequence)*
 *   sequence    := repetition*
 *   repetition  := atom quantifier?
 *   quantifier  := ('*' | '+' | '?' | '{' m (',' n?)? '}') ('?' | '+')?
 *   atom        := literal | '.' | class | group | anchor | escape
 *
 * The parser is byte-oriented; in Unicode mode multi-byte literals are decoded
 * into single Literal nodes.  Free-spacing mode (the 'x' flag) drops unescaped
 * whitespace and '#'-to-end-of-line comments outside of classes. */

#include <string>

#include "ast.h"
#include "common.h"

namespace hati {

class Parser {
public:
    Parser(const std::string &pattern, unsigned flags);

    /* Parse the whole pattern into `out`.  Throws CompileError on a malformed
     * pattern.  On success `out.root` names the top node. */
    void parse(Ast &out);

private:
    /* Grammar productions.  Each returns a node id in the shared Ast. */
    int parse_alternation();
    int parse_sequence();
    int parse_repetition();
    int parse_atom();
    int parse_group();
    int parse_class();

    /* Escape handling.  Outside a class an escape produces a node (a class
     * shorthand, an anchor, a back-reference or a literal); inside a class it
     * either contributes a whole sub-class or yields a single code point. */
    int parse_atom_escape();
    uint32_t parse_class_escape(CharSet *cls, bool *is_class);
    uint32_t read_escaped_char();  /* '\' already consumed; simple char escapes */
    bool read_class_shorthand(int c, CharSet *out);  /* \d \w \s and \p{...} */

    /* Quantifier application: wrap `atom` per the following operator, if any. */
    int apply_quantifier(int atom);

    /* Cursor helpers over the pattern bytes. */
    int peek() const;        /* current byte or -1 at end            */
    int peek2() const;       /* next byte or -1                      */
    int advance();           /* consume and return current byte      */
    bool eat(char c);        /* consume `c` if present               */
    void expect(char c, const char *what);
    bool eof() const { return pos_ >= src_.size(); }
    void skip_extended();    /* honour free-spacing mode             */

    uint32_t decode_literal();  /* decode one (possibly multibyte) cp */
    int parse_int(int limit);   /* parse a bounded decimal integer      */

    [[noreturn]] void fail(const std::string &msg);
    [[noreturn]] void fail_at(const std::string &msg, size_t at);

    /* Resolve a \k<name> back-reference to its group by consulting the table of
     * named captures seen so far. */
    void resolve_named(int backref_node, const std::string &name);

    const std::string src_;
    unsigned flags_;
    size_t pos_ = 0;
    int depth_ = 0;
    int next_capture_ = 1;
    Ast *ast_ = nullptr;

    /* Captures with a name, recorded as they are parsed so a later \k<name>
     * back-reference can be linked to the group it names. */
    struct NamedGroup {
        std::string name;
        int node_id;
    };
    std::vector<NamedGroup> named_;
};

}  // namespace hati

#endif  // HATI_PARSER_H
