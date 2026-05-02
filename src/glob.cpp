#include "glob.h"

#include <string>

namespace hati {

namespace {

/* Characters that carry a special meaning in a hati pattern and therefore have
 * to be back-slash escaped when a glob asks for them literally. */
bool is_regex_meta(char c) {
    switch (c) {
        case '\\': case '^': case '$': case '.': case '|': case '?':
        case '*': case '+': case '(': case ')': case '[': case ']':
        case '{': case '}':
            return true;
        default:
            return false;
    }
}

/* Append `c` to `out`, escaping it if the regex grammar would otherwise read
 * it as an operator. */
void emit_literal(std::string &out, char c) {
    if (is_regex_meta(c)) out.push_back('\\');
    out.push_back(c);
}

/* Inside a bracket expression only a handful of bytes are special to the regex
 * character-class grammar; escape those and pass everything else through so
 * that ranges such as a-z survive intact. */
void emit_class_char(std::string &out, char c) {
    if (c == '\\' || c == ']' || c == '^') out.push_back('\\');
    out.push_back(c);
}

/* Translate a bracket set `[...]` beginning at glob[i] (the '[').  On success
 * the regex class is appended to `out` and `i` is advanced past the closing
 * ']'.  If the set is unterminated nothing is emitted, `i` is left untouched
 * and false is returned so the caller can treat the '[' as a literal. */
bool translate_class(const std::string &glob, size_t &i, std::string &out) {
    size_t n = glob.size();
    size_t j = i + 1;  /* first byte after '[' */

    bool negate = false;
    if (j < n && (glob[j] == '!' || glob[j] == '^')) {
        negate = true;
        j++;
    }

    /* A ']' in the first position is a literal member, not the terminator. */
    std::string body;
    bool first = true;
    bool closed = false;
    for (; j < n; j++) {
        char c = glob[j];
        if (c == ']' && !first) {
            closed = true;
            break;
        }
        emit_class_char(body, c);
        first = false;
    }

    if (!closed) return false;  /* unbalanced '[' — caller emits a literal */

    out.push_back('[');
    if (negate) out.push_back('^');
    out += body;
    out.push_back(']');
    i = j;  /* points at the ']'; the main loop's ++ steps past it */
    return true;
}

/* Translate a brace alternation `{a,b,c}` beginning at glob[i] (the '{').  Each
 * comma-separated arm is itself glob-translated (so `*`, `?` and `[...]` work
 * inside an arm), and the whole thing becomes a (?:a|b|c) group.  Brace nesting
 * is not supported: an inner '{' or '}' is treated as a literal character.  On
 * an unterminated brace nothing is emitted and false is returned. */
bool translate_braces(const std::string &glob, size_t &i, std::string &out,
                      bool pathnames);

/* Core translator for a run of glob text.  Shared by the top-level entry point
 * and by brace arms. */
void translate_run(const std::string &glob, size_t start, size_t end,
                   std::string &out, bool pathnames) {
    /* Wildcards that must respect '/' in pathname mode. */
    const char *star = pathnames ? "[^/]*" : ".*";
    const char *dstar = ".*";              /* '**' spans directories */
    const char *any = pathnames ? "[^/]" : ".";

    for (size_t i = start; i < end; i++) {
        char c = glob[i];
        switch (c) {
            case '*':
                if (pathnames && i + 1 < end && glob[i + 1] == '*') {
                    out += dstar;
                    i++;  /* consume the second '*' */
                } else {
                    out += star;
                }
                break;
            case '?':
                out += any;
                break;
            case '[':
                if (!translate_class(glob, i, out)) emit_literal(out, '[');
                break;
            case '{':
                if (!translate_braces(glob, i, out, pathnames))
                    emit_literal(out, '{');
                break;
            case '\\':
                /* Backslash quotes the next byte as a literal (e.g. \* is a
                 * real asterisk).  A trailing backslash is itself literal. */
                if (i + 1 < end) {
                    i++;
                    emit_literal(out, glob[i]);
                } else {
                    emit_literal(out, '\\');
                }
                break;
            default:
                emit_literal(out, c);
                break;
        }
    }
}

bool translate_braces(const std::string &glob, size_t &i, std::string &out,
                      bool pathnames) {
    size_t n = glob.size();

    /* Locate the matching '}' and the comma positions, all at this one level.
     * A backslash escapes the following byte so it cannot close the group or
     * act as a separator.  Nested braces are not recognised as structure. */
    size_t close = std::string::npos;
    for (size_t j = i + 1; j < n; j++) {
        if (glob[j] == '\\') {
            j++;  /* skip the escaped byte */
            continue;
        }
        if (glob[j] == '}') {
            close = j;
            break;
        }
    }
    if (close == std::string::npos) return false;  /* unbalanced '{' */

    out += "(?:";
    size_t arm_start = i + 1;
    bool first_arm = true;
    for (size_t j = i + 1; j <= close; j++) {
        if (j < close && glob[j] == '\\') {
            j++;  /* the escaped byte is part of the arm */
            continue;
        }
        bool at_sep = (j < close && glob[j] == ',');
        if (at_sep || j == close) {
            if (!first_arm) out.push_back('|');
            translate_run(glob, arm_start, j, out, pathnames);
            first_arm = false;
            arm_start = j + 1;
        }
    }
    out.push_back(')');
    i = close;  /* points at '}'; the loop's ++ steps past it */
    return true;
}

}  // namespace

std::string glob_to_regex(const std::string &glob, bool pathnames) {
    std::string out;
    out.reserve(glob.size() * 2 + 8);
    out += "\\A(?:";
    translate_run(glob, 0, glob.size(), out, pathnames);
    out += ")\\z";
    return out;
}

Glob::Glob(const std::string &pattern, bool pathnames)
    : src_(glob_to_regex(pattern, pathnames)) {
    re_ = Regex::compile(src_);
}

bool Glob::matches(Span text) const {
    return re_.match(text);
}

bool Glob::matches(const std::string &text) const {
    return re_.match(Span(text));
}

bool fnmatch(const std::string &pattern, const std::string &text,
             bool pathnames) {
    return Glob(pattern, pathnames).matches(text);
}

}  // namespace hati
