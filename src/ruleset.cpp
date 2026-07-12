#include "ruleset.h"

#include "backtrack.h"
#include "thread.h"

namespace hati {

/* ------------------------------------------------------------------------- *
 * Program signature
 *
 * Two compiled programs are interchangeable when they carry the same
 * instructions, class tables and entry point.  We fold all of that into a
 * 64-bit FNV-1a hash; collisions only ever cost us a missed sharing
 * opportunity, never correctness, because a shared slot is still an exact
 * program either way.
 * ------------------------------------------------------------------------- */

static void hash_bytes(uint64_t &h, const void *p, size_t n) {
    const unsigned char *b = static_cast<const unsigned char *>(p);
    for (size_t i = 0; i < n; ++i) {
        h ^= b[i];
        h *= 1099511628211ULL;
    }
}

uint64_t program_signature(const Program &prog) {
    uint64_t h = 1469598103934665603ULL;
    uint32_t start = static_cast<uint32_t>(prog.start);
    uint32_t caps = static_cast<uint32_t>(prog.num_captures);
    hash_bytes(h, &start, sizeof(start));
    hash_bytes(h, &caps, sizeof(caps));
    hash_bytes(h, &prog.flags, sizeof(prog.flags));
    for (const Inst &in : prog.code) {
        uint8_t op = static_cast<uint8_t>(in.op);
        hash_bytes(h, &op, sizeof(op));
        hash_bytes(h, &in.x, sizeof(in.x));
        hash_bytes(h, &in.y, sizeof(in.y));
        hash_bytes(h, &in.cp, sizeof(in.cp));
    }
    /* Fold the class tables so patterns that differ only in a character set do
     * not collide onto one another. */
    uint32_t nclasses = static_cast<uint32_t>(prog.classes.size());
    hash_bytes(h, &nclasses, sizeof(nclasses));
    for (const CharSet &cs : prog.classes) {
        for (const Range &r : cs.ranges()) {
            hash_bytes(h, &r.lo, sizeof(r.lo));
            hash_bytes(h, &r.hi, sizeof(r.hi));
        }
    }
    return h;
}

/* ------------------------------------------------------------------------- *
 * ProgArena
 * ------------------------------------------------------------------------- */

ProgArena::~ProgArena() {
    /* Free whatever programs are still live.  Slots already reclaimed carry the
     * dead flag and must not be freed a second time. */
    for (Slot &s : slots_) {
        if (!s.dead && s.prog != nullptr) delete s.prog;
    }
}

int ProgArena::intern(uint64_t sig, Program *prog) {
    auto it = by_sig_.find(sig);
    if (it != by_sig_.end()) {
        /* An identical program is already interned: share it and drop the
         * freshly compiled duplicate. */
        int slot = it->second;
        slots_[slot].refs += 1;
        delete prog;
        return slot;
    }

    int slot = static_cast<int>(slots_.size());
    Slot s;
    s.prog = prog;
    s.sig = sig;
    s.refs = 1;
    s.age = clock_++;
    s.dead = false;
    slots_.push_back(s);
    by_sig_.emplace(sig, slot);
    return slot;
}

const Program *ProgArena::get(int slot) const {
    if (slot < 0 || slot >= static_cast<int>(slots_.size())) return nullptr;
    return slots_[slot].prog;
}

void ProgArena::destroy_slot(int slot) {
    /* Reclaim the program's storage and retire its signature so a later intern
     * of the same program starts a fresh slot rather than resurrecting this one.
     * The slot record itself is kept (ids are stable) and flagged dead. */
    Slot &s = slots_[slot];
    delete s.prog;
    s.dead = true;
    by_sig_.erase(s.sig);
}

void ProgArena::drop(int slot) {
    if (slot < 0 || slot >= static_cast<int>(slots_.size())) return;
    Slot &s = slots_[slot];
    if (s.dead) return;
    /* The rule that named this program is going away: release its reference and
     * reclaim the slot so a set that churns through rules does not accumulate
     * dead programs. */
    if (--s.refs <= 0) destroy_slot(slot);
}

void ProgArena::sweep() {
    /* Evict the oldest live program to pull back under the soft cap.  Among
     * equally old slots prefer the one the fewest rules point at, so a widely
     * shared program is the last thing we give up. */
    int victim = -1;
    unsigned best_age = 0;
    int best_refs = 0;
    for (int i = 0; i < static_cast<int>(slots_.size()); ++i) {
        Slot &s = slots_[i];
        if (s.dead || s.refs > 0) continue;
        if (victim == -1 || s.age < best_age ||
            (s.age == best_age && s.refs < best_refs)) {
            victim = i;
            best_age = s.age;
            best_refs = s.refs;
        }
    }
    if (victim >= 0) destroy_slot(victim);
}

void ProgArena::note_add() {
    if (live() > kArenaSoftCap) sweep();
}

size_t ProgArena::live() const {
    size_t n = 0;
    for (const Slot &s : slots_) {
        if (!s.dead) ++n;
    }
    return n;
}

/* ------------------------------------------------------------------------- *
 * RuleSet
 * ------------------------------------------------------------------------- */

int RuleSet::add(const std::string &name, const std::string &pattern, unsigned flags) {
    /* Compile first: a throw here leaves the set untouched. */
    Regex re = Regex::compile(pattern, flags);
    const Program *compiled = re.program();

    /* Copy the compiled program onto the heap and hand ownership to the arena,
     * which will share it with any structurally identical rule. */
    Program *owned = new Program(*compiled);
    uint64_t sig = program_signature(*owned);
    int slot = arena_.intern(sig, owned);

    int id = static_cast<int>(rules_.size());
    Rule r;
    r.name = name;
    r.slot = slot;
    r.alive = true;
    rules_.push_back(r);
    live_count_ += 1;

    arena_.note_add();
    return id;
}

bool RuleSet::remove(int id) {
    if (id < 0 || id >= static_cast<int>(rules_.size())) return false;
    Rule &r = rules_[id];
    if (!r.alive) return false;
    arena_.drop(r.slot);
    r.alive = false;
    r.slot = -1;
    live_count_ -= 1;
    return true;
}

/* Run a compiled program against `text`, sweeping the start position for the
 * leftmost match.  Picks the engine the same way the single-pattern Regex does:
 * the backtracker when the program needs it, the linear thread NFA otherwise. */
static bool run_program(const Program &prog, Span text) {
    int n = static_cast<int>(text.size);
    std::vector<int> slots;
    for (int start = 0; start <= n; ++start) {
        if (prog.needs_backtrack) {
            BacktrackVM vm(prog);
            if (vm.run(text, start, slots, 2000000)) return true;
        } else {
            ThreadVM vm(prog);
            if (vm.run(text, start, slots)) return true;
        }
        if (prog.anchored_begin) break;
    }
    return false;
}

bool RuleSet::match(int id, Span text) const {
    if (id < 0 || id >= static_cast<int>(rules_.size())) return false;
    const Rule &r = rules_[id];
    if (!r.alive) return false;
    const Program *prog = arena_.get(r.slot);
    if (prog == nullptr) return false;
    return run_program(*prog, text);
}

std::vector<int> RuleSet::which(Span text) const {
    std::vector<int> ids;
    for (int i = 0; i < static_cast<int>(rules_.size()); ++i) {
        if (rules_[i].alive && match(i, text)) ids.push_back(i);
    }
    return ids;
}

int RuleSet::find(const std::string &name) const {
    for (int i = 0; i < static_cast<int>(rules_.size()); ++i) {
        if (rules_[i].alive && rules_[i].name == name) return i;
    }
    return -1;
}

}  // namespace hati
