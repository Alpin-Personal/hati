/* Implementation of the example-string generator.  See generate.h for the
 * design; the short version is that we follow one random path through the
 * instruction program, emitting bytes for the consuming instructions and
 * flipping a coin at every fork, until we reach Match or hit a safety cap. */

#include "generate.h"

#include "charset.h"
#include "common.h"

namespace hati {

namespace {

/* Printable ASCII spans the space through tilde; we prefer emitting from this
 * window whenever a class or range allows it, because a corpus full of control
 * bytes and high code points is harder to read and less useful in tests. */
const uint32_t kPrintLo = 0x20;
const uint32_t kPrintHi = 0x7E;

/* Absolute ceiling on interpreter steps for a single walk.  A pattern with a
 * back-edge could otherwise spin forever; this is the backstop that makes
 * termination unconditional, independent of the softer repeat bias. */
const int kStepCap = 100000;

/* Highest legal Unicode scalar value, mirroring CharSet::kMaxCp.  Anything
 * above this, or inside the UTF-16 surrogate hole, is not a real code point. */
const uint32_t kMaxCp = 0x10FFFF;
const uint32_t kSurrogateLo = 0xD800;
const uint32_t kSurrogateHi = 0xDFFF;
const uint32_t kReplacement = 0xFFFD;

/* Is `cp` a code point we can actually encode as UTF-8?  Surrogates are
 * reserved for UTF-16 and must never appear in well-formed UTF-8. */
bool is_scalar(uint32_t cp) {
    if (cp > kMaxCp) return false;
    if (cp >= kSurrogateLo && cp <= kSurrogateHi) return false;
    return true;
}

}  // namespace

Generator::Generator(const Program &prog, uint64_t seed)
    : prog_(prog), rng_(seed) {}

void Generator::set_max_length(int n) {
    /* A string of zero length is still meaningful (the empty match), but the
     * walk needs at least one byte of headroom to make progress on consuming
     * instructions, so clamp to one and let the accept path handle emptiness. */
    max_length_ = n < 1 ? 1 : n;
}

void Generator::set_max_repeat(int n) {
    /* Zero is a legitimate request — "never prefer a back-edge" — so the only
     * value we reject is a negative one. */
    max_repeat_ = n < 0 ? 0 : n;
}

uint32_t Generator::rand_between(uint32_t lo, uint32_t hi) {
    if (hi <= lo) return lo;
    std::uniform_int_distribution<uint32_t> dist(lo, hi);
    return dist(rng_);
}

bool Generator::coin() {
    /* A single bit from the generator; std::bernoulli_distribution would work
     * too but this keeps the dependency surface small and is just as fair. */
    return (rng_() & 1u) != 0;
}

void Generator::emit_cp(std::string &out, uint32_t cp) const {
    /* Standard UTF-8 encoding.  We hand-roll it rather than pull in the
     * engine's codec so this file depends only on the three headers the
     * interface promises.  Invalid scalars are replaced rather than dropped so
     * the result is always decodable. */
    if (!is_scalar(cp)) cp = kReplacement;

    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

uint32_t Generator::pick_in_range(const Range &r) {
    /* Clamp the range into legal-scalar territory first; classes built by the
     * compiler can technically carry the whole [0, kMaxCp] span, and we never
     * want to hand emit_cp something it will just replace. */
    uint32_t lo = r.lo;
    uint32_t hi = r.hi > kMaxCp ? kMaxCp : r.hi;
    if (hi < lo) return kReplacement;

    /* If the range overlaps printable ASCII, draw from the overlap most of the
     * time.  This keeps examples readable for the overwhelmingly common case of
     * ASCII-oriented patterns while still occasionally exercising the wider
     * range so generated corpora are not artificially narrow. */
    if (lo <= kPrintHi && hi >= kPrintLo) {
        uint32_t plo = lo > kPrintLo ? lo : kPrintLo;
        uint32_t phi = hi < kPrintHi ? hi : kPrintHi;
        /* Roughly seven times out of eight, stay in the printable window. */
        if ((rng_() & 7u) != 0) {
            return rand_between(plo, phi);
        }
    }

    uint32_t cp = rand_between(lo, hi);
    /* Skip over the surrogate hole should the draw land inside it. */
    if (cp >= kSurrogateLo && cp <= kSurrogateHi) {
        cp = kSurrogateHi + 1;
        if (cp > hi) cp = lo;  /* range was entirely surrogates; degrade safely */
    }
    return cp;
}

void Generator::emit_from_class(std::string &out, const CharSet &set) {
    const std::vector<Range> &ranges = set.ranges();
    if (ranges.empty()) {
        /* An empty class matches nothing; there is no representative to emit, so
         * we contribute nothing and let the caller carry on.  A pattern with a
         * truly empty class cannot match anyway. */
        return;
    }

    /* Prefer a range that overlaps printable ASCII when one exists, so the
     * common [a-z]/[0-9] shapes produce letters and digits rather than the
     * first range happening to be something exotic. */
    int printable_idx = -1;
    for (size_t i = 0; i < ranges.size(); ++i) {
        const Range &r = ranges[i];
        if (r.lo <= kPrintHi && r.hi >= kPrintLo) {
            printable_idx = static_cast<int>(i);
            break;
        }
    }

    size_t idx;
    if (printable_idx >= 0 && (rng_() & 7u) != 0) {
        idx = static_cast<size_t>(printable_idx);
    } else {
        idx = rand_between(0, static_cast<uint32_t>(ranges.size() - 1));
    }

    emit_cp(out, pick_in_range(ranges[idx]));
}

std::string Generator::walk() {
    std::string out;

    /* Per-pc count of how many times we have taken a backward branch that lands
     * on that pc.  Once a back-edge has been taken max_repeat_ times we stop
     * preferring it, which nudges unbounded loops toward their exit.  Indexed by
     * program counter; sized to the program so lookups are O(1). */
    std::vector<int> back_hits(prog_.code.empty() ? 0 : prog_.code.size(), 0);

    int pc = prog_.start;
    int steps = 0;

    while (true) {
        /* Two hard guards.  Either an out-of-range pc (malformed program) or an
         * exhausted step budget ends the walk immediately with what we have. */
        if (pc < 0 || pc >= prog_.size()) break;
        if (++steps > kStepCap) break;

        const Inst &in = prog_.code[static_cast<size_t>(pc)];

        switch (in.op) {
            case Op::Match:
                /* Reached an accept — the string so far is a valid example. */
                return out;

            case Op::Byte:
                /* A single literal byte.  Emit it directly; it is already a
                 * byte value in `cp`, not a code point to be encoded. */
                if (static_cast<int>(out.size()) < max_length_) {
                    out.push_back(static_cast<char>(in.cp & 0xFF));
                }
                ++pc;
                break;

            case Op::Uchar:
                /* A literal code point.  Encode as UTF-8; for ASCII this is a
                 * single byte, matching what the byte-oriented engines expect. */
                if (static_cast<int>(out.size()) < max_length_) {
                    emit_cp(out, in.cp);
                }
                ++pc;
                break;

            case Op::Class: {
                /* Draw one representative from classes[x] and emit it. */
                if (static_cast<int>(out.size()) < max_length_) {
                    int ci = in.x;
                    if (ci >= 0 &&
                        ci < static_cast<int>(prog_.classes.size())) {
                        emit_from_class(out, prog_.classes[static_cast<size_t>(ci)]);
                    }
                }
                ++pc;
                break;
            }

            case Op::Any:
                /* "." — any one character.  A printable ASCII byte keeps the
                 * example readable and always encodes as a single byte. */
                if (static_cast<int>(out.size()) < max_length_) {
                    out.push_back(static_cast<char>(rand_between(kPrintLo, kPrintHi)));
                }
                ++pc;
                break;

            case Op::Split: {
                /* The one branch point.  We may prefer either target, but to
                 * guarantee progress we bias away from back-edges (targets at or
                 * before the current pc) once their repeat budget is spent, and
                 * unconditionally once we are near the length cap. */
                int a = in.x;
                int b = in.y;

                bool a_back = a <= pc;
                bool b_back = b <= pc;
                bool near_cap = static_cast<int>(out.size()) >= max_length_;

                /* Decide whether a given target is still an acceptable place to
                 * jump.  A forward target always is.  A back-edge is only
                 * acceptable while we are under the length cap and its own hit
                 * count is below the repeat preference. */
                auto usable = [&](int target, bool is_back) -> bool {
                    if (!is_back) return true;
                    if (near_cap) return false;
                    if (target < 0 || target >= prog_.size()) return false;
                    return back_hits[static_cast<size_t>(target)] < max_repeat_;
                };

                bool a_ok = usable(a, a_back);
                bool b_ok = usable(b, b_back);

                int chosen;
                if (a_ok && b_ok) {
                    /* Both viable — flip a coin, honouring Split's preference
                     * for x only loosely so alternations stay varied. */
                    chosen = coin() ? a : b;
                } else if (a_ok) {
                    chosen = a;
                } else if (b_ok) {
                    chosen = b;
                } else {
                    /* Neither branch is a "good" choice: both are exhausted
                     * back-edges.  Pick the more-forward of the two so we make
                     * progress toward an accept rather than stalling. */
                    chosen = a >= b ? a : b;
                }

                /* Record the hit if we are looping backwards, so repeated passes
                 * over the same loop eventually exhaust the budget. */
                if (chosen <= pc && chosen >= 0 && chosen < prog_.size()) {
                    back_hits[static_cast<size_t>(chosen)]++;
                }
                pc = chosen;
                break;
            }

            case Op::Jmp:
                /* Unconditional branch.  A backward Jmp is a loop back-edge just
                 * like a backward Split target, so it is counted the same way to
                 * keep the step budget honest. */
                if (in.x <= pc && in.x >= 0 && in.x < prog_.size()) {
                    back_hits[static_cast<size_t>(in.x)]++;
                }
                pc = in.x;
                break;

            case Op::Save:
            case Op::Assert:
            case Op::Look:
            case Op::Nop:
                /* Zero-width or bookkeeping instructions.  We do not try to
                 * satisfy assertions or look-arounds — that is the documented
                 * best-effort limitation — so they simply fall through to the
                 * next instruction. */
                ++pc;
                break;

            case Op::Backref:
                /* Emitting text equal to an earlier capture would require
                 * tracking capture spans through the walk; the best-effort
                 * contract lets us emit nothing and move on. */
                ++pc;
                break;

            default:
                /* Unknown opcode: advance rather than loop forever. */
                ++pc;
                break;
        }

        /* A second length backstop: if we have blown well past the cap (which
         * can happen when a single class emits a multi-byte code point right at
         * the boundary) stop rather than keep appending. */
        if (static_cast<int>(out.size()) > max_length_ * 4 + 8) break;
    }

    return out;
}

std::string Generator::one() {
    /* An empty program (no code, or a start pointing nowhere) yields the empty
     * string, which is the only thing such a program could match. */
    if (prog_.code.empty()) return std::string();
    return walk();
}

std::vector<std::string> Generator::many(int n) {
    std::vector<std::string> result;
    if (n <= 0) return result;

    /* Deduplicate as we go.  Because the language may be a single string (or a
     * very small set) we cannot always reach `n`, so we bound the number of
     * attempts: a generous multiple of `n` plus a constant floor.  When the set
     * stops growing we have almost certainly enumerated everything reachable. */
    const int attempt_cap = n * 8 + 32;
    int stagnant = 0;

    for (int attempt = 0; attempt < attempt_cap &&
                          static_cast<int>(result.size()) < n;
         ++attempt) {
        std::string s = one();

        bool seen = false;
        for (size_t i = 0; i < result.size(); ++i) {
            if (result[i] == s) {
                seen = true;
                break;
            }
        }

        if (seen) {
            /* If we have gone a long stretch without a new string, the
             * reachable set is probably exhausted; stop early. */
            if (++stagnant > n * 4 + 16) break;
            continue;
        }

        result.push_back(s);
        stagnant = 0;
    }

    return result;
}

}  // namespace hati
