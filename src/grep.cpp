#include "grep.h"

#include <sstream>

/* Implementation notes.
 *
 * The search itself is small: split the document into lines, ask the regex
 * about each one, and remember which line numbers were hits.  Everything else
 * is bookkeeping around the two features that make grep output pleasant to
 * read — context lines and the various presentation modes.
 *
 * Context handling is the only part that needs care.  Two matches that sit
 * close together will each want to show a few lines on either side, and those
 * windows can overlap or even nest.  Rather than emit a line once per match
 * that claims it, we compute, for every hit, the inclusive line range it wants
 * to display, then walk the lines in order and emit each at most once.  A line
 * that any hit's window covers is shown; a line that is itself a hit is tagged
 * as a match, otherwise as context.  Because we sweep the document in order and
 * track the last line we emitted, spotting a gap between two context groups (to
 * print the "--" separator) is just a comparison against the previous number.
 *
 * Line splitting follows the usual text-file convention: '\n' ends a line, and
 * a final trailing '\n' terminates the last line rather than introducing an
 * empty one after it.  A document with no trailing newline still yields its
 * last partial line.  We keep byte semantics throughout — a "line" is the run
 * of bytes between newlines — which matches how the Regex engine treats its
 * subject and keeps multibyte text working without special cases here.
 */

namespace hati {

Grep::Grep(const Regex &re, const GrepOptions &opt) : re_(re), opt_(opt) {}

/* Break `content` on '\n'.
 *
 * We push a line every time we cross a newline, then, once the loop ends, push
 * whatever trailing bytes remain — but only if there are any.  That last guard
 * is what makes a trailing '\n' terminate the final line instead of spawning an
 * empty one: after consuming the newline the remainder is empty, so nothing is
 * appended.  A document that is exactly "" yields no lines at all. */
std::vector<std::string> Grep::split_lines(const std::string &content) {
    std::vector<std::string> lines;
    std::string cur;
    cur.reserve(128);

    for (char c : content) {
        if (c == '\n') {
            lines.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }

    /* Trailing bytes with no closing newline form one more line.  If the last
     * byte was a newline `cur` is empty here and we add nothing, which is the
     * "no phantom empty line" rule. */
    if (!cur.empty())
        lines.push_back(cur);

    return lines;
}

/* A line is a hit when the pattern is found somewhere inside it, unless the
 * invert option is set, in which case the sense is flipped.  Span constructs
 * straight from the std::string, so no copy of the line's bytes is made. */
bool Grep::line_matches(const std::string &line) const {
    bool found = re_.search(Span(line));
    /* XOR with invert: matching lines when invert is off, the rest when on. */
    return found != opt_.invert;
}

int Grep::count(const std::string &content) const {
    std::vector<std::string> lines = split_lines(content);
    int hits = 0;
    for (const std::string &line : lines) {
        if (line_matches(line))
            hits++;
    }
    return hits;
}

std::vector<GrepLine> Grep::collect(const std::string &content) const {
    std::vector<std::string> lines = split_lines(content);
    const int n = static_cast<int>(lines.size());

    std::vector<GrepLine> out;
    if (n == 0)
        return out;

    /* First pass: find the hits.  We record a plain bool per line rather than
     * building GrepLine objects yet, because the context windows below need to
     * consult "is this line a match" for lines we may or may not emit. */
    std::vector<char> is_hit(static_cast<size_t>(n), 0);
    bool any = false;
    for (int i = 0; i < n; i++) {
        if (line_matches(lines[static_cast<size_t>(i)])) {
            is_hit[static_cast<size_t>(i)] = 1;
            any = true;
        }
    }
    if (!any)
        return out;

    /* Clamp the context counts at zero; a negative option value would other-
     * wise shrink the windows below the hit itself and drop matches. */
    const int before = opt_.before > 0 ? opt_.before : 0;
    const int after = opt_.after > 0 ? opt_.after : 0;

    /* Second pass: mark, for every line, whether some hit's context window
     * covers it.  `show` is the union of all windows; walking it in order and
     * merging is then just "emit every marked line once", which naturally
     * collapses overlapping and nested windows. */
    std::vector<char> show(static_cast<size_t>(n), 0);
    for (int i = 0; i < n; i++) {
        if (!is_hit[static_cast<size_t>(i)])
            continue;
        int lo = i - before;
        int hi = i + after;
        if (lo < 0)
            lo = 0;
        if (hi > n - 1)
            hi = n - 1;
        for (int j = lo; j <= hi; j++)
            show[static_cast<size_t>(j)] = 1;
    }

    /* Third pass: materialise the lines we decided to show, in document order.
     * A shown line that is itself a hit is a match; any other shown line was
     * pulled in only as context. */
    for (int i = 0; i < n; i++) {
        if (!show[static_cast<size_t>(i)])
            continue;

        GrepLine gl;
        gl.number = i + 1;  /* line numbers are 1-based, as tools report them */
        gl.text = lines[static_cast<size_t>(i)];
        if (is_hit[static_cast<size_t>(i)]) {
            gl.is_match = true;
            gl.is_context = false;
        } else {
            gl.is_match = false;
            gl.is_context = true;
        }
        out.push_back(std::move(gl));
    }

    return out;
}

std::string Grep::run(const std::string &content) const {
    std::ostringstream os;

    /* Count-only short-circuits everything else: just the tally and a newline. */
    if (opt_.count_only) {
        os << count(content) << "\n";
        return os.str();
    }

    /* Names-only prints the filename once if there was any hit at all, and
     * nothing otherwise.  We reuse count() rather than collect() because the
     * context lines are irrelevant to a yes/no answer. */
    if (opt_.names_only) {
        if (count(content) > 0)
            os << opt_.filename << "\n";
        return os.str();
    }

    std::vector<GrepLine> hits = collect(content);

    /* Whether to print the "file:" (or "file-") prefix at all.  GNU grep shows
     * it when a filename is available; we mirror that. */
    const bool with_name = !opt_.filename.empty();

    /* `prev` is the number of the last line we emitted, used to detect the gaps
     * between context groups so we can drop in the "--" separator.  It starts at
     * a sentinel that can never be "one less than" the first line number. */
    int prev = -1;

    for (const GrepLine &gl : hits) {
        /* A break in the run of line numbers means the previous group and this
         * one are not adjacent in the file, so separate them.  We only do this
         * once we have actually emitted a line (prev >= 0). */
        if (prev >= 0 && gl.number != prev + 1)
            os << "--\n";

        if (with_name) {
            /* GNU grep uses ':' after the filename for matches and '-' for
             * context, the same as it does for the line number. */
            os << opt_.filename << (gl.is_match ? ':' : '-');
        }

        if (opt_.line_numbers) {
            /* Match lines get "number:", context lines get "number-". */
            os << gl.number << (gl.is_match ? ':' : '-');
        }

        os << gl.text << "\n";
        prev = gl.number;
    }

    return os.str();
}

}  // namespace hati
