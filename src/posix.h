#ifndef HATI_POSIX_H
#define HATI_POSIX_H

/* A POSIX regular-expression front end for the hati engine.
 *
 * POSIX defines two regex dialects, and neither one is quite the Perl-style
 * language the core parser speaks:
 *
 *   - ERE (Extended Regular Expressions) is the closer cousin.  The operators
 *     `. * + ? { } ( ) | ^ $` all mean what the core expects, so the front end
 *     mostly copies the pattern through.  The differences are in the escapes:
 *     POSIX has no `\d \w \s` shorthands, so a `\d` there is just a literal
 *     `d`, and a backslash before any ordinary character simply yields that
 *     character.
 *
 *   - BRE (Basic Regular Expressions) is the older, quirkier dialect.  There
 *     the grouping and counted-repetition operators are *escaped* — `\( \)`
 *     and `\{ \}` — while bare `( ) { }` are literals.  The alternation and
 *     the `+`/`?` quantifiers are GNU extensions written `\| \+ \?`; unescaped
 *     they are ordinary characters.  `*` is a literal at the point where it
 *     could not follow an expression, and `^`/`$` are anchors only at the
 *     edges of the pattern.
 *
 * This module rewrites either dialect into an equivalent core source string
 * and, for convenience, wraps the result in a compiled matcher.  The rewrite
 * is a single left-to-right pass; it is deliberately a token translator rather
 * than a full parser, so it aims to be faithful on the common shapes and
 * conservative on the exotic corners.
 */

#include <string>

#include "common.h"
#include "match.h"
#include "regex.h"

namespace hati {

/* Which POSIX dialect a pattern is written in. */
enum class PosixKind { Ere, Bre };

/* Translate a POSIX pattern into the core (Perl-style) source string that the
 * hati parser accepts.  The returned string is what PosixRegex compiles. */
std::string posix_to_core(const std::string &pattern, PosixKind kind);

/* A compiled POSIX matcher.  Construction translates the pattern once and
 * compiles it; matching afterwards is a plain core match and may be repeated
 * cheaply. */
class PosixRegex {
public:
    PosixRegex(const std::string &pattern, PosixKind kind = PosixKind::Ere,
               bool ignore_case = false);

    /* Leftmost search anywhere in `text`. */
    bool search(Span text, Match *out = nullptr) const;

    /* Whole-string match: the pattern must consume all of `text`. */
    bool match(Span text, Match *out = nullptr) const;

    /* The core source string the POSIX pattern was translated into. */
    const std::string &translated() const { return core_; }

private:
    std::string core_;
    Regex re_;
};

}  // namespace hati

#endif  // HATI_POSIX_H
