/* hati — a command-line front end for the regular-expression engine.
 *
 * Usage:
 *   hati match    [opts] PATTERN SUBJECT       whole-string match, print groups
 *   hati search   [opts] PATTERN SUBJECT       leftmost search, print the match
 *   hati findall  [opts] PATTERN SUBJECT       every match, one per line
 *   hati replace  [opts] PATTERN REPL SUBJECT  substitute and print
 *   hati split    [opts] PATTERN SUBJECT       split on the pattern
 *   hati grep     [opts] PATTERN [FILE]        print matching lines (stdin default)
 *   hati color    [opts] PATTERN SUBJECT       print the subject with matches in colour
 *   hati glob     [opts] GLOB SUBJECT          test a shell glob against a string
 *   hati dump     [opts] PATTERN               disassemble the compiled program
 *   hati ast      [opts] PATTERN               print the parse tree
 *   hati canon    [opts] PATTERN               print a canonical re-rendering
 *   hati graph    [opts] PATTERN               emit the NFA as Graphviz DOT
 *   hati info     [opts] PATTERN               static analysis of the pattern
 *
 * Options:
 *   -i ignore case   -m multiline   -s dot-all   -x extended   -u unicode
 *   -A anchored      -n line numbers (grep)     -v invert (grep)
 *   -c count (grep)  -C N context (grep)        --engine backtrack|thread|dfa
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "analyze.h"
#include "error.h"
#include "generate.h"
#include "glob.h"
#include "grep.h"
#include "highlight.h"
#include "nfa.h"
#include "regex.h"
#include "render.h"
#include "replace.h"

using namespace hati;

namespace {

struct Options {
    unsigned flags = F_None;
    Engine engine = Engine::Auto;
    int context = 0;
    bool line_numbers = false;
    bool invert = false;
    bool count_only = false;
};

void print_match(const Match &m) {
    std::cout << "match: [" << m.begin() << ", " << m.end() << ") \"" << m.str(0) << "\"\n";
    for (size_t i = 1; i < m.size(); i++) {
        const Group &g = m.group(i);
        if (g.valid())
            std::cout << "  group " << i << ": [" << g.begin << ", " << g.end << ") \""
                      << m.str(i) << "\"\n";
        else
            std::cout << "  group " << i << ": <unset>\n";
    }
}

Engine parse_engine(const std::string &name) {
    if (name == "backtrack") return Engine::Backtrack;
    if (name == "thread") return Engine::Thread;
    if (name == "dfa") return Engine::Dfa;
    return Engine::Auto;
}

Regex build(const Options &opt, const std::string &pat) {
    Regex re = Regex::compile(pat, opt.flags);
    re.set_engine(opt.engine);
    return re;
}

int run_match(const Options &opt, const std::string &pat, const std::string &subj, bool whole) {
    Regex re = build(opt, pat);
    Match m;
    bool ok = whole ? re.match(subj, &m) : re.search(subj, &m);
    if (!ok) {
        std::cout << "no match\n";
        return 1;
    }
    print_match(m);
    return 0;
}

int run_findall(const Options &opt, const std::string &pat, const std::string &subj) {
    Regex re = build(opt, pat);
    std::vector<Match> all = re.find_all(subj);
    if (all.empty()) {
        std::cout << "no match\n";
        return 1;
    }
    for (const Match &m : all)
        std::cout << "[" << m.begin() << ", " << m.end() << ") \"" << m.str(0) << "\"\n";
    return 0;
}

int run_replace(const Options &opt, const std::string &pat, const std::string &repl,
                const std::string &subj) {
    Regex re = build(opt, pat);
    Substitutor sub(re, repl);
    std::cout << sub.replace_all(subj) << "\n";
    return 0;
}

int run_split(const Options &opt, const std::string &pat, const std::string &subj) {
    Regex re = build(opt, pat);
    for (const std::string &p : regex_split(re, subj)) std::cout << "\"" << p << "\"\n";
    return 0;
}

int run_color(const Options &opt, const std::string &pat, const std::string &subj) {
    Regex re = build(opt, pat);
    HighlightStyle style;
    style.color_groups = true;
    std::cout << highlight_all(re, subj, style) << "\n";
    return count_matches(re, subj) > 0 ? 0 : 1;
}

int run_glob(const Options &opt, const std::string &pattern, const std::string &subj) {
    (void)opt;
    Glob g(pattern);
    bool ok = g.matches(subj);
    std::cout << (ok ? "match" : "no match") << "\n";
    return ok ? 0 : 1;
}

std::string slurp(std::istream &in) {
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int run_grep(const Options &opt, const std::string &pat, const std::string &file) {
    Regex re = build(opt, pat);
    std::string content;
    if (file.empty()) {
        content = slurp(std::cin);
    } else {
        std::ifstream fin(file);
        if (!fin) {
            std::cerr << "hati: cannot open " << file << "\n";
            return 2;
        }
        content = slurp(fin);
    }
    GrepOptions gopt;
    gopt.before = opt.context;
    gopt.after = opt.context;
    gopt.line_numbers = opt.line_numbers;
    gopt.invert = opt.invert;
    gopt.count_only = opt.count_only;
    gopt.filename = file;
    Grep g(re, gopt);
    std::string out = g.run(content);
    std::cout << out;
    return g.count(content) > 0 ? 0 : 1;
}

int run_dump(const Options &opt, const std::string &pat) {
    Regex re = build(opt, pat);
    std::cout << re.disassemble();
    return 0;
}

int run_ast(const Options &opt, const std::string &pat) {
    std::cout << render_ast(pat, opt.flags);
    return 0;
}

int run_canon(const Options &opt, const std::string &pat) {
    std::cout << canonical(pat, opt.flags) << "\n";
    return 0;
}

int run_graph(const Options &opt, const std::string &pat) {
    Regex re = build(opt, pat);
    Nfa nfa(*re.program());
    std::cout << nfa.to_dot();
    return 0;
}

int run_gen(const Options &opt, const std::string &pat, int count) {
    Regex re = build(opt, pat);
    Generator gen(*re.program());
    for (const std::string &s : gen.many(count)) std::cout << s << "\n";
    return 0;
}

int run_info(const Options &opt, const std::string &pat) {
    Regex re = build(opt, pat);
    ProgramStats st = analyze(*re.program());
    std::cout << explain(*re.program()) << "\n";
    std::cout << "instructions: " << st.inst_count << "\n";
    std::cout << "capture groups: " << st.capture_count << "\n";
    std::cout << "classes: " << st.class_count << "\n";
    return 0;
}

void usage() {
    std::cerr <<
        "usage: hati <command> [options] ...\n"
        "commands: match search findall replace split grep color glob\n"
        "          dump ast canon graph info gen\n"
        "options:  -i -m -s -x -u -A -n -v -c -C N  --engine backtrack|thread|dfa\n";
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        usage();
        return 2;
    }
    std::string cmd = argv[1];

    Options opt;
    std::vector<std::string> pos;
    for (int i = 2; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--engine" && i + 1 < argc) {
            opt.engine = parse_engine(argv[++i]);
        } else if (a == "-C" && i + 1 < argc) {
            opt.context = std::atoi(argv[++i]);
        } else if (a.size() >= 2 && a[0] == '-' && a[1] != '-') {
            for (size_t k = 1; k < a.size(); k++) {
                switch (a[k]) {
                    case 'i': opt.flags = opt.flags | F_IgnoreCase; break;
                    case 'm': opt.flags = opt.flags | F_Multiline; break;
                    case 's': opt.flags = opt.flags | F_DotAll; break;
                    case 'x': opt.flags = opt.flags | F_Extended; break;
                    case 'u': opt.flags = opt.flags | F_Unicode; break;
                    case 'A': opt.flags = opt.flags | F_Anchored; break;
                    case 'n': opt.line_numbers = true; break;
                    case 'v': opt.invert = true; break;
                    case 'c': opt.count_only = true; break;
                    default:
                        std::cerr << "hati: unknown flag -" << a[k] << "\n";
                        return 2;
                }
            }
        } else {
            pos.push_back(a);
        }
    }

    try {
        if (cmd == "match" && pos.size() == 2) return run_match(opt, pos[0], pos[1], true);
        if (cmd == "search" && pos.size() == 2) return run_match(opt, pos[0], pos[1], false);
        if (cmd == "findall" && pos.size() == 2) return run_findall(opt, pos[0], pos[1]);
        if (cmd == "replace" && pos.size() == 3) return run_replace(opt, pos[0], pos[1], pos[2]);
        if (cmd == "split" && pos.size() == 2) return run_split(opt, pos[0], pos[1]);
        if (cmd == "color" && pos.size() == 2) return run_color(opt, pos[0], pos[1]);
        if (cmd == "glob" && pos.size() == 2) return run_glob(opt, pos[0], pos[1]);
        if (cmd == "grep" && pos.size() >= 1) return run_grep(opt, pos[0], pos.size() > 1 ? pos[1] : "");
        if (cmd == "dump" && pos.size() == 1) return run_dump(opt, pos[0]);
        if (cmd == "ast" && pos.size() == 1) return run_ast(opt, pos[0]);
        if (cmd == "canon" && pos.size() == 1) return run_canon(opt, pos[0]);
        if (cmd == "graph" && pos.size() == 1) return run_graph(opt, pos[0]);
        if (cmd == "info" && pos.size() == 1) return run_info(opt, pos[0]);
        if (cmd == "gen" && pos.size() >= 1)
            return run_gen(opt, pos[0], pos.size() > 1 ? std::atoi(pos[1].c_str()) : 5);
    } catch (const CompileError &e) {
        std::cerr << "hati: " << e.what();
        if (e.offset() != CompileError::npos) std::cerr << " at offset " << e.offset();
        std::cerr << "\n";
        return 2;
    }

    usage();
    return 2;
}
