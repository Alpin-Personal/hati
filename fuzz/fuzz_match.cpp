/* Fuzz entry point over compile + search.
 *
 * The input is split into a pattern and a subject at the first NUL byte; if
 * there is no NUL the whole input is the pattern and the subject is empty.  We
 * compile the pattern (swallowing the expected CompileError for malformed
 * input) and then exercise every engine and the whole-string, search and
 * find-all verbs against the subject.  The point is to shake out memory-safety
 * faults in the parser, compiler and the backtracking / NFA engines, so the
 * harness never checks *what* matched, only that nothing corrupts memory. */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "regex.h"

using namespace hati;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    std::string input(reinterpret_cast<const char *>(data), size);
    size_t sep = input.find('\0');
    std::string pattern = (sep == std::string::npos) ? input : input.substr(0, sep);
    std::string subject = (sep == std::string::npos) ? std::string() : input.substr(sep + 1);

    /* Bound the pattern so the fuzzer spends its time on structure, not on one
     * enormous literal. */
    if (pattern.size() > 4096) return 0;

    Regex re;
    try {
        re = Regex::compile(pattern);
    } catch (const std::exception &) {
        return 0;
    }

    Match m;
    re.set_engine(Engine::Backtrack);
    re.search(subject, &m);
    re.match(subject, &m);
    re.find_all(subject);

    re.set_engine(Engine::Thread);
    re.search(subject, &m);
    return 0;
}
