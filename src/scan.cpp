#include "scan.h"

#include <iterator>
#include <utility>

/* Implementation notes.
 *
 * The one subtle part of a Regex-backed lexer is anchoring.  We want, at a
 * given byte `pos`, the longest match whose match *starts* at `pos` — not the
 * leftmost match somewhere to the right.  hati's search_from(text, pos) finds
 * the leftmost match at or after `pos`, which is close but not the same: if a
 * rule cannot match at `pos` but can two bytes later, search_from happily
 * reports that later match.  The `\A` anchor would pin a match to offset 0 of
 * the subject, which is wrong for every position past the start.
 *
 * So we anchor by inspection instead: run search_from(text, pos, &m) and
 * accept the result only when m.begin() == pos.  A rule that could only match
 * later is thereby rejected, which is exactly the "starts here or not at all"
 * semantics a tokenizer needs.  This costs a little — a rule that fails at
 * `pos` may still scan ahead internally — but it keeps the rule patterns
 * completely ordinary, with no anchor bytes the caller has to reason about.
 *
 * Every offset the scanner hands out is a byte offset into the caller's Span.
 * We never copy the subject; Token::text is the only place bytes are duplicated
 * and that happens only for the exact window a token covers.  The Span is not
 * owned, so a Scanner run borrows the caller's storage for the duration of the
 * call and nothing more.
 */

namespace hati {

void Scanner::rule(const std::string &name, const std::string &pattern, unsigned flags) {
    Rule r;
    r.name = name;
    r.re = Regex::compile(pattern, flags);
    r.skip = false;
    rules_.push_back(std::move(r));
}

void Scanner::skip(const std::string &pattern, unsigned flags) {
    Rule r;
    r.name = std::string();  /* skipped rules never surface a name */
    r.re = Regex::compile(pattern, flags);
    r.skip = true;
    rules_.push_back(std::move(r));
}

size_t Scanner::rule_count() const {
    return rules_.size();
}

/* Pick the winning rule at `pos`.
 *
 * "Winning" means: among every rule whose pattern matches starting exactly at
 * `pos` and consumes at least one byte, the one with the greatest end offset;
 * ties are resolved in favour of the earlier-registered rule.  Because we only
 * replace the current best when a later rule ends strictly further along, the
 * first rule to reach a given end keeps the win, which gives registration
 * order its tie-breaking role for free.
 *
 * Empty (zero-width) matches are deliberately ignored here.  A rule that can
 * match the empty string would otherwise "win" with end == pos and stall the
 * scan; treating it as no match lets the caller fall through to its one-byte
 * advance and guarantees forward progress. */
int Scanner::best_at(Span text, int pos, int *end) const {
    int best_rule = -1;
    int best_end = pos;  /* invariant: a real win pushes this strictly past pos */

    for (size_t i = 0; i < rules_.size(); i++) {
        Match m;
        if (!rules_[i].re.search_from(text, pos, &m))
            continue;
        if (!m.matched)
            continue;
        /* Reject matches that begin somewhere to the right of `pos`; we only
         * want tokens anchored at the current position. */
        if (m.begin() != pos)
            continue;

        int e = m.end();
        /* Skip zero-width and (defensively) malformed spans. */
        if (e <= pos)
            continue;

        /* Strictly-greater keeps the earliest rule on a tie. */
        if (e > best_end) {
            best_end = e;
            best_rule = static_cast<int>(i);
        }
    }

    if (best_rule >= 0 && end != nullptr)
        *end = best_end;
    return best_rule;
}

std::vector<Token> Scanner::scan(Span text) const {
    std::vector<Token> out;
    const int n = static_cast<int>(text.size);
    int pos = 0;

    while (pos < n) {
        int end = pos;
        int which = best_at(text, pos, &end);

        if (which < 0) {
            /* No rule consumed anything here.  Emit a one-byte error token so
             * callers can see where recovery happened, then step over the byte
             * to keep the scan moving. */
            Token t;
            t.name = "error";
            t.text.assign(text.data + pos, 1);
            t.begin = pos;
            t.end = pos + 1;
            out.push_back(std::move(t));
            pos += 1;
            continue;
        }

        const Rule &r = rules_[static_cast<size_t>(which)];
        if (!r.skip) {
            Token t;
            t.name = r.name;
            t.text.assign(text.data + pos, static_cast<size_t>(end - pos));
            t.begin = pos;
            t.end = end;
            out.push_back(std::move(t));
        }
        /* best_at only ever reports end > pos, so this always advances. */
        pos = end;
    }

    return out;
}

bool Scanner::scan_strict(Span text, std::vector<Token> *out, int *bad) const {
    const int n = static_cast<int>(text.size);
    int pos = 0;

    /* Collect into a local buffer so a failure partway through leaves the
     * caller's vector untouched. */
    std::vector<Token> buf;

    while (pos < n) {
        int end = pos;
        int which = best_at(text, pos, &end);

        if (which < 0) {
            if (bad != nullptr)
                *bad = pos;
            return false;
        }

        const Rule &r = rules_[static_cast<size_t>(which)];
        if (!r.skip) {
            Token t;
            t.name = r.name;
            t.text.assign(text.data + pos, static_cast<size_t>(end - pos));
            t.begin = pos;
            t.end = end;
            buf.push_back(std::move(t));
        }
        pos = end;
    }

    if (out != nullptr) {
        out->insert(out->end(),
                    std::make_move_iterator(buf.begin()),
                    std::make_move_iterator(buf.end()));
    }
    return true;
}

}  // namespace hati
