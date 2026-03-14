#include "charset.h"

#include <algorithm>
#include <string>

#include "unicode.h"

namespace hati {

void CharSet::add_range(uint32_t lo, uint32_t hi) {
    if (lo > hi) std::swap(lo, hi);
    if (hi > kMaxCp) hi = kMaxCp;
    ranges_.push_back(Range(lo, hi));
    normalized_ = false;
}

void CharSet::add_set(const CharSet &o) {
    for (const Range &r : o.ranges_) ranges_.push_back(r);
    if (!o.ranges_.empty()) normalized_ = false;
}

void CharSet::normalize() {
    if (normalized_) return;
    std::sort(ranges_.begin(), ranges_.end(),
              [](const Range &a, const Range &b) { return a.lo < b.lo; });
    std::vector<Range> out;
    for (const Range &r : ranges_) {
        if (!out.empty() && r.lo <= out.back().hi + 1) {
            if (r.hi > out.back().hi) out.back().hi = r.hi;
        } else {
            out.push_back(r);
        }
    }
    ranges_.swap(out);
    normalized_ = true;
}

void CharSet::negate() {
    normalize();
    std::vector<Range> out;
    uint32_t next = 0;
    for (const Range &r : ranges_) {
        if (r.lo > next) out.push_back(Range(next, r.lo - 1));
        next = r.hi + 1;
        if (next == 0) break;  /* wrapped past kMaxCp */
    }
    if (next <= kMaxCp) out.push_back(Range(next, kMaxCp));
    ranges_.swap(out);
    normalized_ = true;
}

void CharSet::fold_case() {
    normalize();
    /* Collect the folded partners of everything currently in the set, then add
     * them.  We copy the ranges first because add_range mutates the vector. */
    std::vector<Range> seed = ranges_;
    for (const Range &r : seed) {
        for (uint32_t cp = r.lo; cp <= r.hi; cp++) {
            uint32_t other = unicode_simple_fold(cp);
            while (other != cp) {
                add(other);
                other = unicode_simple_fold(other);
            }
            if (r.hi - r.lo > 4096) break;  /* huge ranges already cover cases */
        }
    }
    normalize();
}

bool CharSet::contains(uint32_t cp) const {
    /* contains() may be called on a set that has had ranges appended since the
     * last normalize(); a const binary search needs sorted data, so fall back
     * to a linear scan when the set is dirty. */
    if (normalized_) {
        size_t lo = 0, hi = ranges_.size();
        while (lo < hi) {
            size_t mid = lo + (hi - lo) / 2;
            if (cp < ranges_[mid].lo)
                hi = mid;
            else if (cp > ranges_[mid].hi)
                lo = mid + 1;
            else
                return true;
        }
        return false;
    }
    for (const Range &r : ranges_)
        if (cp >= r.lo && cp <= r.hi) return true;
    return false;
}

bool CharSet::single_byte(unsigned char *out) const {
    if (ranges_.size() != 1) return false;
    if (ranges_[0].lo != ranges_[0].hi) return false;
    if (ranges_[0].lo > 0x7F) return false;
    *out = static_cast<unsigned char>(ranges_[0].lo);
    return true;
}

/* ------------------------------------------------------------------------- */
/* Shorthand classes.                                                        */

CharSet class_digit(bool negate, bool unicode) {
    CharSet s;
    if (unicode) {
        unicode_category("Nd", &s);
    } else {
        s.add_range('0', '9');
    }
    s.normalize();
    if (negate) s.negate();
    return s;
}

CharSet class_word(bool negate, bool unicode) {
    CharSet s;
    s.add_range('a', 'z');
    s.add_range('A', 'Z');
    s.add_range('0', '9');
    s.add('_');
    if (unicode) {
        unicode_category("L", &s);
        unicode_category("Nd", &s);
        unicode_category("Mn", &s);
    }
    s.normalize();
    if (negate) s.negate();
    return s;
}

CharSet class_space(bool negate, bool unicode) {
    CharSet s;
    s.add(' ');
    s.add('\t');
    s.add('\n');
    s.add('\r');
    s.add('\f');
    s.add('\v');
    if (unicode) {
        s.add(0x85);    /* next line     */
        s.add(0xA0);    /* no-break space */
        s.add_range(0x2000, 0x200A);
        s.add(0x2028);
        s.add(0x2029);
        s.add(0x202F);
        s.add(0x205F);
        s.add(0x3000);
    }
    s.normalize();
    if (negate) s.negate();
    return s;
}

CharSet class_dot(bool dotall, bool unicode) {
    CharSet s;
    if (dotall) {
        s.add_range(0, unicode ? CharSet::kMaxCp : 0xFF);
    } else {
        uint32_t top = unicode ? CharSet::kMaxCp : 0xFF;
        s.add_range(0, '\n' - 1);
        s.add_range('\n' + 1, top);
    }
    s.normalize();
    return s;
}

/* The POSIX bracket classes, expressed over ASCII.  These are what
 * [[:alpha:]] and friends expand to. */
static bool posix_class(const std::string &name, CharSet *out) {
    CharSet s;
    if (name == "alpha") {
        s.add_range('a', 'z');
        s.add_range('A', 'Z');
    } else if (name == "digit") {
        s.add_range('0', '9');
    } else if (name == "alnum") {
        s.add_range('a', 'z');
        s.add_range('A', 'Z');
        s.add_range('0', '9');
    } else if (name == "upper") {
        s.add_range('A', 'Z');
    } else if (name == "lower") {
        s.add_range('a', 'z');
    } else if (name == "space") {
        s.add(' ');
        s.add_range('\t', '\r');
    } else if (name == "blank") {
        s.add(' ');
        s.add('\t');
    } else if (name == "punct") {
        s.add_range('!', '/');
        s.add_range(':', '@');
        s.add_range('[', '`');
        s.add_range('{', '~');
    } else if (name == "xdigit") {
        s.add_range('0', '9');
        s.add_range('a', 'f');
        s.add_range('A', 'F');
    } else if (name == "word") {
        s.add_range('a', 'z');
        s.add_range('A', 'Z');
        s.add_range('0', '9');
        s.add('_');
    } else if (name == "cntrl") {
        s.add_range(0, 0x1F);
        s.add(0x7F);
    } else if (name == "print") {
        s.add_range(0x20, 0x7E);
    } else if (name == "graph") {
        s.add_range(0x21, 0x7E);
    } else {
        return false;
    }
    *out = s;
    return true;
}

bool class_by_name(const std::string &name, bool negate, CharSet *out) {
    CharSet s;
    if (!posix_class(name, &s) && !unicode_category(name, &s) &&
        !unicode_script(name, &s))
        return false;
    s.normalize();
    if (negate) s.negate();
    *out = s;
    return true;
}

}  // namespace hati
