#ifndef HATI_UNICODE_H
#define HATI_UNICODE_H

/* Unicode support tables.
 *
 * hati ships a compact, hand-maintained slice of the Unicode Character
 * Database rather than the whole thing.  It is enough to make \p{L}, \d in
 * Unicode mode, case-insensitive matching of the common scripts, and a handful
 * of named scripts behave sensibly without dragging in a multi-megabyte
 * generated table.  Code points outside the covered ranges fall back to their
 * ASCII behaviour. */

#include <cstdint>
#include <string>

namespace hati {

class CharSet;

/* Fold a code point one step through its simple case-folding orbit.  Repeated
 * application cycles through every case variant and returns to the start, so
 * callers loop until the value repeats. */
uint32_t unicode_simple_fold(uint32_t cp);

/* Populate `out` with the ranges of a general category such as "L", "Lu",
 * "Nd", "P".  Returns false for an unknown category name. */
bool unicode_category(const std::string &name, CharSet *out);

/* Populate `out` with the ranges of a named script such as "Latin", "Greek",
 * "Cyrillic".  Returns false for an unknown script name. */
bool unicode_script(const std::string &name, CharSet *out);

/* Simple upper/lower mapping for a single code point (ASCII plus Latin-1 and
 * the Greek/Cyrillic blocks). */
uint32_t unicode_to_lower(uint32_t cp);
uint32_t unicode_to_upper(uint32_t cp);

}  // namespace hati

#endif  // HATI_UNICODE_H
