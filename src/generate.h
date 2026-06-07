#ifndef HATI_GENERATE_H
#define HATI_GENERATE_H

/* Producing strings that a compiled pattern accepts.
 *
 * Matching answers "does this text fit the pattern?"; generation answers the
 * reverse — "what text would fit?".  The Generator walks a compiled Program the
 * same way the NFA engines do, but instead of consuming input it emits it: a
 * Byte instruction contributes its byte, a Class instruction contributes some
 * code point drawn from the class, and the two-way Split is resolved by a coin
 * flip rather than by exploring both branches.  Following a single random path
 * from the start instruction to a Match therefore yields one string the pattern
 * would have matched.
 *
 * The walk is best-effort.  Zero-width assertions (^, $, \b) and look-arounds
 * are skipped rather than satisfied, and back-references emit nothing, so a
 * generated string is not guaranteed to match every pathological pattern; for
 * the common shapes — literals, classes, alternations and bounded or unbounded
 * repetition — it does.  The intended uses are seeding a fuzz corpus, building
 * self-checking tests, and illustrating a pattern in documentation.
 *
 * Everything is deterministic: given the same Program and seed the same
 * sequence of strings comes out, which keeps generated test fixtures stable.
 * Termination is guaranteed by two caps — a ceiling on emitted bytes and a
 * ceiling on interpreter steps — so even a pattern with an unbounded loop
 * (a* , (ab)+) always returns. */

#include <random>
#include <string>
#include <vector>

#include "program.h"

namespace hati {

class Generator {
public:
    /* Bind a generator to a program.  The program is borrowed, not copied, and
     * must outlive the generator.  The seed fixes the random sequence; the
     * default is an arbitrary non-zero constant so a freshly constructed
     * generator is already reproducible without the caller choosing one. */
    explicit Generator(const Program &prog,
                       uint64_t seed = 0x9E3779B97F4A7C15ULL);

    /* Produce one string the pattern accepts (best-effort).  Bounded so that
     * unbounded loops terminate: the walk stops once either the byte budget or
     * the step budget is exhausted, returning whatever has been emitted. */
    std::string one();

    /* Produce up to `n` distinct example strings.  Duplicates are dropped, so
     * fewer than `n` may come back when the pattern's language is small (or
     * effectively a single string).  A bounded number of extra attempts is made
     * to reach `n` before giving up. */
    std::vector<std::string> many(int n);

    /* Ceiling on the number of bytes a single generated string may contain.
     * Once reached the walk heads for the nearest accept.  Values below one are
     * clamped to one.  Default: 64. */
    void set_max_length(int n);

    /* Preferred ceiling on how many times any one back-edge (a Split or Jmp
     * that loops backwards) is taken before the walk stops preferring the
     * looping branch.  This is a bias, not a hard limit — the byte and step
     * caps are what actually guarantee termination.  Default: 4. */
    void set_max_repeat(int n);

private:
    /* Append the UTF-8 encoding of `cp` to `out`.  Kept local to this
     * translation unit so generation has no dependency on the engine's own
     * codec.  Surrogates and out-of-range values fall back to the replacement
     * character so the output is always valid UTF-8. */
    void emit_cp(std::string &out, uint32_t cp) const;

    /* Emit one code point drawn from a character class, preferring a printable
     * ASCII representative when the class admits one so examples stay legible. */
    void emit_from_class(std::string &out, const CharSet &set);

    /* Choose a code point inside a single range, biased toward printable ASCII
     * when the range overlaps it. */
    uint32_t pick_in_range(const Range &r);

    /* The core walk: interpret the program from `start` and return the string
     * emitted before reaching Match or running out of budget. */
    std::string walk();

    /* Uniform integer in [lo, hi] inclusive using the engine's generator. */
    uint32_t rand_between(uint32_t lo, uint32_t hi);

    /* Fair coin. */
    bool coin();

    const Program &prog_;
    std::mt19937_64 rng_;

    int max_length_ = 64;
    int max_repeat_ = 4;
};

}  // namespace hati

#endif  // HATI_GENERATE_H
