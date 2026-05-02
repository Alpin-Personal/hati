#ifndef HATI_GLOB_H
#define HATI_GLOB_H

/* Shell-style glob patterns on top of the hati engine.
 *
 * A glob is the familiar wildcard language used by command shells: `*` stands
 * for any run of characters, `?` for a single one, `[...]` for a character set
 * and `{a,b}` for an alternation.  This module rewrites such a pattern into an
 * equivalent hati regular expression and, for convenience, wraps the result in
 * a compiled matcher.
 *
 * Two dialects are offered.  The plain dialect treats the whole subject as one
 * flat string, so `*` and `?` happily cross `/` separators.  The `pathnames`
 * dialect is the one shells use for file paths: a single `*` or `?` never
 * spans a `/`, while the doubled `**` does (it walks into sub-directories).
 *
 * The translation always anchors at both ends, so a glob is required to match
 * the entire subject rather than a substring.
 */

#include <string>

#include "common.h"
#include "regex.h"

namespace hati {

/* Translate a glob pattern into a hati regular-expression source string.
 *
 * When `pathnames` is false the wildcards are greedy across the whole subject;
 * when it is true they respect `/` boundaries in the usual shell fashion.  The
 * returned pattern is anchored with \A(?:...)\z so it matches end to end. */
std::string glob_to_regex(const std::string &glob, bool pathnames = false);

/* A compiled glob matcher.  Construction translates the pattern and compiles
 * it once; matching afterwards is a plain regex match and may be repeated. */
class Glob {
public:
    explicit Glob(const std::string &pattern, bool pathnames = false);

    /* True when the glob matches the whole of `text`. */
    bool matches(Span text) const;
    bool matches(const std::string &text) const;

    /* The regex source the glob was translated into (handy for tests). */
    const std::string &source() const { return src_; }

private:
    Regex re_;
    std::string src_;
};

/* One-shot convenience: compile `pattern` as a glob and test it against
 * `text`.  Prefer the Glob class when the same pattern is reused. */
bool fnmatch(const std::string &pattern, const std::string &text,
             bool pathnames = false);

}  // namespace hati

#endif  // HATI_GLOB_H
