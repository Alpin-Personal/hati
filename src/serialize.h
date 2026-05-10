#ifndef HATI_SERIALIZE_H
#define HATI_SERIALIZE_H

/* Persist a compiled Program to a flat byte string and read it back.
 *
 * The engine spends real work turning a pattern's source into a Program: it
 * parses, lowers to instructions, folds character classes and runs the
 * optimizer.  Callers that compile the same handful of patterns over and over
 * (a service warming up, a tool re-running a fixed rule set) can skip all of
 * that by caching the serialized bytes and reloading them later.
 *
 * The encoding is intentionally small and self-describing enough to be
 * verified: it opens with a magic tag and a version, and every count and field
 * that follows is a LEB128 varint.  Nothing about the format is tied to the
 * host's word size or endianness, so a blob written on one machine round-trips
 * on another.
 *
 * deserialize_program is written to be safe on hostile input.  It never trusts
 * a length or count from the buffer without checking it against the bytes that
 * actually remain, so a truncated or corrupt blob is reported as a failure
 * rather than walking off the end of memory.
 */

#include <string>

#include "common.h"
#include "program.h"

namespace hati {

/* Encode `prog` (including any nested look-around sub-programs) into a compact
 * byte string.  The result can be handed straight back to deserialize_program.
 */
std::string serialize_program(const Program &prog);

/* Decode a blob produced by serialize_program into `*out`.
 *
 * Returns true on success.  Returns false — leaving `*out` in an unspecified
 * but valid state — for any bad magic, unsupported version, truncated field or
 * length that would run past the end of `bytes`.  The function never reads
 * outside the supplied span. */
bool deserialize_program(Span bytes, Program *out);

}  // namespace hati

#endif  // HATI_SERIALIZE_H
