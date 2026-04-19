#ifndef HATI_REGEX_H
#define HATI_REGEX_H

/* The public face of hati.
 *
 * A Regex is a compiled, immutable pattern.  Compilation runs the pattern
 * through the parser, compiler and optimizer once; matching then reuses the
 * resulting Program.  The class exposes the usual verbs — match (anchored at
 * both ends), search (find the leftmost occurrence), find_all, replace and
 * split — and picks an execution engine per call based on the pattern's
 * feature set and what the caller asked for.
 *
 * Instances are copyable and, once built, safe to share between threads for
 * read-only matching (each match run keeps its own scratch state). */

#include <memory>
#include <string>
#include <vector>

#include "common.h"
#include "match.h"
#include "program.h"

namespace hati {

class Regex {
public:
    /* Compile `pattern` with the given flags.  Throws CompileError on a
     * malformed pattern; the message and offset locate the problem. */
    static Regex compile(const std::string &pattern, unsigned flags = F_None);

    /* Parse a flag string such as "im" or "gxs" into a flag set.  Unknown
     * letters are ignored. */
    static unsigned parse_flags(const std::string &letters);

    Regex() = default;

    bool ok() const { return prog_ != nullptr; }
    int group_count() const { return prog_ ? prog_->num_captures : 0; }
    const std::string &pattern() const { return pattern_; }

    /* Whole-string match: the pattern must consume the entire subject. */
    bool match(Span text, Match *out = nullptr) const;

    /* Leftmost search anywhere in the subject. */
    bool search(Span text, Match *out = nullptr) const;

    /* Search beginning no earlier than byte `from`. */
    bool search_from(Span text, int from, Match *out = nullptr) const;

    /* Every non-overlapping match, left to right. */
    std::vector<Match> find_all(Span text) const;

    /* Cheap existence test; may use the DFA when the pattern allows. */
    bool contains(Span text) const;

    /* Disassembly of the compiled program, for the CLI and tests. */
    std::string disassemble() const;

    /* Force a particular engine (testing hook); Auto is the default. */
    void set_engine(Engine e) { engine_ = e; }

    /* Access to the compiled program for the replace/split helpers. */
    const Program *program() const { return prog_.get(); }

private:
    bool run_engine(Span text, int start, std::vector<int> &slots) const;

    std::shared_ptr<Program> prog_;
    std::string pattern_;
    Engine engine_ = Engine::Auto;
};

}  // namespace hati

#endif  // HATI_REGEX_H
