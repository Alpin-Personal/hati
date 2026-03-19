#ifndef HATI_ERROR_H
#define HATI_ERROR_H

/* Compilation diagnostics.
 *
 * Parsing and compilation report failures by throwing a CompileError.  The
 * error carries a human-readable message and the byte offset into the pattern
 * where the trouble was noticed, which the command-line front end renders as a
 * caret underline.  Matching itself never throws: a compiled Regex is a value
 * that either matches or does not. */

#include <stdexcept>
#include <string>

namespace hati {

class CompileError : public std::runtime_error {
public:
    CompileError(const std::string &msg, size_t offset)
        : std::runtime_error(msg), offset_(offset) {}

    /* Byte offset into the source pattern, or npos when not positional. */
    size_t offset() const { return offset_; }

    static const size_t npos = static_cast<size_t>(-1);

private:
    size_t offset_;
};

/* Build a one-line rendering of a pattern with a caret under `offset`. */
std::string annotate(const std::string &pattern, size_t offset,
                     const std::string &message);

}  // namespace hati

#endif  // HATI_ERROR_H
