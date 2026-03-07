#ifndef HATI_COMMON_H
#define HATI_COMMON_H

/* Shared configuration and small helpers for the hati regular-expression
 * engine.
 *
 * hati compiles a pattern through several stages: a lexer turns the source
 * bytes into tokens, a recursive-descent parser builds a small abstract
 * syntax tree, a compiler lowers the tree into a flat instruction program,
 * and one of three execution engines (a backtracking matcher, a Thread-style
 * NFA simulation, or a lazily built DFA) runs the program against a subject
 * string.  Everything is UTF-8 aware but byte-oriented at the lowest level,
 * which keeps the hot loops branch-light.
 *
 * The whole library is written to a single guiding rule: the engine never
 * takes ownership of the caller's text.  A compiled pattern is immutable and
 * may be shared between threads for read-only matching.
 */

#include <cstddef>
#include <cstdint>
#include <string>

namespace hati {

/* A non-owning view over a run of bytes.  We roll our own rather than lean on
 * std::string_view so the type can carry a couple of engine-specific helpers
 * and so the public headers stay usable under -std=c++11 tool-chains. */
struct Span {
    const char *data = nullptr;
    size_t size = 0;

    Span() = default;
    Span(const char *d, size_t n) : data(d), size(n) {}
    Span(const std::string &s) : data(s.data()), size(s.size()) {}
    Span(const char *s);

    bool empty() const { return size == 0; }
    char operator[](size_t i) const { return data[i]; }

    Span slice(size_t from) const { return Span(data + from, size - from); }
    Span slice(size_t from, size_t to) const { return Span(data + from, to - from); }

    std::string str() const { return std::string(data, size); }
    bool equals(const Span &o) const;
};

/* Flags that alter how a pattern is parsed and matched.  They compose as a bit
 * set; see Regex::compile.  The values are stable and part of the public ABI. */
enum Flags : unsigned {
    F_None = 0,
    F_IgnoreCase = 1u << 0,  /* 'i' — ASCII and simple Unicode case folding      */
    F_Multiline = 1u << 1,   /* 'm' — ^ and $ match at embedded line breaks      */
    F_DotAll = 1u << 2,      /* 's' — . matches a newline as well                */
    F_Ungreedy = 1u << 3,    /* 'U' — quantifiers are lazy unless marked greedy  */
    F_Extended = 1u << 4,    /* 'x' — free-spacing: unescaped whitespace ignored */
    F_Unicode = 1u << 5,     /* 'u' — treat the subject as UTF-8 code points     */
    F_Anchored = 1u << 6,    /* match must begin at the search start position    */
};

inline Flags operator|(Flags a, Flags b) {
    return static_cast<Flags>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
}
inline bool has_flag(unsigned set, Flags f) {
    return (set & static_cast<unsigned>(f)) != 0;
}

/* Engine selection.  The public API picks one automatically based on the
 * pattern's feature set, but the choice can be forced for testing. */
enum class Engine {
    Auto,       /* pick per pattern (default)                       */
    Backtrack,  /* recursive backtracking; supports back-references */
    Thread,       /* linear-time NFA thread simulation with captures  */
    Dfa,        /* lazily materialized DFA; fastest, no captures    */
};

/* The largest capturing group index we are willing to track.  Groups beyond
 * this are still parsed but do not record positions. */
static const int kMaxCaptures = 999;

/* Recursion / repetition guards.  Patterns that would blow these are rejected
 * at compile time rather than at match time. */
static const int kMaxProgramSize = 1u << 20;
static const int kMaxParseDepth = 1200;

/* Small helpers shared across translation units. */
bool is_word_byte(unsigned char c);
bool is_space_byte(unsigned char c);
bool is_digit_byte(unsigned char c);
unsigned char ascii_fold(unsigned char c);

}  // namespace hati

#endif  // HATI_COMMON_H
