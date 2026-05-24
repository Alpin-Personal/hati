#include "highlight.h"

#include <string>
#include <vector>

#include "common.h"
#include "match.h"
#include "regex.h"

namespace hati {

namespace {

/* Clamp a raw byte offset into the closed range [0, limit].  The engine
 * reports offsets as ints and an unset group carries -1, so every offset that
 * reaches the renderers is filtered through here before it is used to index
 * the subject.  This is the single choke point that keeps the string builders
 * from ever reading out of bounds. */
size_t clamp_offset(int off, size_t limit) {
    if (off < 0) return 0;
    size_t v = static_cast<size_t>(off);
    return v > limit ? limit : v;
}

/* A half-open byte range [begin, end) into the subject, already clamped so
 * that begin <= end <= subject size.  Used for both matches and groups. */
struct ByteSpan {
    size_t begin;
    size_t end;
};

/* Build a clamped, well-formed ByteSpan from an engine-reported [begin, end)
 * pair.  If the pair is degenerate (end before begin) the range collapses to
 * an empty span at begin so callers never have to special-case it. */
ByteSpan make_range(int begin, int end, size_t size) {
    ByteSpan r;
    r.begin = clamp_offset(begin, size);
    r.end = clamp_offset(end, size);
    if (r.end < r.begin) r.end = r.begin;
    return r;
}

/* The capturing groups of a match, expressed as clamped ranges relative to
 * the start of the whole match.  Group 0 (the overall match) is skipped; only
 * groups that actually participated and that lie within the match are kept.
 * The offsets are made relative so the caller can splice them into a substring
 * of the match without re-deriving absolute positions. */
struct GroupMark {
    size_t begin;  /* offset from the start of the match */
    size_t end;    /* offset from the start of the match */
};

std::vector<GroupMark> collect_group_marks(const Match &m, const ByteSpan &match_range,
                                           size_t size) {
    std::vector<GroupMark> marks;
    for (size_t gi = 1; gi < m.size(); gi++) {
        const Group &g = m.group(gi);
        if (!g.valid()) continue;
        ByteSpan gr = make_range(g.begin, g.end, size);
        /* A group must sit inside its own match; anything that strays outside
         * is dropped rather than trusted. */
        if (gr.begin < match_range.begin || gr.end > match_range.end) continue;
        GroupMark mark;
        mark.begin = gr.begin - match_range.begin;
        mark.end = gr.end - match_range.begin;
        marks.push_back(mark);
    }
    return marks;
}

/* Emit the text of one match with each of its capture groups wrapped in the
 * group markers.  We scan the match substring byte by byte, and at every
 * boundary insert as many group_off codes as there are groups ending here and
 * then as many group_on codes as there are groups beginning here.  Handling
 * the boundaries this way copes with adjacent, nested and repeated group spans
 * without needing them to be sorted or disjoint. */
void append_grouped_match(std::string &out, const std::string &piece,
                          const std::vector<GroupMark> &marks,
                          const HighlightStyle &style) {
    const size_t n = piece.size();
    for (size_t pos = 0; pos <= n; pos++) {
        /* Close every group that ends at this position first, so a group that
         * ends exactly where another begins nests cleanly. */
        for (const GroupMark &mk : marks) {
            if (mk.end == pos) out += style.group_off;
        }
        for (const GroupMark &mk : marks) {
            /* An empty group (begin == end) would otherwise emit on then off
             * across two passes; opening it here after the closes above keeps
             * the ordering sane. */
            if (mk.begin == pos && mk.begin != mk.end) out += style.group_on;
        }
        if (pos < n) out += piece[pos];
    }
}

}  // namespace

std::string highlight_all(const Regex &re, Span text, const HighlightStyle &style) {
    std::string out;
    const size_t size = text.size;

    std::vector<Match> matches = re.find_all(text);

    /* Copy the subject through, and at each match boundary splice in the
     * colour codes.  `cursor` tracks how far of the subject we have already
     * emitted so the gaps between matches are copied verbatim exactly once. */
    size_t cursor = 0;
    for (const Match &m : matches) {
        if (!m.matched) continue;
        ByteSpan r = make_range(m.begin(), m.end(), size);

        /* Guard against an out-of-order or overlapping match: never rewind the
         * cursor, and never re-emit text we have already written. */
        if (r.begin < cursor) r.begin = cursor;
        if (r.end < r.begin) r.end = r.begin;

        /* Verbatim run leading up to the match. */
        if (r.begin > cursor) out.append(text.data + cursor, r.begin - cursor);

        out += style.match_on;

        const size_t match_len = r.end - r.begin;
        std::string piece(text.data + r.begin, match_len);

        if (style.color_groups && m.size() > 1) {
            std::vector<GroupMark> marks = collect_group_marks(m, r, size);
            append_grouped_match(out, piece, marks, style);
        } else {
            out += piece;
        }

        out += style.match_off;
        cursor = r.end;
    }

    /* Whatever trails the final match. */
    if (cursor < size) out.append(text.data + cursor, size - cursor);
    return out;
}

std::string underline_matches(const Regex &re, Span text) {
    const size_t size = text.size;

    /* The first line is the subject as given. */
    std::string first(text.data, size);

    /* The second line starts as all spaces, one column per subject byte, and
     * gets carets and tildes painted in over the matched ranges. */
    std::string marks(size, ' ');

    std::vector<Match> matches = re.find_all(text);
    for (const Match &m : matches) {
        if (!m.matched) continue;
        ByteSpan r = make_range(m.begin(), m.end(), size);
        if (r.end <= r.begin) {
            /* A zero-width match has no columns to underline; still mark its
             * anchor column with a caret when there is a byte there to point
             * at, so empty matches are not silently invisible. */
            if (r.begin < size) marks[r.begin] = '^';
            continue;
        }
        for (size_t i = r.begin; i < r.end; i++) {
            marks[i] = (i == r.begin) ? '^' : '~';
        }
    }

    std::string out;
    out.reserve(first.size() + marks.size() + 1);
    out += first;
    out += '\n';
    out += marks;
    return out;
}

int count_matches(const Regex &re, Span text) {
    std::vector<Match> matches = re.find_all(text);
    int n = 0;
    for (const Match &m : matches) {
        if (m.matched) n++;
    }
    return n;
}

}  // namespace hati
