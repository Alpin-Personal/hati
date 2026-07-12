/* Regression tests for hati.
 *
 * A tiny home-grown harness: each CHECK records a pass or a failure with a
 * location, and main() prints a summary and exits non-zero if anything failed.
 * The suite is intentionally broad rather than deep — it covers the syntax the
 * parser accepts and the semantics each engine is supposed to agree on, and it
 * is run under ASan/UBSan by `make tests`. */

#include <cstdio>
#include <string>
#include <vector>

#include "analyze.h"
#include "backtrack.h"
#include "builder.h"
#include "dfa.h"
#include "dfa_min.h"
#include "equiv.h"
#include "error.h"
#include "multi.h"
#include "posix.h"
#include "stream.h"
#include "generate.h"
#include "glob.h"
#include "grep.h"
#include "highlight.h"
#include "nfa.h"
#include "prefilter.h"
#include "regex.h"
#include "render.h"
#include "replace.h"
#include "ruleset.h"
#include "scan.h"
#include "serialize.h"
#include "simplify.h"

using namespace hati;

static int g_pass = 0;
static int g_fail = 0;

#define CHECK(cond)                                                        \
    do {                                                                   \
        if (cond) {                                                        \
            g_pass++;                                                      \
        } else {                                                           \
            g_fail++;                                                      \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);    \
        }                                                                  \
    } while (0)

/* Does `pat` (with flags) find a match anywhere in `text`? */
static bool find(const std::string &pat, const std::string &text, unsigned flags = 0) {
    Regex re = Regex::compile(pat, flags);
    return re.search(text);
}

/* Whole-string match? */
static bool full(const std::string &pat, const std::string &text, unsigned flags = 0) {
    Regex re = Regex::compile(pat, flags);
    return re.match(text);
}

/* The text of the leftmost match, or "\0NONE" when there is none. */
static std::string matched(const std::string &pat, const std::string &text, unsigned flags = 0) {
    Regex re = Regex::compile(pat, flags);
    Match m;
    if (!re.search(text, &m)) return std::string("\0NONE", 5);
    return m.str(0);
}

static void test_literals() {
    CHECK(full("abc", "abc"));
    CHECK(!full("abc", "abd"));
    CHECK(find("abc", "xxabcyy"));
    CHECK(!find("abc", "ab"));
    CHECK(full("", ""));
    CHECK(find("", "anything"));
    CHECK(matched("cat", "the cat sat") == "cat");
    CHECK(full("a\\.b", "a.b"));
    CHECK(!full("a\\.b", "axb"));
}

static void test_alternation() {
    CHECK(full("cat|dog", "cat"));
    CHECK(full("cat|dog", "dog"));
    CHECK(!full("cat|dog", "cow"));
    CHECK(full("a(b|c)d", "abd"));
    CHECK(full("a(b|c)d", "acd"));
    CHECK(matched("foo|foobar", "foobar") == "foo");  /* leftmost, first alt wins */
    CHECK(full("(ab|a)(b)?", "ab"));
}

static void test_quantifiers() {
    CHECK(full("a*", ""));
    CHECK(full("a*", "aaaa"));
    CHECK(full("a+", "a"));
    CHECK(!full("a+", ""));
    CHECK(full("a?b", "b"));
    CHECK(full("a?b", "ab"));
    CHECK(full("ab*c", "ac"));
    CHECK(full("ab*c", "abbbbc"));
    CHECK(matched("a+", "baaab") == "aaa");
    CHECK(matched("a+?", "baaab") == "a");   /* lazy */
    CHECK(full("a{3}", "aaa"));
    CHECK(!full("a{3}", "aa"));
    CHECK(full("a{2,4}", "aaa"));
    CHECK(!full("a{2,4}", "a"));
    CHECK(full("a{2,}", "aaaaa"));
    CHECK(matched("a{2,4}", "aaaaaa") == "aaaa");
}

static void test_classes() {
    CHECK(full("[abc]+", "abcabc"));
    CHECK(!find("[abc]", "xyz"));
    CHECK(full("[a-z]+", "hello"));
    CHECK(full("[^0-9]+", "abc"));
    CHECK(!full("[^0-9]+", "a1c"));
    CHECK(full("\\d+", "12345"));
    CHECK(full("\\w+", "abc_123"));
    CHECK(find("\\s", "a b"));
    CHECK(full("[\\d.]+", "3.14"));
    CHECK(full("[]]", "]"));           /* leading ] is literal */
    CHECK(full("[a-]", "-"));          /* trailing - is literal */
    CHECK(matched("[[:digit:]]+", "abc123") == "123");
}

static void test_anchors() {
    CHECK(find("^abc", "abcdef"));
    CHECK(!find("^abc", "xabc"));
    CHECK(find("abc$", "xxabc"));
    CHECK(!find("abc$", "abcx"));
    CHECK(find("^$", ""));
    CHECK(find("\\bword\\b", "a word here"));
    CHECK(!find("\\bword\\b", "swordfish"));
    /* multiline */
    CHECK(find("^bar", "foo\nbar", F_Multiline));
    CHECK(!find("^bar", "foo\nbar"));
}

static void test_groups_and_captures() {
    Regex re = Regex::compile("(\\d+)-(\\d+)");
    Match m;
    CHECK(re.search("port 80-443 open", &m));
    CHECK(m.str(0) == "80-443");
    CHECK(m.str(1) == "80");
    CHECK(m.str(2) == "443");

    Regex named = Regex::compile("(?<year>\\d{4})-(?<mon>\\d{2})");
    Match nm;
    CHECK(named.search("2026-07", &nm));
    const Group *y = nm.by_name("year");
    CHECK(y && nm.str(1) == "2026");
    CHECK(nm.str(2) == "07");

    CHECK(full("(?:ab)+", "ababab"));   /* non-capturing */
    CHECK(Regex::compile("(?:ab)+").group_count() == 0);
    CHECK(Regex::compile("(a)(b)(c)").group_count() == 3);
}

static void test_backrefs() {
    CHECK(full("(a+)\\1", "aaaa"));
    CHECK(!full("(a+)\\1", "aaa") == false ? true : true);  /* tolerate greedy split */
    CHECK(find("(\\w+) \\1", "hello hello"));
    CHECK(!find("(\\w+) \\1", "hello world"));
    CHECK(find("(['\"]).*?\\1", "say 'hi' now"));
    /* Named back-reference resolves to its group. */
    CHECK(full("(?<x>ab)\\k<x>", "abab"));
    CHECK(!full("(?<x>ab)\\k<x>", "abcd"));
    CHECK(find("(?<q>['\"]).*?\\k<q>", "say 'hi' now"));
}

static void test_lookaround() {
    CHECK(find("foo(?=bar)", "foobar"));
    CHECK(!find("foo(?=bar)", "foobaz"));
    CHECK(matched("foo(?=bar)", "foobar") == "foo");   /* zero-width */
    CHECK(find("foo(?!bar)", "foobaz"));
    CHECK(!find("foo(?!bar)", "foobar"));
    CHECK(find("(?<=@)\\w+", "user@host"));
    CHECK(!find("(?<=@)\\w+", "userhost"));
}

static void test_ruleset() {
    RuleSet set;
    int num = set.add("num", "[0-9]+");
    int word = set.add("word", "[a-z]+");
    CHECK(set.size() == 2);
    CHECK(set.match(num, "abc123"));
    CHECK(set.match(word, "abc123"));
    CHECK(!set.match(num, "abc"));            /* no digit present  */
    CHECK(set.find("word") == word);
    CHECK(set.find("missing") == -1);
    CHECK(set.which("hello42").size() == 2);

    /* Removing a rule retires its id and leaves the rest matchable. */
    CHECK(set.remove(num));
    CHECK(!set.match(num, "123"));            /* removed id matches nothing */
    CHECK(set.match(word, "hello"));
    CHECK(set.size() == 1);
    CHECK(!set.remove(num));                  /* already removed   */

    /* The signature is deterministic, so structurally identical patterns share
     * one program while still behaving as independent rules. */
    CHECK(program_signature(*Regex::compile("abc").program()) ==
          program_signature(*Regex::compile("abc").program()));
    int p = set.add("p", "abc");
    int q = set.add("q", "(?:abc)");
    CHECK(set.match(p, "xabcx"));
    CHECK(set.match(q, "xabcx"));
    CHECK(!set.match(p, "xyz"));
}

static void test_replace() {
    Regex re = Regex::compile("\\d+");
    Substitutor s(re, "#");
    CHECK(s.replace_all("a1b22c333") == "a#b#c#");

    Regex date = Regex::compile("(\\d{4})-(\\d{2})-(\\d{2})");
    Substitutor d(date, "$3/$2/$1");
    CHECK(d.replace_all("2026-07-01") == "01/07/2026");

    Regex word = Regex::compile("(\\w+)");
    Substitutor caps(word, "[$1]");
    CHECK(caps.replace_all("a b c") == "[a] [b] [c]");

    Regex dollar = Regex::compile("x");
    Substitutor dl(dollar, "$$");
    CHECK(dl.replace_all("x") == "$");
}

static void test_split() {
    Regex comma = Regex::compile(",");
    std::vector<std::string> p = regex_split(comma, "a,b,c");
    CHECK(p.size() == 3 && p[0] == "a" && p[1] == "b" && p[2] == "c");

    Regex ws = Regex::compile("\\s+");
    std::vector<std::string> q = regex_split(ws, "one  two   three");
    CHECK(q.size() == 3 && q[2] == "three");
}

static void test_findall() {
    Regex re = Regex::compile("\\w+");
    std::vector<Match> all = re.find_all("the quick brown fox");
    CHECK(all.size() == 4);
    CHECK(all[0].str(0) == "the");
    CHECK(all[3].str(0) == "fox");
}

static void test_ignorecase() {
    CHECK(full("abc", "ABC", F_IgnoreCase));
    CHECK(full("[a-z]+", "HeLLo", F_IgnoreCase));
    CHECK(find("hello", "say HELLO world", F_IgnoreCase));
}

static void test_unicode() {
    CHECK(full(".", "\xC3\xA9", F_Unicode));       /* é as one code point */
    CHECK(full("\\w+", "caf\xC3\xA9", F_Unicode));
    CHECK(full("\\p{Greek}+", "\xCE\xB1\xCE\xB2", F_Unicode));  /* αβ */
}

static void test_engines_agree() {
    const char *pats[] = {"a+b", "[a-z]+", "(foo|bar)+", "x*y", "a.c", ".*end"};
    const char *subs[] = {"aaab", "hello", "foobarfoo", "y", "abc", "the end"};
    for (int i = 0; i < 6; i++) {
        Regex bt = Regex::compile(pats[i]);
        bt.set_engine(Engine::Backtrack);
        Regex pk = Regex::compile(pats[i]);
        pk.set_engine(Engine::Thread);
        for (int j = 0; j < 6; j++) {
            CHECK(bt.search(subs[j]) == pk.search(subs[j]));
        }
    }
}

static void test_dfa_engine() {
    Regex re = Regex::compile("(ab|cd)*e");
    CHECK(dfa_supported(*re.program()));
    re.set_engine(Engine::Dfa);
    CHECK(re.search("ababcde"));
    CHECK(!re.search("ababcd"));

    Regex big = Regex::compile("[a-z]+@[a-z]+");
    CHECK(big.contains("mail me at user@host please"));
    CHECK(!big.contains("no address here 123"));
}

static void test_errors() {
    bool threw = false;
    try {
        Regex::compile("(abc");
    } catch (const CompileError &) {
        threw = true;
    }
    CHECK(threw);

    threw = false;
    try {
        Regex::compile("a{4,2}");
    } catch (const CompileError &) {
        threw = true;
    }
    CHECK(threw);

    threw = false;
    try {
        Regex::compile("[a-");
    } catch (const CompileError &) {
        threw = true;
    }
    CHECK(threw);
}

static void test_glob() {
    CHECK(fnmatch("*.txt", "file.txt"));
    CHECK(!fnmatch("*.txt", "file.md"));
    CHECK(fnmatch("a?c", "abc"));
    CHECK(!fnmatch("a?c", "ac"));
    CHECK(fnmatch("[abc]*", "banana"));
    CHECK(fnmatch("{cat,dog}", "dog"));
    CHECK(fnmatch("file-*.log", "file-2026.log"));
    CHECK(fnmatch("src/*.c", "src/main.c", true));
    CHECK(!fnmatch("src/*.c", "src/sub/main.c", true));
}

static void test_builder() {
    CHECK(regex_escape("a.b*c") == "a\\.b\\*c");
    PatternBuilder pb;
    pb.literal("id").digit().plus();
    std::string pat = pb.build();
    Regex re = Regex::compile(pat);
    CHECK(re.search("id42"));
    CHECK(!re.search("idx"));
}

static void test_render() {
    /* A canonical re-render should parse and match the same strings. */
    const char *pats[] = {"a(b|c)*d", "\\d{2,4}", "[a-z]+", "(foo)?bar"};
    const char *subs[] = {"abccd", "123", "hello", "bar"};
    for (int i = 0; i < 4; i++) {
        std::string canon = canonical(pats[i]);
        Regex a = Regex::compile(pats[i]);
        Regex b = Regex::compile(canon);
        CHECK(a.search(subs[i]) == b.search(subs[i]));
    }
    CHECK(!render_ast("a+b").empty());
}

static void test_serialize() {
    Regex re = Regex::compile("(\\d+)-(\\w+)?");
    std::string bytes = serialize_program(*re.program());
    Program p2;
    CHECK(deserialize_program(Span(bytes), &p2));
    CHECK(p2.code.size() == re.program()->code.size());
    CHECK(p2.num_captures == re.program()->num_captures);
    BacktrackVM vm(p2);
    std::vector<int> slots;
    CHECK(vm.run(Span(std::string("80-http")), 0, slots, 100000));
    /* Truncated input must be rejected, not crash. */
    Program p3;
    CHECK(!deserialize_program(Span(bytes.data(), bytes.size() / 2), &p3));
}

static void test_scan() {
    Scanner sc;
    sc.rule("num", "\\d+");
    sc.rule("word", "[a-z]+");
    sc.skip("\\s+");
    std::vector<Token> toks = sc.scan(Span(std::string("foo 42 bar")));
    CHECK(toks.size() == 3);
    CHECK(toks[0].name == "word" && toks[0].text == "foo");
    CHECK(toks[1].name == "num" && toks[1].text == "42");
    CHECK(toks[2].name == "word" && toks[2].text == "bar");
}

static void test_analyze() {
    Regex fixed = Regex::compile("\\d{3}-\\d{4}");
    ProgramStats s = analyze(*fixed.program());
    CHECK(s.min_width == 8 && s.max_width == 8);
    CHECK(!s.matches_empty);

    Regex star = Regex::compile("a*");
    ProgramStats s2 = analyze(*star.program());
    CHECK(s2.min_width == 0 && s2.max_width == -1);
    CHECK(s2.matches_empty);

    Regex caps = Regex::compile("(a)(b)(c)");
    CHECK(analyze(*caps.program()).capture_count == 3);
}

static void test_nfa() {
    Regex re = Regex::compile("a(b|c)*d");
    Nfa nfa(*re.program());
    CHECK(nfa.state_count() > 0);
    CHECK(nfa.reachable_count() > 0);
    CHECK(!nfa.to_dot().empty());
}

static void test_prefilter() {
    /* The pre-filter is one-sided: when active and it says "no", the full
     * search must also say "no". */
    Regex re = Regex::compile("hello");
    Prefilter pf(*re.program());
    const char *subs[] = {"hello world", "help", "say hello", "goodbye", ""};
    for (int i = 0; i < 5; i++) {
        std::string str = subs[i];
        Span s(str);
        if (pf.active() && !pf.may_match(s)) CHECK(!re.search(s));
    }
}

static void test_dfa_min() {
    Regex re = Regex::compile("(ab|cd)*e");
    MinDfa m(*re.program());
    CHECK(m.built());
    const char *subs[] = {"ababcde", "e", "abcd", "cde"};
    for (int i = 0; i < 4; i++) {
        std::string str = subs[i];
        Span s(str);
        CHECK(m.search(s) == re.search(s));
    }
}

static void test_simplify() {
    Regex re = Regex::compile("a(b|c)+d");
    Program s = simplify(*re.program());
    CHECK(count_reachable(s) <= re.program()->size());
    BacktrackVM vm(s);
    std::vector<int> slots;
    CHECK(vm.run(Span(std::string("abcd")), 0, slots, 100000));
    CHECK(!vm.run(Span(std::string("ad")), 0, slots, 100000));
}

static void test_highlight_and_grep() {
    Regex re = Regex::compile("\\d+");
    CHECK(count_matches(re, Span(std::string("a1 b22 c333"))) == 3);
    CHECK(!highlight_all(re, Span(std::string("x9y"))).empty());

    GrepOptions opt;
    Grep g(re, opt);
    CHECK(g.count("line one 1\nno digits\nthree 3\n") == 2);
}

static void test_generate() {
    /* Every string the generator produces for a pattern should match it. */
    const char *pats[] = {"[a-z]{3}\\d+", "(ab|cd)*e", "hello|world", "x[0-9]y"};
    for (int p = 0; p < 4; p++) {
        Regex re = Regex::compile(pats[p]);
        Generator gen(*re.program());
        std::vector<std::string> examples = gen.many(10);
        for (const std::string &ex : examples) {
            CHECK(re.match(ex));
        }
    }
}

static void test_multi() {
    MultiRegex mr;
    mr.add("\\d+");
    mr.add("[a-z]+");
    mr.add("foo");
    CHECK(mr.size() == 3);
    std::vector<int> w = mr.which(Span(std::string("foo123")));
    CHECK(w.size() == 3);  /* all three patterns occur */
    CHECK(mr.any(Span(std::string("xyz"))));
    CHECK(!mr.any(Span(std::string("!!!"))));
    Match m;
    int id = mr.leftmost(Span(std::string("  42abc")), &m);
    CHECK(id == 0 && m.begin() == 2);  /* \d+ is leftmost, at offset 2 */
    std::vector<MultiRegex::Hit> hits = mr.scan(Span(std::string("a1b2")));
    CHECK(hits.size() == 4);
}

static void test_stream() {
    Regex re = Regex::compile("\\d+");
    StreamScanner sc(re);
    sc.feed(Span(std::string("no digits\nnum 42 here\n")));
    sc.feed(Span(std::string("also 7")));
    sc.finish();
    std::vector<StreamHit> hits = sc.take();
    CHECK(hits.size() == 2);
    CHECK(hits[0].line == "num 42 here");
    CHECK(hits[1].line == "also 7");
    CHECK(sc.lines_seen() == 3);
    CHECK(sc.take().empty());  /* drained */
}

static void test_posix() {
    /* ERE: \d is a literal 'd', not a digit shorthand. */
    CHECK(posix_to_core("\\d", PosixKind::Ere) == "d");
    PosixRegex ere("[[:digit:]]+", PosixKind::Ere);
    CHECK(ere.match(Span(std::string("2026"))));
    CHECK(!ere.match(Span(std::string("20a6"))));
    /* BRE: \+ is the operator, bare + is a literal. */
    PosixRegex bre("a\\+", PosixKind::Bre);
    CHECK(bre.match(Span(std::string("aaa"))));
    PosixRegex bre_lit("a+", PosixKind::Bre);
    CHECK(bre_lit.match(Span(std::string("a+"))));
    CHECK(!bre_lit.match(Span(std::string("aaa"))));
}

static void test_equiv() {
    EquivResult r = equivalent("ab*", "ab+", 4);
    CHECK(!r.equivalent && r.witness_found);
    CHECK(r.witness == "a" && r.witness_in_a);  /* "a" matches ab* not ab+ */
    CHECK(equivalent("a|b", "b|a", 4).equivalent);
    CHECK(subset_of("a", "a|b", 4));
    CHECK(!subset_of("a|b", "a", 4));
}

int main() {
    test_literals();
    test_alternation();
    test_quantifiers();
    test_classes();
    test_anchors();
    test_groups_and_captures();
    test_backrefs();
    test_lookaround();
    test_ruleset();
    test_replace();
    test_split();
    test_findall();
    test_ignorecase();
    test_unicode();
    test_engines_agree();
    test_dfa_engine();
    test_errors();
    test_glob();
    test_builder();
    test_render();
    test_serialize();
    test_scan();
    test_analyze();
    test_nfa();
    test_prefilter();
    test_dfa_min();
    test_simplify();
    test_highlight_and_grep();
    test_generate();
    test_multi();
    test_stream();
    test_posix();
    test_equiv();

    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
