#ifndef HATI_REPLACE_H
#define HATI_REPLACE_H

/* Substitution and splitting built on top of Regex.
 *
 * The replacement template understands the common capture references: $0/$&
 * for the whole match, $1..$99 and ${name} for groups, and $$ for a literal
 * dollar.  A back-slash form (\1, \g<name>) is accepted as an alias.  Global
 * replacement collects the matches first and then stitches the output together
 * so the template always sees a stable set of capture positions. */

#include <string>
#include <vector>

#include "regex.h"

namespace hati {

class Substitutor {
public:
    Substitutor(const Regex &re, const std::string &tmpl) : re_(re), tmpl_(tmpl) {}

    /* Replace every non-overlapping match in `text`. */
    std::string replace_all(Span text) const;

    /* Replace only the first match. */
    std::string replace_first(Span text) const;

private:
    /* Expand the template against one match, appending to `out`. */
    void expand(const Match &m, Span text, std::string *out) const;

    const Regex &re_;
    std::string tmpl_;
};

/* Split `text` on matches of `re`, returning the pieces between matches.  A
 * non-negative `limit` caps the number of pieces. */
std::vector<std::string> regex_split(const Regex &re, Span text, int limit = -1);

}  // namespace hati

#endif  // HATI_REPLACE_H
