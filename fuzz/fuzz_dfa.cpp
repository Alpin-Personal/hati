/* Fuzz entry point over the lazy DFA engine.
 *
 * The input is split into a pattern and a subject at the first NUL.  When the
 * compiled pattern is DFA-executable the harness drives the deterministic
 * engine directly (via the DFA engine and the contains() fast path) so the
 * lazy state construction — closures, interning and the transition cache — gets
 * exercised over long, state-heavy inputs. */

#include <cstddef>
#include <cstdint>
#include <string>

#include "dfa.h"
#include "regex.h"

using namespace hati;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    std::string input(reinterpret_cast<const char *>(data), size);
    size_t sep = input.find('\0');
    std::string pattern = (sep == std::string::npos) ? input : input.substr(0, sep);
    std::string subject = (sep == std::string::npos) ? std::string() : input.substr(sep + 1);

    if (pattern.size() > 4096) return 0;

    Regex re;
    try {
        re = Regex::compile(pattern);
    } catch (const std::exception &) {
        return 0;
    }

    re.set_engine(Engine::Dfa);
    Match m;
    re.search(subject, &m);
    re.contains(subject);
    return 0;
}
