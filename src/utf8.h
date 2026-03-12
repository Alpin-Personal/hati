#ifndef HATI_UTF8_H
#define HATI_UTF8_H

/* Minimal UTF-8 decoding used when a pattern is compiled with the Unicode
 * flag.  Without the flag the engine is byte-oriented; with it, character
 * classes and the dot metacharacter operate on decoded code points while the
 * subject is still stored as bytes. */

#include <cstddef>
#include <cstdint>

namespace hati {

/* A decoded code point together with how many bytes it consumed.  On a
 * malformed sequence `cp` is set to the replacement scalar 0xFFFD and `len`
 * to 1 so callers always make forward progress. */
struct Codepoint {
    uint32_t cp = 0;
    unsigned len = 1;
};

/* The Unicode replacement character, emitted for malformed input. */
static const uint32_t kReplacement = 0xFFFD;

/* Decode the code point beginning at byte `i` of a `size`-byte buffer. */
Codepoint utf8_decode(const char *data, size_t size, size_t i);

/* Number of bytes the leading byte `b` claims for its sequence (1..4), or 0
 * when `b` is a stray continuation byte. */
unsigned utf8_seqlen(unsigned char b);

/* Append the UTF-8 encoding of `cp` to `out`, returning the byte count. */
unsigned utf8_encode(uint32_t cp, char out[4]);

/* True when byte `b` is a UTF-8 continuation byte (10xxxxxx). */
inline bool utf8_is_cont(unsigned char b) { return (b & 0xC0) == 0x80; }

}  // namespace hati

#endif  // HATI_UTF8_H
