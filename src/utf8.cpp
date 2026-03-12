#include "utf8.h"

namespace hati {

unsigned utf8_seqlen(unsigned char b) {
    if (b < 0x80) return 1;
    if ((b & 0xE0) == 0xC0) return 2;
    if ((b & 0xF0) == 0xE0) return 3;
    if ((b & 0xF8) == 0xF0) return 4;
    return 0;  /* continuation byte or invalid lead */
}

Codepoint utf8_decode(const char *data, size_t size, size_t i) {
    Codepoint r;
    if (i >= size) return r;
    unsigned char b0 = static_cast<unsigned char>(data[i]);
    unsigned n = utf8_seqlen(b0);
    if (n == 0 || i + n > size) {
        r.cp = kReplacement;
        r.len = 1;
        return r;
    }
    uint32_t cp;
    switch (n) {
        case 1:
            cp = b0;
            break;
        case 2:
            cp = b0 & 0x1F;
            break;
        case 3:
            cp = b0 & 0x0F;
            break;
        default:
            cp = b0 & 0x07;
            break;
    }
    for (unsigned k = 1; k < n; k++) {
        unsigned char cb = static_cast<unsigned char>(data[i + k]);
        if (!utf8_is_cont(cb)) {
            r.cp = kReplacement;
            r.len = 1;
            return r;
        }
        cp = (cp << 6) | (cb & 0x3F);
    }
    /* Reject overlong encodings and surrogate halves. */
    static const uint32_t kMin[5] = {0, 0, 0x80, 0x800, 0x10000};
    if (cp < kMin[n] || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) {
        r.cp = kReplacement;
        r.len = 1;
        return r;
    }
    r.cp = cp;
    r.len = n;
    return r;
}

unsigned utf8_encode(uint32_t cp, char out[4]) {
    if (cp < 0x80) {
        out[0] = static_cast<char>(cp);
        return 1;
    }
    if (cp < 0x800) {
        out[0] = static_cast<char>(0xC0 | (cp >> 6));
        out[1] = static_cast<char>(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = static_cast<char>(0xE0 | (cp >> 12));
        out[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out[2] = static_cast<char>(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = static_cast<char>(0xF0 | (cp >> 18));
    out[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out[3] = static_cast<char>(0x80 | (cp & 0x3F));
    return 4;
}

}  // namespace hati
