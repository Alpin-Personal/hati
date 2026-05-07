/* Implementation of the fluent pattern builder — see builder.h. */

#include "builder.h"

#include <string>
#include <vector>

namespace hati {

namespace {

/* The metacharacters that need escaping at the top level of a pattern.  A
 * back-slash in front of any of these turns it into a literal match. */
bool is_top_level_meta(char c) {
    switch (c) {
        case '.': case '^': case '$': case '|':
        case '?': case '*': case '+':
        case '(': case ')':
        case '[': case ']':
        case '{': case '}':
        case '\\':
            return true;
        default:
            return false;
    }
}

/* The characters that carry special meaning inside a [...] class.  Everything
 * else stands for itself between brackets, so only these four need escaping.
 * (The caret is only special leading the class, but escaping it everywhere is
 * harmless and keeps the rule simple.) */
bool is_class_meta(char c) {
    return c == ']' || c == '\\' || c == '^' || c == '-';
}

}  // namespace

std::string regex_escape(const std::string &literal) {
    std::string out;
    out.reserve(literal.size());
    for (char c : literal) {
        if (is_top_level_meta(c)) {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    return out;
}

std::string class_escape(const std::string &chars) {
    std::string out;
    out.reserve(chars.size());
    for (char c : chars) {
        if (is_class_meta(c)) {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    return out;
}

/* --- PatternBuilder --------------------------------------------------- */

void PatternBuilder::mark_atom(size_t start, bool grouped) {
    last_atom_ = start;
    last_grouped_ = grouped;
}

PatternBuilder &PatternBuilder::literal(const std::string &s) {
    if (s.empty()) {
        return *this;  /* nothing appended, nothing to quantify */
    }
    size_t start = out_.size();
    out_ += regex_escape(s);
    /* A single escaped byte (e.g. "a" -> "a", or "." -> "\.") still binds to a
     * quantifier as one atom.  We treat the atom as "grouped" only when it is
     * exactly one source character, since the escaped form may be two bytes. */
    mark_atom(start, s.size() == 1);
    return *this;
}

PatternBuilder &PatternBuilder::raw(const std::string &s) {
    if (s.empty()) {
        return *this;
    }
    size_t start = out_.size();
    out_ += s;
    /* We cannot know the structure of raw input, so assume it is a single atom
     * only when it is one byte long; otherwise a following quantifier will
     * wrap it defensively. */
    mark_atom(start, s.size() == 1);
    return *this;
}

PatternBuilder &PatternBuilder::any() {
    size_t start = out_.size();
    out_.push_back('.');
    mark_atom(start, true);
    return *this;
}

PatternBuilder &PatternBuilder::digit() {
    size_t start = out_.size();
    out_ += "\\d";
    mark_atom(start, true);
    return *this;
}

PatternBuilder &PatternBuilder::word() {
    size_t start = out_.size();
    out_ += "\\w";
    mark_atom(start, true);
    return *this;
}

PatternBuilder &PatternBuilder::space() {
    size_t start = out_.size();
    out_ += "\\s";
    mark_atom(start, true);
    return *this;
}

PatternBuilder &PatternBuilder::char_class(const std::string &members, bool negate) {
    size_t start = out_.size();
    out_.push_back('[');
    if (negate) {
        out_.push_back('^');
    }
    out_ += class_escape(members);
    out_.push_back(']');
    /* A bracket class is a single quantifiable unit however long it is. */
    mark_atom(start, true);
    return *this;
}

PatternBuilder &PatternBuilder::one_of(const std::vector<std::string> &alts) {
    size_t start = out_.size();
    out_ += "(?:";
    for (size_t i = 0; i < alts.size(); ++i) {
        if (i != 0) {
            out_.push_back('|');
        }
        out_ += alts[i];
    }
    out_.push_back(')');
    mark_atom(start, true);
    return *this;
}

PatternBuilder &PatternBuilder::group(const PatternBuilder &inner) {
    size_t start = out_.size();
    out_ += "(?:";
    out_ += inner.build();
    out_.push_back(')');
    mark_atom(start, true);
    return *this;
}

PatternBuilder &PatternBuilder::capture(const PatternBuilder &inner, const std::string &name) {
    size_t start = out_.size();
    if (name.empty()) {
        out_.push_back('(');
    } else {
        out_ += "(?<";
        out_ += name;
        out_.push_back('>');
    }
    out_ += inner.build();
    out_.push_back(')');
    mark_atom(start, true);
    return *this;
}

bool PatternBuilder::wrap_last_atom() {
    if (last_atom_ == std::string::npos) {
        return false;
    }
    /* A bare atom longer than a single byte needs a non-capturing wrapper so
     * the quantifier binds to all of it and not just the trailing byte. */
    size_t len = out_.size() - last_atom_;
    if (!last_grouped_ && len > 1) {
        out_.insert(last_atom_, "(?:");
        out_.push_back(')');
        last_grouped_ = true;
    }
    return true;
}

void PatternBuilder::append_quantifier(const std::string &suffix) {
    out_ += suffix;
    /* Once quantified the atom is consumed; a further quantifier would need a
     * fresh wrapping, which we do not attempt, so clear the marker. */
    last_atom_ = std::string::npos;
    last_grouped_ = false;
}

PatternBuilder &PatternBuilder::optional() {
    if (wrap_last_atom()) {
        append_quantifier("?");
    }
    return *this;
}

PatternBuilder &PatternBuilder::star(bool greedy) {
    if (wrap_last_atom()) {
        append_quantifier(greedy ? "*" : "*?");
    }
    return *this;
}

PatternBuilder &PatternBuilder::plus(bool greedy) {
    if (wrap_last_atom()) {
        append_quantifier(greedy ? "+" : "+?");
    }
    return *this;
}

PatternBuilder &PatternBuilder::repeat(int min, int max) {
    if (!wrap_last_atom()) {
        return *this;
    }
    std::string suffix = "{";
    suffix += std::to_string(min < 0 ? 0 : min);
    if (max < 0) {
        /* An open-ended upper bound: {min,}. */
        suffix.push_back(',');
    } else if (max != min) {
        suffix.push_back(',');
        suffix += std::to_string(max);
    }
    suffix.push_back('}');
    append_quantifier(suffix);
    return *this;
}

PatternBuilder &PatternBuilder::begin_line() {
    out_.push_back('^');
    /* Anchors are zero-width and cannot be quantified. */
    last_atom_ = std::string::npos;
    last_grouped_ = false;
    return *this;
}

PatternBuilder &PatternBuilder::end_line() {
    out_.push_back('$');
    last_atom_ = std::string::npos;
    last_grouped_ = false;
    return *this;
}

PatternBuilder &PatternBuilder::word_boundary() {
    out_ += "\\b";
    last_atom_ = std::string::npos;
    last_grouped_ = false;
    return *this;
}

std::string PatternBuilder::build() const {
    return out_;
}

/* --- free helpers ----------------------------------------------------- */

std::string sequence(const std::vector<std::string> &parts) {
    std::string out;
    size_t total = 0;
    for (const std::string &p : parts) {
        total += p.size();
    }
    out.reserve(total);
    for (const std::string &p : parts) {
        out += p;
    }
    return out;
}

}  // namespace hati
