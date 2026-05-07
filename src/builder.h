#ifndef HATI_BUILDER_H
#define HATI_BUILDER_H

/* A small fluent builder for constructing regular-expression pattern strings.
 *
 * Nothing here touches the matching engine: the module is a pure text helper
 * that assembles a pattern out of literals, character classes, groups and
 * quantifiers.  It is handy when a pattern has to be generated from data (a
 * list of keywords, a set of options, an escaped user string) rather than
 * written by hand, and it keeps the escaping rules in one place so callers do
 * not have to remember which characters are special where.
 *
 * The output is an ordinary std::string that can be fed straight to
 * Regex::compile, but because the builder never parses what it produces it is
 * intentionally forgiving: raw() lets the caller splice in arbitrary syntax.
 */

#include <string>
#include <vector>

#include "common.h"

namespace hati {

/* Back-slash escape every character that carries a special meaning at the top
 * level of a pattern so the result matches `literal` verbatim. */
std::string regex_escape(const std::string &literal);

/* Escape the characters that are special *inside* a bracket expression, so
 * `chars` can be dropped into `[...]` without changing its meaning. */
std::string class_escape(const std::string &chars);

/* Fluent accumulator for a pattern.  Each mutating method returns *this so
 * calls chain: PatternBuilder().literal("a").digit().plus().build().
 *
 * Quantifiers (optional/star/plus/repeat) apply to the most recently appended
 * atom.  The builder remembers where that atom started; if the atom spans more
 * than a single byte and is not already a group it is wrapped in a
 * non-capturing group first so the quantifier binds to the whole thing. */
class PatternBuilder {
public:
    PatternBuilder() = default;

    /* Append `s` with every metacharacter escaped. */
    PatternBuilder &literal(const std::string &s);

    /* Append `s` exactly as given, trusting the caller to supply valid syntax. */
    PatternBuilder &raw(const std::string &s);

    /* The dot metacharacter: any character (subject to the DotAll flag). */
    PatternBuilder &any();

    /* The common perl-style shorthands. */
    PatternBuilder &digit();
    PatternBuilder &word();
    PatternBuilder &space();

    /* A bracket class built from `members`.  The members are class-escaped so
     * they are treated as literal characters; pass a ready-made range through
     * raw() instead if that is not wanted.  With `negate` the class becomes a
     * negated one ([^...]). */
    PatternBuilder &char_class(const std::string &members, bool negate = false);

    /* A non-capturing alternation of the given sub-patterns: (?:a|b|c).  Each
     * alternative is inserted verbatim, so callers escape as needed. */
    PatternBuilder &one_of(const std::vector<std::string> &alts);

    /* Wrap another builder's pattern in a non-capturing group. */
    PatternBuilder &group(const PatternBuilder &inner);

    /* Wrap another builder's pattern in a capturing group.  A non-empty `name`
     * produces a named group (?<name>...). */
    PatternBuilder &capture(const PatternBuilder &inner, const std::string &name = "");

    /* Quantifiers over the last appended atom. */
    PatternBuilder &optional();
    PatternBuilder &star(bool greedy = true);
    PatternBuilder &plus(bool greedy = true);
    PatternBuilder &repeat(int min, int max);

    /* Anchors and boundaries. */
    PatternBuilder &begin_line();
    PatternBuilder &end_line();
    PatternBuilder &word_boundary();

    /* The accumulated pattern. */
    std::string build() const;

private:
    /* Record the start of a freshly appended atom.  `grouped` is true when the
     * atom is already a single quantifiable unit (a group or a bracket class)
     * even though it is longer than one byte. */
    void mark_atom(size_t start, bool grouped);

    /* Ensure the last atom is a single quantifiable unit, wrapping it in
     * (?:...) if it is bare multi-byte text.  Returns false when there is no
     * atom to quantify, in which case the caller does nothing. */
    bool wrap_last_atom();

    /* Append a quantifier suffix to the (already grouped) last atom. */
    void append_quantifier(const std::string &suffix);

    std::string out_;
    /* Offset of the last appended atom, or npos when nothing quantifiable has
     * been appended yet (e.g. right after an anchor). */
    size_t last_atom_ = std::string::npos;
    /* Whether the last atom is already a single quantifiable unit. */
    bool last_grouped_ = false;
};

/* Join `parts` into one pattern by concatenation.  The parts are inserted
 * verbatim; this is the free-function counterpart to chaining raw() calls. */
std::string sequence(const std::vector<std::string> &parts);

}  // namespace hati

#endif  // HATI_BUILDER_H
