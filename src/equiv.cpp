#include "equiv.h"

#include <string>
#include <vector>

#include "common.h"
#include "match.h"
#include "regex.h"

/* Bounded equivalence / containment checker.
 *
 * The heavy lifting is one small enumerator: given an alphabet and a maximum
 * length it walks every string of length 0..max_len in odometer order and hands
 * each to a caller-supplied test.  Both public entry points are thin wrappers
 * that compile the two patterns, build the alphabet, and stop at the first
 * string the test rejects.  Nothing here allocates a fixed-size buffer sized
 * from the input, so a long pattern or a wide alphabet can only make the search
 * slower, never unsafe. */

namespace hati {

namespace {

/* Hard ceiling on how many candidate strings we are willing to feed through the
 * two patterns.  A modest alphabet with a length bound of six is comfortably
 * under this, but a wide alphabet raised to a high bound grows explosively, and
 * without a cap the "bounded" check would not actually be bounded.  When the cap
 * is hit the enumeration simply stops and reports what it managed to cover. */
const long kMaxStrings = 200000;

/* True for the bytes we treat as ordinary literals worth sampling: ASCII
 * letters and digits.  Punctuation and the regex metacharacters are left out on
 * purpose — feeding '(' or '*' into the alphabet rarely exercises anything the
 * literal letters do not, and it muddies the derived alphabet. */
bool is_literal_byte(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9');
}

/* Append `c` to `out` unless it is already present.  The alphabets involved are
 * tiny, so a linear membership scan is cheaper than standing up a set. */
void push_unique(std::string &out, char c) {
    for (char have : out) {
        if (have == c) return;
    }
    out.push_back(c);
}

/* Work out which alphabet to enumerate over.
 *
 * A non-empty caller-supplied alphabet wins outright, save for de-duplicating
 * it so the odometer does not test the same string twice.  Otherwise we scan
 * both patterns for literal letters and digits and collect them in order of
 * first appearance, then guarantee a handful of common symbols are present so
 * that a pattern made entirely of classes and quantifiers (say "\\d+" or ".*")
 * still has something concrete to match against. */
std::string derive_alphabet(const std::string &a, const std::string &b,
                            const std::string &supplied) {
    std::string alpha;
    if (!supplied.empty()) {
        for (char c : supplied) push_unique(alpha, c);
        return alpha;
    }

    for (char c : a) {
        if (is_literal_byte(static_cast<unsigned char>(c))) push_unique(alpha, c);
    }
    for (char c : b) {
        if (is_literal_byte(static_cast<unsigned char>(c))) push_unique(alpha, c);
    }

    /* A few staples so metacharacter-only patterns are still probed, and so an
     * empty scan never leaves us with nothing to enumerate. */
    push_unique(alpha, 'a');
    push_unique(alpha, 'b');
    push_unique(alpha, '0');
    push_unique(alpha, ' ');
    return alpha;
}

/* Advance an odometer of digits in the given base, least-significant digit last.
 * Returns false once the counter wraps past its highest value, which is how the
 * caller learns it has seen every string of this length. */
bool advance(std::vector<int> &digits, int base) {
    for (size_t i = digits.size(); i-- > 0;) {
        if (++digits[i] < base) return true;
        digits[i] = 0;
    }
    return false;
}

/* Materialise the string an odometer currently points at. */
std::string render(const std::vector<int> &digits, const std::string &alphabet) {
    std::string s;
    s.reserve(digits.size());
    for (int d : digits) s.push_back(alphabet[static_cast<size_t>(d)]);
    return s;
}

/* Outcome of scanning one string with both patterns, from A's point of view. */
enum class Verdict {
    Same,       /* both patterns agree (both match or both reject)   */
    OnlyA,      /* A matched, B did not                              */
    OnlyB,      /* B matched, A did not                              */
};

Verdict classify(const Regex &ra, const Regex &rb, const std::string &s) {
    Span span(s);
    bool ma = ra.match(span);
    bool mb = rb.match(span);
    if (ma == mb) return Verdict::Same;
    return ma ? Verdict::OnlyA : Verdict::OnlyB;
}

/* The shared enumeration loop.
 *
 * Walks every string of length 0..max_len over `alphabet`, classifying each with
 * both patterns and counting the work in `tested`.  `stop_on_a` and `stop_on_b`
 * select which disagreements end the search: equivalence stops on either, while
 * containment only cares about strings A accepts that B rejects.  On a stop the
 * offending string lands in `out_witness`, `out_in_a` records the direction, and
 * the function returns true.  Returning false means the whole bound (or the
 * global cap) was exhausted without a qualifying difference. */
bool enumerate(const Regex &ra, const Regex &rb, int max_len,
               const std::string &alphabet, bool stop_on_a, bool stop_on_b,
               std::string &out_witness, bool &out_in_a, long &tested) {
    tested = 0;
    if (max_len < 0) return false;

    const int base = static_cast<int>(alphabet.size());
    /* derive_alphabet never returns empty, but a caller passing an explicit
     * empty-after-dedup alphabet would; guard so `base == 0` cannot divide the
     * loop by zero or index an empty string. */
    if (base == 0) return false;

    for (int len = 0; len <= max_len; ++len) {
        std::vector<int> digits(static_cast<size_t>(len), 0);
        /* Each length is its own odometer sweep.  A zero-length sweep still runs
         * exactly once — the empty string — before `advance` reports the wrap. */
        for (;;) {
            if (tested >= kMaxStrings) return false;

            std::string s = render(digits, alphabet);
            ++tested;

            Verdict v = classify(ra, rb, s);
            if ((v == Verdict::OnlyA && stop_on_a) ||
                (v == Verdict::OnlyB && stop_on_b)) {
                out_witness = s;
                out_in_a = (v == Verdict::OnlyA);
                return true;
            }

            if (!advance(digits, base)) break;
        }
    }
    return false;
}

/* Compile a pattern for whole-string matching, translating any failure into a
 * false return rather than a thrown exception so the callers can treat an
 * un-compilable pattern as simply "not comparable". */
bool try_compile(const std::string &pattern, Regex &out) {
    try {
        out = Regex::compile(pattern);
    } catch (...) {
        return false;
    }
    return out.ok();
}

}  // namespace

EquivResult equivalent(const std::string &a, const std::string &b, int max_len,
                       const std::string &alphabet) {
    EquivResult result;

    Regex ra;
    Regex rb;
    if (!try_compile(a, ra) || !try_compile(b, rb)) {
        /* One of the patterns is malformed; there is nothing meaningful to
         * compare, so report a non-equivalence with no concrete witness. */
        result.equivalent = false;
        return result;
    }

    std::string alpha = derive_alphabet(a, b, alphabet);

    std::string witness;
    bool in_a = false;
    long tested = 0;
    bool found = enumerate(ra, rb, max_len, alpha, /*stop_on_a=*/true,
                           /*stop_on_b=*/true, witness, in_a, tested);

    result.strings_tested = tested;
    if (found) {
        result.equivalent = false;
        result.witness_found = true;
        result.witness = witness;
        result.witness_in_a = in_a;
    } else {
        /* No difference surfaced within everything we tested.  This is the
         * "equivalent within the bound" verdict: exact only if the sweep truly
         * covered the whole bound rather than tripping the cap. */
        result.equivalent = true;
    }
    return result;
}

bool subset_of(const std::string &a, const std::string &b, int max_len,
               const std::string &alphabet) {
    Regex ra;
    Regex rb;
    if (!try_compile(a, ra) || !try_compile(b, rb)) return false;

    std::string alpha = derive_alphabet(a, b, alphabet);

    std::string witness;
    bool in_a = false;
    long tested = 0;
    /* Containment only fails on a string A accepts and B rejects; a string B
     * accepts and A rejects is perfectly fine for A ⊆ B. */
    bool violated = enumerate(ra, rb, max_len, alpha, /*stop_on_a=*/true,
                              /*stop_on_b=*/false, witness, in_a, tested);
    return !violated;
}

}  // namespace hati
