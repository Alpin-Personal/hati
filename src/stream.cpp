/* Implementation of the streaming line matcher declared in stream.h.
 *
 * The whole module is a thin loop around Regex::search.  The only real work is
 * bookkeeping across chunk boundaries: bytes arrive in pieces, so we append
 * each chunk to a buffer, carve out every complete line ending in '\n', and
 * leave whatever follows the last newline in place for next time.  Line
 * numbering and the '\r\n' fix-up are the two details worth being careful
 * about, and both are handled in one place so feed() and finish() agree. */

#include "stream.h"

#include <string>
#include <vector>

#include "common.h"
#include "match.h"
#include "regex.h"

namespace hati {

StreamScanner::StreamScanner(const Regex &re, bool invert)
    : re_(re), invert_(invert) {
    /* Nothing else to set up: buf_ starts empty, the counters at zero, and the
     * hit queue empty.  The Regex is borrowed, never copied, so construction is
     * cheap regardless of how large the compiled pattern is. */
}

void StreamScanner::consume_line(const std::string &line) {
    /* Every line that reaches here counts toward the running total, whether or
     * not it ends up matching — line numbers track the input, not the hits. */
    ++line_no_;

    /* A line matches when the pattern is found anywhere inside it (a substring
     * search, mirroring plain grep), then optionally flipped by invert_.  The
     * exclusive-or expresses "matched XOR inverted": with invert_ off we keep
     * the lines that matched, with it on we keep the lines that did not. */
    bool found = re_.search(Span(line));
    bool keep = found != invert_;
    if (!keep) {
        return;
    }

    /* Record the hit.  We copy the line text into the StreamHit rather than
     * hand out any pointer into buf_, whose storage is reused and reallocated
     * as later chunks arrive; the hit therefore stays valid for as long as the
     * caller cares to hold it. */
    StreamHit hit;
    hit.line_no = line_no_;
    hit.line = line;
    hits_.push_back(std::move(hit));
    ++matches_;
}

void StreamScanner::feed(Span chunk) {
    /* Guard against a null or empty chunk: appending zero bytes is harmless but
     * constructing a std::string from a null pointer is not, so bail early. */
    if (chunk.data == nullptr || chunk.size == 0) {
        return;
    }

    /* Accumulate the new bytes onto whatever partial line we were holding.  buf_
     * may reallocate here; that is fine, because we only ever index into it by
     * offset below and never cache a raw pointer across the mutation. */
    buf_.append(chunk.data, chunk.size);

    /* Walk the buffer pulling out one complete line per '\n'.  `start` marks the
     * first byte of the line currently under consideration; `nl` is the offset
     * of its terminating newline, if present. */
    size_t start = 0;
    while (true) {
        size_t nl = buf_.find('\n', start);
        if (nl == std::string::npos) {
            break;  /* no more complete lines in the buffer */
        }

        /* The line runs from `start` up to but not including the newline.  Copy
         * it out, drop a trailing '\r' so a Windows-style CRLF terminator does
         * not leak a stray carriage return into the match or the stored text,
         * then test it. */
        size_t len = nl - start;
        if (len > 0 && buf_[start + len - 1] == '\r') {
            --len;
        }
        consume_line(buf_.substr(start, len));

        /* Advance past the newline to the start of the next candidate line. */
        start = nl + 1;
    }

    /* Everything from the last newline onward is an unfinished line.  Slide it
     * to the front of the buffer so the next feed() appends directly after it.
     * When `start` is zero (no newline this round) erase() is a no-op and the
     * buffer simply keeps growing until a newline finally arrives. */
    if (start > 0) {
        buf_.erase(0, start);
    }
}

void StreamScanner::finish() {
    /* End of input.  Whatever remains in buf_ is a final line that never got a
     * newline of its own — a common shape for files that do not end in '\n'.
     * Promote it to a real line so it gets a number and a match test.  An empty
     * buffer means the stream ended exactly on a newline, and there is nothing
     * to flush. */
    if (buf_.empty()) {
        return;
    }

    /* Apply the same CRLF fix-up as the mid-stream path: a lone trailing '\r'
     * on the last line (for instance a file whose final bytes are "...\r") is
     * stripped before matching. */
    std::string line = buf_;
    buf_.clear();
    if (!line.empty() && line.back() == '\r') {
        line.pop_back();
    }
    consume_line(line);
}

std::vector<StreamHit> StreamScanner::take() {
    /* Hand the queued hits to the caller and reset our own copy to empty.  The
     * move leaves hits_ in a valid, empty state; the explicit clear() is belt
     * and braces in case a standard-library implementation leaves a moved-from
     * vector non-empty.  The counters are deliberately left alone so that
     * match_count() reflects the whole stream, not just the current batch. */
    std::vector<StreamHit> out = std::move(hits_);
    hits_.clear();
    return out;
}

}  // namespace hati
