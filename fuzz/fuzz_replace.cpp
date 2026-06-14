/* Fuzz entry point over global replacement.
 *
 * The input is cut into three fields at NUL bytes: a pattern, a replacement
 * template and a subject.  We compile the pattern and run replace_all, which
 * collects all matches and expands the template against each.  This drives the
 * substitution machinery — capture references, the match-collection buffer and
 * the between-match stitching — over arbitrary input. */

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "regex.h"
#include "replace.h"

using namespace hati;

static std::string field(const std::string &s, size_t &pos) {
    size_t nul = s.find('\0', pos);
    if (nul == std::string::npos) {
        std::string out = s.substr(pos);
        pos = s.size();
        return out;
    }
    std::string out = s.substr(pos, nul - pos);
    pos = nul + 1;
    return out;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    std::string input(reinterpret_cast<const char *>(data), size);
    size_t pos = 0;
    std::string pattern = field(input, pos);
    std::string tmpl = field(input, pos);
    std::string subject = field(input, pos);

    if (pattern.size() > 4096) return 0;

    Regex re;
    try {
        re = Regex::compile(pattern);
    } catch (const std::exception &) {
        return 0;
    }

    Substitutor sub(re, tmpl);
    sub.replace_all(subject);
    regex_split(re, subject);
    return 0;
}
