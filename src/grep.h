#ifndef HATI_GREP_H
#define HATI_GREP_H

/* Line-oriented search on top of the hati Regex engine.
 *
 * This is the grep half of the toolkit: instead of asking whether a pattern
 * occurs somewhere in a blob of text, it splits the text into lines and reports
 * which lines the pattern touches.  The behaviour deliberately mirrors the
 * common command-line grep so the output reads the way people expect — line
 * numbers, a few lines of leading or trailing context, an inverted sense, and
 * the count-only and names-only shortcuts.
 *
 * A line "matches" when the pattern is found anywhere inside it (a substring
 * search, not an anchored one), optionally flipped by the invert option.  When
 * context is requested the matching lines are surrounded by their neighbours;
 * overlapping context windows are merged so no source line is ever emitted
 * twice, and groups that are not adjacent in the file are separated by the
 * customary "--" marker.
 *
 * The module owns none of the caller's text.  run() and its helpers take the
 * whole document by const reference and return freshly built strings and
 * vectors; the Regex reference handed to the constructor must outlive the Grep
 * that borrows it, exactly as with the other Regex-backed helpers here.
 */

#include <istream>
#include <sstream>
#include <string>
#include <vector>

#include "common.h"
#include "regex.h"

namespace hati {

/* Knobs that shape a search, gathered in one struct so the constructor stays
 * tidy and callers can fill in only what they care about.  The defaults give
 * plain grep: no context, no line numbers, matching (not inverted) lines, and
 * the full per-line rendering rather than a count or a bare filename. */
struct GrepOptions {
    int before = 0;             /* lines of leading context to show (-B)          */
    int after = 0;              /* lines of trailing context to show (-A)         */
    bool line_numbers = false;  /* prefix each emitted line with its number (-n)  */
    bool invert = false;        /* treat non-matching lines as the hits (-v)      */
    bool count_only = false;    /* emit just the number of matching lines (-c)    */
    bool names_only = false;    /* emit the filename if anything matched (-l)     */
    std::string filename;       /* name shown as the "file:" prefix, if any       */
};

/* One line in the structured result of a search.  `number` is the 1-based line
 * number as it appeared in the document.  `is_match` is set when the line is a
 * hit in its own right (after the invert option has been applied); `is_context`
 * is set when the line was pulled in only because it neighbours a hit.  A line
 * is never both — a match that also happens to sit inside another match's
 * context window is reported as the match it is. */
struct GrepLine {
    int number = 0;
    std::string text;
    bool is_match = false;
    bool is_context = false;
};

/* A configured line search.
 *
 * Construction just records the pattern and options; the work happens in the
 * query methods, each of which may be called any number of times with different
 * documents.  collect() is the low-level view (structured lines with context),
 * count() the cheap tally, and run() the ready-to-print rendering that ties the
 * options together the way a command-line tool would. */
class Grep {
public:
    /* Borrow `re` for matching and copy `opt` for configuration.  `re` must
     * outlive this Grep. */
    Grep(const Regex &re, const GrepOptions &opt);

    /* Search every line of `content` and return the formatted output block,
     * newline-terminated and ready to print.  Honours count_only and
     * names_only before falling back to the per-line rendering. */
    std::string run(const std::string &content) const;

    /* Lower-level query: the matching lines plus their before/after context,
     * merged and ordered, with each line tagged as match or context. */
    std::vector<GrepLine> collect(const std::string &content) const;

    /* Number of matching lines in `content` (after the invert option). */
    int count(const std::string &content) const;

private:
    /* Split `content` into lines on '\n'.  A trailing newline does not create a
     * spurious empty final line; every other embedded '\n' does separate. */
    static std::vector<std::string> split_lines(const std::string &content);

    /* Whether `line` counts as a hit under the current options (the raw regex
     * result exclusive-or'd with opt_.invert). */
    bool line_matches(const std::string &line) const;

    const Regex &re_;
    GrepOptions opt_;
};

}  // namespace hati

#endif  // HATI_GREP_H
