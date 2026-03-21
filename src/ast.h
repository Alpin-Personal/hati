#ifndef HATI_AST_H
#define HATI_AST_H

/* The parser's output is a small abstract syntax tree describing the pattern.
 *
 * Nodes live in a single pool (a flat vector) and refer to one another by
 * index rather than by pointer, which keeps the tree compact and trivially
 * copyable and lets the compiler walk it without chasing allocations.  Leaf
 * character classes are stored out of line in a parallel table so that several
 * nodes can share one class and so the compiler can hand the matcher a stable
 * class id.
 *
 * The pool grows as the parser discovers nodes; see Ast::alloc.  Node ids are
 * stable for the lifetime of the tree, which is what the compiler and the
 * renderer walk. */

#include <string>
#include <vector>

#include "charset.h"

namespace hati {

enum class NodeKind {
    Empty,        /* matches the empty string                      */
    Literal,      /* a single code point (`cp`)                  */
    Class,        /* a character class (`class_id`)                */
    AnyChar,      /* the dot metacharacter                         */
    BeginText,    /* \A                                            */
    EndText,      /* \z                                            */
    BeginLine,    /* ^                                             */
    EndLine,      /* $                                             */
    WordBoundary, /* \b                                            */
    NoWordBound,  /* \B                                            */
    Concat,       /* sequence of `kids`                            */
    Alternate,    /* first-match-wins over `kids`                  */
    Star,         /* `sub` repeated zero or more times             */
    Plus,         /* `sub` repeated one or more times              */
    Quest,        /* `sub` optional                                */
    Repeat,       /* `sub` repeated [min,max] times                */
    Capture,      /* capturing group (`cap_index`, optional `name`)*/
    Group,        /* non-capturing group (?:...)                   */
    Backref,      /* \1 or \k<name>                                */
    Look,         /* look-around; see `ahead`/`negate`             */
};

struct Node {
    NodeKind kind = NodeKind::Empty;

    uint32_t cp = 0;   /* Literal                              */
    int class_id = -1;   /* Class: index into Ast::classes       */
    int sub = -1;        /* unary child (Star/Plus/Quest/Repeat/ */
                         /* Capture/Group/Look)                  */
    std::vector<int> kids;  /* Concat / Alternate children       */

    int min = 0;         /* Repeat lower bound                   */
    int max = -1;        /* Repeat upper bound, -1 == unbounded  */
    bool greedy = true;  /* quantifier greediness                */

    int cap_index = 0;   /* Capture / Backref group number       */
    std::string name;    /* named group, empty when anonymous    */

    bool ahead = true;   /* Look: look-ahead vs look-behind      */
    bool negate = false; /* Look: negative assertion             */
};

/* The whole tree plus its side tables.  The `root` id names the top node. */
class Ast {
public:
    /* Allocate a fresh node of `kind` and return its id. */
    int alloc(NodeKind kind);

    /* Pre-size the node pool.  The parser primes this with a budget big enough
     * for a typical pattern so the common case never reallocates. */
    void reserve(int n) { nodes_.reserve(n); }

    Node &at(int id) { return nodes_[id]; }
    const Node &at(int id) const { return nodes_[id]; }

    /* Register a character class and return its id for Node::class_id. */
    int add_class(const CharSet &cs);
    const CharSet &class_at(int id) const { return classes_[id]; }
    CharSet &class_at(int id) { return classes_[id]; }

    int size() const { return static_cast<int>(nodes_.size()); }
    int class_count() const { return static_cast<int>(classes_.size()); }

    int root = -1;
    int num_captures = 0;  /* highest capturing group index seen  */

private:
    std::vector<Node> nodes_;
    std::vector<CharSet> classes_;
};

}  // namespace hati

#endif  // HATI_AST_H
