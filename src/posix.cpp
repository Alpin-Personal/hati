#include "posix.h"

#include <string>

namespace hati {

namespace {

/* Characters that carry a special meaning at the top level of a core pattern.
 * When we want one of them to stand for itself we have to backslash it. */
bool is_core_meta(char c) {
    switch (c) {
        case '\\': case '^': case '$': case '.': case '|': case '?':
        case '*': case '+': case '(': case ')': case '[': case ']':
        case '{': case '}':
            return true;
        default:
            return false;
    }
}

/* Append `c` as a literal, escaping it when the core grammar would otherwise
 * read it as an operator. */
void emit_literal(std::string &out, char c) {
    if (is_core_meta(c)) out.push_back('\\');
    out.push_back(c);
}

/* The single-letter escapes the core parser treats specially: the class
 * shorthands (\d \w \s and their upper-case negations) and the zero-width
 * assertions (\b \B \A \z \Z), plus the \p/\P property escapes.  POSIX has
 * none of these — a backslash before any of these letters is just the letter —
 * so when we see one we drop the backslash and emit the bare character. */
bool is_core_shorthand_letter(char c) {
    switch (c) {
        case 'd': case 'D': case 'w': case 'W': case 's': case 'S':
        case 'b': case 'B': case 'A': case 'z': case 'Z':
        case 'p': case 'P':
            return true;
        default:
            return false;
    }
}

/* Copy a POSIX bracket expression `[...]` starting at pattern[i] (the '[') to
 * `out`.  Bracket syntax is identical in ERE and BRE, so one routine serves
 * both.  On success `i` is advanced past the closing ']' and true is returned.
 * When the bracket is unterminated the '[' is emitted as a literal, `i` is
 * advanced by one, and false is returned so the caller keeps scanning.
 *
 * The tricky POSIX details handled here:
 *   - a ']' immediately after '[' (or after '[^') is a literal member;
 *   - the [:class:], [=equiv=] and [.collating.] forms are copied verbatim,
 *     since the core already understands [:alpha:] and friends;
 *   - a backslash inside a POSIX bracket is an ordinary character, not an
 *     escape, so we double it to keep the core from reading, say, [\d] as a
 *     digit shorthand.
 */
bool copy_bracket(const std::string &pat, size_t &i, std::string &out) {
    size_t n = pat.size();
    size_t j = i + 1;

    /* First make sure the bracket actually closes; if not, fall back to a
     * literal '['.  We start the search past a leading '^' and/or ']'. */
    size_t scan = j;
    if (scan < n && pat[scan] == '^') scan++;
    if (scan < n && pat[scan] == ']') scan++;  /* leading ']' is a member */
    bool closed = false;
    while (scan < n) {
        if (pat[scan] == '[' && scan + 1 < n &&
            (pat[scan + 1] == ':' || pat[scan + 1] == '.' || pat[scan + 1] == '=')) {
            /* Skip an inner [:...:] / [.....] / [=...=] element whole. */
            char kind = pat[scan + 1];
            size_t k = scan + 2;
            while (k + 1 < n && !(pat[k] == kind && pat[k + 1] == ']')) k++;
            scan = (k + 1 < n) ? k + 2 : n;
            continue;
        }
        if (pat[scan] == ']') {
            closed = true;
            break;
        }
        scan++;
    }
    if (!closed) {
        out.append("\\[");
        i += 1;
        return false;
    }

    /* The bracket is well formed; copy it faithfully. */
    out.push_back('[');
    if (j < n && pat[j] == '^') {
        out.push_back('^');
        j++;
    }
    if (j < n && pat[j] == ']') {
        /* Leading ']' is a literal member; escape it for the core. */
        out.append("\\]");
        j++;
    }
    for (; j < n; j++) {
        char c = pat[j];
        if (c == ']') {
            out.push_back(']');
            i = j + 1;
            return true;
        }
        if (c == '[' && j + 1 < n &&
            (pat[j + 1] == ':' || pat[j + 1] == '.' || pat[j + 1] == '=')) {
            char kind = pat[j + 1];
            out.push_back('[');
            out.push_back(kind);
            j += 2;
            while (j + 1 < n && !(pat[j] == kind && pat[j + 1] == ']')) {
                out.push_back(pat[j]);
                j++;
            }
            out.push_back(kind);
            out.push_back(']');
            j += 1;  /* the trailing ']' of ':]'; loop's j++ eats nothing else */
            continue;
        }
        if (c == '\\') {
            /* A backslash is a plain byte in a POSIX bracket. */
            out.append("\\\\");
            continue;
        }
        out.push_back(c);
    }
    /* Unreachable: we proved the bracket closes above. */
    i = n;
    return true;
}

/* Translate a POSIX ERE pattern.  ERE and the core agree on the operators, so
 * the only real work is in the escapes and in copying bracket expressions. */
std::string translate_ere(const std::string &pat) {
    std::string out;
    out.reserve(pat.size() + 8);
    size_t n = pat.size();
    for (size_t i = 0; i < n;) {
        char c = pat[i];
        if (c == '\\') {
            if (i + 1 >= n) {
                /* A trailing backslash is not meaningful in POSIX; drop it. */
                break;
            }
            char nc = pat[i + 1];
            if (is_core_meta(nc)) {
                /* \. \* \+ \( \| \\ ... stay as escaped literals. */
                out.push_back('\\');
                out.push_back(nc);
            } else if (is_core_shorthand_letter(nc)) {
                /* \d \w \s \b ...: POSIX has no such shorthands, so the
                 * backslash is dropped and the bare letter stands for itself. */
                out.push_back(nc);
            } else {
                /* Any other "\x" where x is ordinary: also just the character. */
                emit_literal(out, nc);
            }
            i += 2;
            continue;
        }
        if (c == '[') {
            copy_bracket(pat, i, out);  /* advances i itself */
            continue;
        }
        /* Operators and ordinary bytes pass straight through. */
        out.push_back(c);
        i += 1;
    }
    return out;
}

/* Translate a POSIX BRE pattern.  Here the escaped/unescaped roles of several
 * metacharacters are swapped relative to the core, so most of the routine is a
 * careful case split.  `atom` tracks whether the current branch already has a
 * preceding expression: it drives the "`*` is literal at the start" rule and
 * the "`^` is an anchor only at the start" rule. */
std::string translate_bre(const std::string &pat) {
    std::string out;
    out.reserve(pat.size() + 8);
    size_t n = pat.size();
    bool atom = false;  /* is there an expression for *, ^ to bind against? */

    for (size_t i = 0; i < n;) {
        char c = pat[i];

        if (c == '\\') {
            if (i + 1 >= n) break;  /* drop a dangling backslash */
            char nc = pat[i + 1];
            switch (nc) {
                /* Escaped forms are the operators in BRE. */
                case '(':
                    out.push_back('(');
                    atom = false;  /* subexpression start */
                    break;
                case ')':
                    out.push_back(')');
                    atom = true;
                    break;
                case '{':
                    out.push_back('{');
                    break;
                case '}':
                    out.push_back('}');
                    break;
                case '|':
                    out.push_back('|');
                    atom = false;  /* new branch */
                    break;
                case '+':
                    out.push_back('+');
                    break;
                case '?':
                    out.push_back('?');
                    break;
                /* These keep their escaped-literal meaning in both dialects. */
                case '.': case '*': case '[': case ']':
                case '^': case '$': case '\\':
                    out.push_back('\\');
                    out.push_back(nc);
                    atom = true;
                    break;
                default:
                    /* \d \w \s ... shed their backslash (no POSIX shorthand);
                     * any other "\x" likewise reduces to the plain character. */
                    if (is_core_shorthand_letter(nc)) {
                        out.push_back(nc);
                    } else {
                        emit_literal(out, nc);
                    }
                    atom = true;
                    break;
            }
            i += 2;
            continue;
        }

        switch (c) {
            /* Bare grouping / brace / quantifier bytes are literals in BRE. */
            case '(': out.append("\\("); atom = true; break;
            case ')': out.append("\\)"); atom = true; break;
            case '{': out.append("\\{"); atom = true; break;
            case '}': out.append("\\}"); atom = true; break;
            case '+': out.append("\\+"); atom = true; break;
            case '?': out.append("\\?"); atom = true; break;
            case '|': out.append("\\|"); atom = true; break;
            case '*':
                if (atom) {
                    out.push_back('*');  /* real quantifier */
                } else {
                    out.append("\\*");   /* literal at start of branch */
                    atom = true;
                }
                break;
            case '^':
                if (!atom) {
                    out.push_back('^');  /* anchor at start of branch */
                } else {
                    out.append("\\^");   /* literal elsewhere */
                    atom = true;
                }
                break;
            case '$': {
                /* An anchor only at the very end of the pattern or just before
                 * a \) or \| that closes the branch; otherwise a literal. */
                bool at_end = (i + 1 >= n);
                bool before_close = (i + 2 < n) && pat[i + 1] == '\\' &&
                                    (pat[i + 2] == ')' || pat[i + 2] == '|');
                if (at_end || before_close) {
                    out.push_back('$');
                } else {
                    out.append("\\$");
                }
                atom = true;
                break;
            }
            case '.':
                out.push_back('.');
                atom = true;
                break;
            case '[':
                copy_bracket(pat, i, out);  /* advances i itself */
                atom = true;
                continue;
            default:
                emit_literal(out, c);
                atom = true;
                break;
        }
        i += 1;
    }
    return out;
}

}  // namespace

std::string posix_to_core(const std::string &pattern, PosixKind kind) {
    switch (kind) {
        case PosixKind::Bre:
            return translate_bre(pattern);
        case PosixKind::Ere:
        default:
            return translate_ere(pattern);
    }
}

PosixRegex::PosixRegex(const std::string &pattern, PosixKind kind,
                       bool ignore_case)
    : core_(posix_to_core(pattern, kind)),
      re_(Regex::compile(core_, ignore_case ? F_IgnoreCase : F_None)) {}

bool PosixRegex::search(Span text, Match *out) const {
    return re_.search(text, out);
}

bool PosixRegex::match(Span text, Match *out) const {
    return re_.match(text, out);
}

}  // namespace hati
