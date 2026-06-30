#ifndef HATI_STREAM_H
#define HATI_STREAM_H

/* Streaming, line-oriented matching on top of the hati Regex engine.
 *
 * Where Grep (grep.h) wants the whole document in hand before it can answer,
 * this module works incrementally: the subject arrives in arbitrary byte
 * chunks — as if a file or socket were being read a block at a time — and the
 * scanner reports matching lines as soon as each line is complete.  It is the
 * streaming half of the toolkit, a `grep` that never has to hold the entire
 * input in memory at once.
 *
 * A chunk boundary may fall anywhere, including in the middle of a line or
 * between the '\r' and '\n' of a CRLF pair.  The scanner therefore keeps a
 * small buffer holding the still-incomplete final line and only tests a line
 * once its terminating '\n' has been seen.  finish() closes the stream and
 * treats any leftover unterminated bytes as one last line.
 *
 * As with the rest of the library, the module owns none of the pattern.  The
 * Regex reference handed to the constructor must outlive the scanner that
 * borrows it, exactly as with the other Regex-backed helpers here.  The
 * subject bytes, by contrast, are copied into the internal buffer as they
 * arrive, so the caller is free to reuse or discard each chunk immediately
 * after feed() returns.
 */

#include <string>
#include <vector>

#include "common.h"
#include "match.h"
#include "regex.h"

namespace hati {

/* One matching line pulled from the stream.  `line_no` is the 1-based ordinal
 * of the line as it appeared in the input (counting every line, matching or
 * not); `line` is the line's text with its terminating '\n' — and a preceding
 * '\r', if any — already stripped. */
struct StreamHit {
    long line_no = 0;
    std::string line;
};

/* An incremental line matcher.
 *
 * Feed the subject in as many chunks as convenient; each call to feed() digests
 * whatever complete lines have arrived and stashes the resulting hits.  Pull
 * them out with take(), which also clears the internal queue so that a long
 * stream does not accumulate every hit for the lifetime of the scan.  Call
 * finish() once at end-of-input to flush a trailing line that lacked a newline.
 *
 * The scanner is single-threaded: it carries mutable buffers and counters and
 * is meant to be driven by one reader.  Copying is disabled to avoid two
 * scanners sharing the same borrowed Regex through a shallow copy by accident;
 * move it if you need to hand ownership along. */
class StreamScanner {
public:
    /* Borrow `re` for matching.  When `invert` is set the sense is flipped, so
     * the reported lines are the ones the pattern does *not* touch — the
     * streaming equivalent of grep -v.  `re` must outlive this scanner. */
    explicit StreamScanner(const Regex &re, bool invert = false);

    StreamScanner(const StreamScanner &) = delete;
    StreamScanner &operator=(const StreamScanner &) = delete;

    /* Feed the next run of bytes.  Any complete lines it completes (those
     * terminated by '\n') are matched immediately and their hits queued; a
     * trailing partial line is buffered until a later feed() or finish()
     * supplies the rest. */
    void feed(Span chunk);

    /* Signal end-of-input.  If the buffer still holds an unterminated line — a
     * final line with no trailing '\n' — it is treated as one more line and
     * matched.  A stream that ended exactly on a newline flushes nothing.
     * After finish() the scanner should not be fed again. */
    void finish();

    /* Move out the hits accumulated so far, in input order, and clear the
     * internal queue.  Calling this periodically keeps memory bounded on a long
     * stream; the running line and match counters are unaffected. */
    std::vector<StreamHit> take();

    /* Total number of lines seen so far, including partial lines already
     * promoted by finish() but not the unterminated bytes still in the
     * buffer. */
    long lines_seen() const { return line_no_; }

    /* Total number of matching lines reported so far, across every take(). */
    long match_count() const { return matches_; }

private:
    /* Test one already-delimited line (newline stripped by the caller) and, if
     * it counts as a hit under the current invert setting, queue it. */
    void consume_line(const std::string &line);

    const Regex &re_;         /* borrowed matcher; not owned                     */
    bool invert_;             /* flip the match sense (grep -v)                  */
    std::string buf_;         /* bytes of the current, still-incomplete line     */
    long line_no_ = 0;        /* 1-based number of the most recent line          */
    long matches_ = 0;        /* running count of reported matches               */
    std::vector<StreamHit> hits_;  /* hits waiting to be taken                    */
};

}  // namespace hati

#endif  // HATI_STREAM_H
