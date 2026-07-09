#include "replace.h"

#include <cctype>
#include <cstdlib>

namespace hati {

void Substitutor::expand(const Match &m, Span text, std::string *out) const {
    const std::string &t = tmpl_;
    for (size_t i = 0; i < t.size();) {
        char c = t[i];
        if (c == '$' && i + 1 < t.size()) {
            char d = t[i + 1];
            if (d == '$') {
                out->push_back('$');
                i += 2;
                continue;
            }
            if (d == '&') {
                *out += m.str(0);
                i += 2;
                continue;
            }
            if (d == '{') {
                size_t j = i + 2;
                std::string name;
                while (j < t.size() && t[j] != '}') name.push_back(t[j++]);
                if (j < t.size()) j++;  /* consume '}' */
                const Group *g = m.by_name(name);
                if (g && g->valid()) {
                    *out += std::string(text.data + g->begin, g->end - g->begin);
                } else if (!name.empty() && std::isdigit(static_cast<unsigned char>(name[0]))) {
                    size_t idx = static_cast<size_t>(std::atoi(name.c_str()));
                    if (idx < m.size()) *out += m.str(idx);
                }
                i = j;
                continue;
            }
            if (std::isdigit(static_cast<unsigned char>(d))) {
                size_t j = i + 1;
                int idx = 0;
                while (j < t.size() && std::isdigit(static_cast<unsigned char>(t[j])) && j - i <= 2) {
                    idx = idx * 10 + (t[j] - '0');
                    j++;
                }
                if (static_cast<size_t>(idx) < m.size()) *out += m.str(idx);
                i = j;
                continue;
            }
        }
        if (c == '\\' && i + 1 < t.size()) {
            char d = t[i + 1];
            if (std::isdigit(static_cast<unsigned char>(d))) {
                int idx = d - '0';
                if (static_cast<size_t>(idx) < m.size()) *out += m.str(idx);
                i += 2;
                continue;
            }
            switch (d) {
                case 'n': out->push_back('\n'); i += 2; continue;
                case 't': out->push_back('\t'); i += 2; continue;
                case 'r': out->push_back('\r'); i += 2; continue;
                case '\\': out->push_back('\\'); i += 2; continue;
                default: break;
            }
        }
        out->push_back(c);
        i++;
    }
}

std::string Substitutor::replace_all(Span text) const {
    std::string out;
    int n = static_cast<int>(text.size);

    /* Collect every match up front so the template expansion below always runs
     * against a fixed set of capture positions.  We reserve a little room so a
     * handful of matches do not each trigger a reallocation. */
    std::vector<Match> matches;
    matches.reserve(16);
    int last_end = -1;
    int from = 0;
    while (from <= n) {
        Match m;
        if (!re_.search_from(text, from, &m)) break;
        matches.push_back(m);
        /* Read the endpoints out before any pop_back below: a reference into
         * `matches` would dangle the moment the vector shrinks or grows. */
        int cur_begin = matches.back().begin();
        int cur_end = matches.back().end();
        /* Drop an empty match that sits exactly at the end of the previous one:
         * it would only expand to nothing and doubles the seam. */
        if (last_end >= 0 && cur_begin == last_end && cur_begin == cur_end) {
            matches.pop_back();
            from = cur_begin + 1;
            continue;
        }
        last_end = cur_end;
        from = (cur_end > cur_begin) ? cur_end : from + 1;
    }

    /* Stitch: copy the text between matches, substituting the template for each
     * match.  `prev_end` tracks where the last copied span finished. */
    int prev_end = 0;
    for (size_t i = 0; i < matches.size(); i++) {
        const Match &m = matches[i];
        int b = m.begin();
        if (b > prev_end) out.append(text.data + prev_end, b - prev_end);
        expand(m, text, &out);
        prev_end = m.end();
    }
    if (prev_end < n) out.append(text.data + prev_end, n - prev_end);
    return out;
}

std::string Substitutor::replace_first(Span text) const {
    std::string out;
    int n = static_cast<int>(text.size);
    Match m;
    if (!re_.search(text, &m)) return text.str();
    if (m.begin() > 0) out.append(text.data, m.begin());
    expand(m, text, &out);
    if (m.end() < n) out.append(text.data + m.end(), n - m.end());
    return out;
}

std::vector<std::string> regex_split(const Regex &re, Span text, int limit) {
    std::vector<std::string> pieces;
    int n = static_cast<int>(text.size);
    int prev = 0;
    int from = 0;
    while (from <= n) {
        if (limit >= 0 && static_cast<int>(pieces.size()) + 1 >= limit) break;
        Match m;
        if (!re.search_from(text, from, &m)) break;
        if (m.end() == m.begin()) {
            /* Zero-width separator: advance to avoid an infinite loop. */
            from = m.begin() + 1;
            if (from > n) break;
            continue;
        }
        pieces.push_back(std::string(text.data + prev, m.begin() - prev));
        prev = m.end();
        from = m.end();
    }
    pieces.push_back(std::string(text.data + prev, n - prev));
    return pieces;
}

}  // namespace hati
