#ifndef HATI_CHARSET_H
#define HATI_CHARSET_H

/* A character class is a set of code points stored as a sorted, disjoint list
 * of inclusive ranges.  Bracket expressions, shorthand escapes (\d, \w, \s and
 * their negations), Unicode property queries and the dot metacharacter all
 * lower to this representation before compilation, so the matcher only ever
 * has to answer a single question: "is this code point in the set?"
 *
 * Ranges are kept normalised — sorted by low endpoint and non-overlapping —
 * which lets membership tests run as a binary search and lets set algebra
 * (union, negation, intersection) stay linear. */

#include <cstdint>
#include <string>
#include <vector>

namespace hati {

struct Range {
    uint32_t lo;
    uint32_t hi;  /* inclusive */
    Range() : lo(0), hi(0) {}
    Range(uint32_t l, uint32_t h) : lo(l), hi(h) {}
};

class CharSet {
public:
    static const uint32_t kMaxCp = 0x10FFFF;

    CharSet() = default;

    /* Add a single code point or an inclusive range.  The set is re-normalised
     * lazily; call normalize() (or any query) to fold overlaps. */
    void add(uint32_t cp) { add_range(cp, cp); }
    void add_range(uint32_t lo, uint32_t hi);
    void add_set(const CharSet &o);

    /* Fold the accumulated ranges into sorted, disjoint form. */
    void normalize();

    /* Replace the set with its complement over [0, kMaxCp]. */
    void negate();

    /* Case-fold the set so that both cases of every ASCII letter are present.
     * Full Unicode folding is applied for the code points hati knows about. */
    void fold_case();

    bool contains(uint32_t cp) const;
    bool empty() const { return ranges_.empty(); }
    size_t range_count() const { return ranges_.size(); }
    const std::vector<Range> &ranges() const { return ranges_; }

    /* True when the set is a single contiguous ASCII byte, useful for the
     * compiler's literal fast path. */
    bool single_byte(unsigned char *out) const;

private:
    std::vector<Range> ranges_;
    bool normalized_ = true;
};

/* Builders for the common shorthand classes.  `unicode` selects the wider
 * Unicode definition where one exists. */
CharSet class_digit(bool negate, bool unicode);
CharSet class_word(bool negate, bool unicode);
CharSet class_space(bool negate, bool unicode);
CharSet class_dot(bool dotall, bool unicode);

/* Look up a Unicode general-category or script class by name (e.g. "L", "Nd",
 * "Greek").  Returns false if the name is unknown. */
bool class_by_name(const std::string &name, bool negate, CharSet *out);

}  // namespace hati

#endif  // HATI_CHARSET_H
