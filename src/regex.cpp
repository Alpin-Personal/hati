#include "regex.h"

#include <cstring>

#include "backtrack.h"
#include "compiler.h"
#include "dfa.h"
#include "optimizer.h"
#include "parser.h"
#include "thread.h"

namespace hati {

Regex Regex::compile(const std::string &pattern, unsigned flags) {
    Ast ast;
    Parser parser(pattern, flags);
    parser.parse(ast);

    std::shared_ptr<Program> prog(new Program());
    Compiler compiler(ast, flags);
    compiler.compile(*prog);
    optimize(*prog);

    Regex re;
    re.prog_ = prog;
    re.pattern_ = pattern;
    return re;
}

unsigned Regex::parse_flags(const std::string &letters) {
    unsigned f = F_None;
    for (char c : letters) {
        switch (c) {
            case 'i': f = f | F_IgnoreCase; break;
            case 'm': f = f | F_Multiline; break;
            case 's': f = f | F_DotAll; break;
            case 'U': f = f | F_Ungreedy; break;
            case 'x': f = f | F_Extended; break;
            case 'u': f = f | F_Unicode; break;
            case 'A': f = f | F_Anchored; break;
            default: break;
        }
    }
    return f;
}

/* Route a single anchored run to the engine best suited to the pattern. */
bool Regex::run_engine(Span text, int start, std::vector<int> &slots) const {
    Engine e = engine_;
    if (e == Engine::Auto) {
        if (prog_->needs_backtrack)
            e = Engine::Backtrack;
        else
            e = Engine::Thread;
    }
    switch (e) {
        case Engine::Dfa: {
            if (!dfa_supported(*prog_)) {
                BacktrackVM vm(*prog_);
                return vm.run(text, start, slots, 2000000);
            }
            Dfa dfa(*prog_);
            int end = dfa.run(text, start);
            if (end < 0) return false;
            slots.assign(prog_->slot_count(), -1);
            slots[0] = start;
            slots[1] = end;
            return true;
        }
        case Engine::Thread: {
            ThreadVM vm(*prog_);
            return vm.run(text, start, slots);
        }
        case Engine::Backtrack:
        default: {
            BacktrackVM vm(*prog_);
            return vm.run(text, start, slots, 2000000);
        }
    }
}

bool Regex::search_from(Span text, int from, Match *out) const {
    if (!prog_) return false;
    int n = static_cast<int>(text.size);
    std::vector<int> slots;

    for (int start = from; start <= n; start++) {
        /* Honour a literal-prefix hint: skip start positions that cannot begin
         * a match.  Only valid for byte-oriented patterns. */
        if (!prog_->required_prefix.empty() && !has_flag(prog_->flags, F_Unicode)) {
            const std::string &pfx = prog_->required_prefix;
            if (start + static_cast<int>(pfx.size()) > n) return false;
            if (std::memcmp(text.data + start, pfx.data(), pfx.size()) != 0) {
                if (prog_->anchored_begin) return false;
                continue;
            }
        }
        if (run_engine(text, start, slots)) {
            if (out) {
                out->set_subject(text);
                out->set_slots(slots);
                out->set_names(prog_->group_names);
            }
            return true;
        }
        if (prog_->anchored_begin) break;
    }
    return false;
}

bool Regex::search(Span text, Match *out) const { return search_from(text, 0, out); }

bool Regex::match(Span text, Match *out) const {
    if (!prog_) return false;
    Match m;
    if (!search_from(text, 0, &m)) return false;
    /* A whole-string match must span the entire subject. */
    if (m.begin() != 0 || m.end() != static_cast<int>(text.size)) {
        /* Retry anchored so a shorter leftmost match does not mask a full one:
         * the backtracker already returns the leftmost-greedy match from 0, so
         * a full-width match, if any, is what we got. */
        return false;
    }
    if (out) *out = m;
    return true;
}

std::vector<Match> Regex::find_all(Span text) const {
    std::vector<Match> result;
    if (!prog_) return result;
    int n = static_cast<int>(text.size);
    int from = 0;
    while (from <= n) {
        Match m;
        if (!search_from(text, from, &m)) break;
        result.push_back(m);
        int e = m.end();
        /* Advance past the match; step at least one byte to make progress on an
         * empty match. */
        from = (e > m.begin()) ? e : from + 1;
    }
    return result;
}

bool Regex::contains(Span text) const {
    if (!prog_) return false;
    if (dfa_supported(*prog_) && !prog_->anchored_begin) {
        Dfa dfa(*prog_);
        int n = static_cast<int>(text.size);
        for (int start = 0; start <= n; start++) {
            if (dfa.run(text, start) >= 0) return true;
        }
        return false;
    }
    return search(text, nullptr);
}

std::string Regex::disassemble() const {
    return prog_ ? prog_->disassemble() : std::string();
}

}  // namespace hati
