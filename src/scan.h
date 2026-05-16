#ifndef HATI_SCAN_H
#define HATI_SCAN_H

/* A tiny tokenizer built on top of the hati Regex engine.
 *
 * A Scanner holds an ordered list of named rules.  Each rule pairs a name with
 * a compiled pattern; scanning walks the input left to right and, at every
 * position, asks each rule whether its pattern matches starting exactly there.
 * The winner is the longest such match, with earlier-registered rules breaking
 * ties.  Rules registered through skip() still take part in the contest but
 * their matched text is thrown away instead of being turned into a token —
 * that is how whitespace and comments are dropped.
 *
 * The design keeps the machinery small: there is no separate DFA table or
 * priority queue, just a linear scan over the rules at each byte.  That is
 * plenty for the modest grammars a lexer of this shape is asked to handle, and
 * it keeps the longest-match / registration-order semantics obvious.
 */

#include <string>
#include <vector>

#include "common.h"
#include "match.h"
#include "regex.h"

namespace hati {

/* A single lexical token.  `name` is the rule that produced it, `text` is the
 * exact bytes it covered, and [begin, end) are byte offsets into the input the
 * token was scanned from.  A token produced by the error recovery path in
 * scan() carries the name "error" and always spans a single byte. */
struct Token {
    std::string name;
    std::string text;
    int begin = 0;
    int end = 0;
};

class Scanner {
public:
    /* Register a token-producing rule.  `pattern` is compiled once, here; a
     * malformed pattern propagates the CompileError thrown by Regex::compile.
     * Rules are tried in registration order, so register the more specific
     * patterns (keywords) before the general ones (identifiers). */
    void rule(const std::string &name, const std::string &pattern, unsigned flags = F_None);

    /* Register a rule whose matched text is discarded rather than emitted.
     * Useful for whitespace and comments.  Skipped rules still compete in the
     * longest-match contest exactly like ordinary rules. */
    void skip(const std::string &pattern, unsigned flags = F_None);

    /* Tokenize the whole input.  At a position where no rule matches, a token
     * named "error" covering one byte is emitted and scanning advances past
     * it, so scan() always makes progress and terminates.  A rule that matches
     * empty at a position is likewise treated as no progress. */
    std::vector<Token> scan(Span text) const;

    /* Like scan(), but strict: on the first byte no rule can consume, scanning
     * stops, `*bad` is set to that offset and false is returned.  On success
     * the tokens are appended to `*out`, `*bad` is left untouched and true is
     * returned.  Either pointer may be null. */
    bool scan_strict(Span text, std::vector<Token> *out, int *bad) const;

    /* Number of registered rules, skip rules included. */
    size_t rule_count() const;

private:
    struct Rule {
        std::string name;
        Regex re;
        bool skip = false;
    };

    /* Find the winning rule at byte offset `pos`.  On a hit, returns the index
     * of the winning rule and writes the match end (an offset strictly greater
     * than `pos`) into `*end`.  Returns -1 when nothing matches at `pos` or the
     * only matches are empty. */
    int best_at(Span text, int pos, int *end) const;

    std::vector<Rule> rules_;
};

}  // namespace hati

#endif  // HATI_SCAN_H
