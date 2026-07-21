/* Fuzz entry point over the editable RuleSet.
 *
 * The input is read as a little bytecode that drives a RuleSet through a stream
 * of edits and queries: add a pattern, remove a rule by id, or match a rule
 * against a subject.  A RuleSet shares one compiled program between rules whose
 * patterns lower to the same instructions and reclaims programs as rules churn,
 * so this harness is meant to shake out lifetime faults in that shared storage
 * that only appear after a particular interleaving of adds, removes and matches
 * — nothing a single call could reach on its own. */

#include <cstddef>
#include <cstdint>
#include <string>

#include "ruleset.h"

using namespace hati;

namespace {

/* A forward-only cursor over the fuzz input.  Every read is bounded so the
 * harness itself can never walk off the buffer regardless of the bytes. */
struct Cursor {
    const uint8_t *p;
    size_t n;
    size_t i = 0;

    bool done() const { return i >= n; }
    uint8_t byte() { return i < n ? p[i++] : 0; }

    std::string str(size_t cap) {
        size_t len = byte() % (cap + 1);
        std::string s;
        for (size_t k = 0; k < len && i < n; ++k) s.push_back(static_cast<char>(p[i++]));
        return s;
    }
};

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    Cursor cur{data, size};
    RuleSet set;

    int added = 0;      /* number of ids handed out so far */
    int ops = 0;
    while (!cur.done() && ops < 512) {
        ++ops;
        switch (cur.byte() % 4) {
            case 0:
            case 1: {
                /* Add a pattern under a fresh name. */
                std::string pat = cur.str(24);
                std::string name = "r" + std::to_string(added);
                try {
                    set.add(name, pat);
                    ++added;
                } catch (const std::exception &) {
                    /* malformed pattern — leave the set unchanged */
                }
                break;
            }
            case 2: {
                /* Remove a rule by id. */
                if (added > 0) {
                    int id = cur.byte() % added;
                    set.remove(id);
                }
                break;
            }
            case 3:
            default: {
                /* Match a rule against a subject. */
                if (added > 0) {
                    int id = cur.byte() % added;
                    std::string subject = cur.str(64);
                    set.match(id, subject);
                }
                break;
            }
        }
    }

    /* Also exercise the whole-set query on a final subject. */
    if (!cur.done()) {
        std::string subject = cur.str(64);
        set.which(subject);
    }
    return 0;
}
