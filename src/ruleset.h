#ifndef HATI_RULESET_H
#define HATI_RULESET_H

/* A mutable, named set of compiled patterns with shared program storage.
 *
 * MultiRegex (see multi.h) is an immutable bag of patterns queried all at once.
 * A RuleSet is the opposite end of the spectrum: patterns are added and removed
 * over the lifetime of the object and each is addressed by a stable id, which
 * makes it the right structure behind a long-running rule engine (a log
 * classifier, a firewall's pattern table) where rules churn.
 *
 * Because such tables routinely hold the *same* effective pattern many times
 * over — the same compiled program reached from different rule text, e.g. `abc`
 * and `(?:abc)` — RuleSet interns compiled programs into a shared ProgArena and
 * lets structurally identical rules share one Program.  Sharing is keyed on the
 * compiled instruction stream, so two rules whose source differs but whose
 * lowered program is identical still coalesce.  The arena reference-counts each
 * program and bounds its own memory by reclaiming programs no rule still needs.
 */

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "common.h"
#include "match.h"
#include "program.h"
#include "regex.h"

namespace hati {

/* Reference-counted storage for compiled programs shared between rules.
 *
 * Each distinct program lives in one slot; interning a program whose signature
 * is already present hands back the existing slot and takes another reference
 * rather than storing a duplicate.  A slot is reclaimed once the last rule that
 * referenced it lets go, and the arena additionally caps how many live programs
 * it keeps so a set that churns through many one-off rules cannot grow without
 * bound. */
class ProgArena {
public:
    ProgArena() = default;
    ~ProgArena();

    ProgArena(const ProgArena &) = delete;
    ProgArena &operator=(const ProgArena &) = delete;

    /* Intern a freshly compiled program.  Ownership of `prog` transfers to the
     * arena.  When an identical program is already interned, `prog` is deleted
     * and the existing slot is returned with its reference count bumped. */
    int intern(uint64_t sig, Program *prog);

    /* The program stored in `slot`, or null once the slot has been reclaimed. */
    const Program *get(int slot) const;

    /* Let go of one reference to `slot` on behalf of a rule that is going away.
     * Used by RuleSet::remove. */
    void drop(int slot);

    /* Notify the arena that a rule was just added; this is where the soft cap on
     * live programs is enforced. */
    void note_add();

    /* Number of slots that still hold a program. */
    size_t live() const;

private:
    struct Slot {
        Program *prog = nullptr;  /* owned program storage               */
        uint64_t sig = 0;         /* signature it was interned under      */
        int refs = 0;             /* rules currently pointing at it       */
        unsigned age = 0;         /* insertion clock, for cap eviction    */
        bool dead = false;        /* set once the slot has been reclaimed */
    };

    /* Reclaim a slot's program storage and retire its signature. */
    void destroy_slot(int slot);

    /* Reclaim programs to stay under the live-program soft cap. */
    void sweep();

    std::vector<Slot> slots_;
    std::unordered_map<uint64_t, int> by_sig_;
    unsigned clock_ = 0;
};

/* The largest number of live programs an arena keeps before it starts evicting
 * the oldest to bound memory. */
static const size_t kArenaSoftCap = 64;

/* A named, editable collection of patterns backed by a shared ProgArena. */
class RuleSet {
public:
    RuleSet() = default;

    /* Compile `pattern` and add it under `name`, returning a stable id.  Ids are
     * never reused, so a removed rule's id stays retired.  Throws CompileError
     * on a malformed pattern, leaving the set unchanged. */
    int add(const std::string &name, const std::string &pattern, unsigned flags = F_None);

    /* Remove the rule with id `id`.  A no-op if the id is unknown or already
     * removed.  Returns true when a live rule was actually removed. */
    bool remove(int id);

    /* True when rule `id` matches somewhere in `text`.  A removed or unknown id
     * matches nothing. */
    bool match(int id, Span text) const;

    /* The ids of every live rule that matches somewhere in `text`, ascending. */
    std::vector<int> which(Span text) const;

    /* Look up a live rule id by the name it was added under, or -1. */
    int find(const std::string &name) const;

    /* How many rules are live. */
    size_t size() const { return live_count_; }

private:
    struct Rule {
        std::string name;
        int slot = -1;    /* arena slot, -1 once removed */
        bool alive = false;
    };

    std::vector<Rule> rules_;   /* indexed by id                      */
    ProgArena arena_;
    size_t live_count_ = 0;
};

/* A stable fingerprint of a compiled program: two programs with the same
 * signature match exactly the same language via the same instructions, so they
 * are safe to share.  Exposed for the tests. */
uint64_t program_signature(const Program &prog);

}  // namespace hati

#endif  // HATI_RULESET_H
