# hati

> **Note:** This is a security-testing project and may contain deliberate
> memory-safety bugs. Do not use it in production.

hati is a small regular-expression engine written in C++. It compiles a
pattern once and then matches it with whichever of three execution engines
best fits the pattern:

- a **backtracking** matcher that supports capturing groups, back-references
  and look-around,
- a **thread-based NFA** simulation that runs in time linear in the subject length and
  still recovers capture positions, and
- a lazily-built **DFA** for the common case of a capture-free search, which
  visits each input byte exactly once.

The public API picks an engine automatically, but the choice can be forced.

## Pipeline

A pattern flows through four stages:

```
pattern text ─▶ lexer/parser ─▶ AST ─▶ compiler ─▶ Program ─▶ engine
```

The parser (`src/parser.cpp`) is a recursive-descent reader for a
Perl-style grammar. It produces a flat AST (`src/ast.h`) whose nodes refer
to one another by index. The compiler (`src/compiler.cpp`) lowers the tree into
a Thompson-style instruction program (`src/program.h`), and the optimizer
(`src/optimizer.cpp`) annotates it with anchoring and literal-prefix hints. The
engines live in `src/backtrack.cpp`, `src/thread.cpp` and `src/dfa.cpp`.

Around that core are a few conveniences: substitution and splitting
(`src/replace.cpp`), shell-glob translation (`src/glob.cpp`), a programmatic
pattern builder (`src/builder.cpp`), an Aho-Corasick pre-filter
(`src/prefilter.cpp`), a compiled-program (de)serializer (`src/serialize.cpp`),
a rule-based scanner (`src/scan.cpp`) and static analysis (`src/analyze.cpp`).

## Building

```
make            # build the hati command-line tool
make tests      # build and run the regression suite under ASan/UBSan
make fuzz       # build the libFuzzer harnesses (needs clang)
```

The default compiler is `clang++`; override with `make CXX=g++` for a plain
build (the fuzz target needs clang's libFuzzer).

## Command line

```
hati search  '(\d+)-(\d+)' 'ports 80-443'
hati findall '\w+'         'the quick brown fox'
hati replace '\d+' '#'     'a1b22c333'
hati split   '\s+'         'one two   three'
hati grep    -i 'error'    server.log
hati dump    'a(b|c)*d'
```

Flags: `-i` ignore case, `-m` multiline, `-s` dot-all, `-x` free-spacing,
`-u` Unicode, `-A` anchored. `--engine backtrack|thread|dfa` forces an engine.

## Supported syntax

Literals and `.`; character classes `[...]`, ranges, negation, POSIX classes
`[[:alpha:]]`, shorthands `\d \w \s` and their negations, Unicode properties
`\p{L}`; anchors `^ $ \A \z \b \B`; groups `(...)`, `(?:...)`, named
`(?<name>...)`; alternation `|`; greedy, lazy and possessive quantifiers
`* + ? {m,n}`; back-references `\1`, `\k<name>`; and look-around `(?=) (?!)
(?<=) (?<!)`.

## Status

hati is a personal project and its own code — not a wrapper over another
library. It aims to be readable first and fast second.
