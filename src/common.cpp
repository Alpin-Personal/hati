#include "common.h"

#include <cstring>

namespace hati {

Span::Span(const char *s) : data(s), size(s ? std::strlen(s) : 0) {}

bool Span::equals(const Span &o) const {
    if (size != o.size) return false;
    return std::memcmp(data, o.data, size) == 0;
}

bool is_word_byte(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

bool is_space_byte(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

bool is_digit_byte(unsigned char c) { return c >= '0' && c <= '9'; }

unsigned char ascii_fold(unsigned char c) {
    if (c >= 'A' && c <= 'Z') return c + ('a' - 'A');
    return c;
}

}  // namespace hati
