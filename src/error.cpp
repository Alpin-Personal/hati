#include "error.h"

#include <sstream>

namespace hati {

std::string annotate(const std::string &pattern, size_t offset,
                     const std::string &message) {
    std::ostringstream out;
    out << "error: " << message << "\n";
    out << "    " << pattern << "\n";
    if (offset != CompileError::npos && offset <= pattern.size()) {
        out << "    ";
        for (size_t i = 0; i < offset; i++) out << ' ';
        out << "^";
    }
    return out.str();
}

}  // namespace hati
