#ifndef HATI_HIGHLIGHT_H
#define HATI_HIGHLIGHT_H

/* Showing where a pattern matched.
 *
 * These helpers take a compiled Regex and a subject string and produce a
 * human-readable rendering of the matches for a terminal.  There are two
 * flavours: an ANSI-coloured copy of the subject with every match wrapped in
 * escape sequences (and, optionally, each capture group tinted a second
 * colour), and a two-line caret/tilde annotation that marks the matched
 * columns without needing colour support.  Nothing here mutates the subject;
 * every function returns a freshly built string.
 *
 * All offsets are byte offsets into the subject, matching the rest of the
 * library, so the renderers stay byte-oriented and never assume the input is
 * valid UTF-8. */

#include <string>

#include "common.h"
#include "match.h"
#include "regex.h"

namespace hati {

/* The escape sequences used by highlight_all.  The defaults are the usual
 * SGR codes: bold red for the whole match, bold blue for capture groups, and
 * a plain reset to turn either off.  Callers that render to something other
 * than an ANSI terminal can swap in their own markers (for example HTML tags)
 * without touching the rendering logic. */
struct HighlightStyle {
    std::string match_on = "\x1b[1;31m";
    std::string match_off = "\x1b[0m";
    std::string group_on = "\x1b[1;34m";
    std::string group_off = "\x1b[0m";

    /* When true, highlight_all also wraps each capturing group inside a match
     * with group_on/group_off.  Off by default so the common case stays a
     * simple match highlight. */
    bool color_groups = false;
};

/* Return a copy of `text` with every non-overlapping match wrapped in the
 * style's match_on/match_off pair.  When style.color_groups is set, each
 * capturing group within a match is additionally wrapped in the group pair.
 * Text between and around matches is copied verbatim. */
std::string highlight_all(const Regex &re, Span text,
                          const HighlightStyle &style = HighlightStyle());

/* Return two lines separated by a newline: the original subject, and a line
 * of the same column width in which each matched byte carries a marker.  The
 * first byte of every match is '^' and the remaining matched bytes are '~';
 * columns outside any match are spaces.  Useful for plain (colour-free)
 * output such as log files or test fixtures. */
std::string underline_matches(const Regex &re, Span text);

/* The number of non-overlapping matches of `re` in `text`. */
int count_matches(const Regex &re, Span text);

}  // namespace hati

#endif  // HATI_HIGHLIGHT_H
