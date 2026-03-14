/* Unicode support tables for hati.
 *
 * This file holds the hand-maintained slice of the Unicode Character Database
 * that the engine needs.  Rather than generate a full UCD dump we keep a small
 * set of ranges covering the scripts and categories that show up in real
 * patterns: ASCII, Latin-1, Greek, Cyrillic, plus enough of the CJK, Hangul,
 * Hebrew and Arabic blocks to make \p{L}, \p{Han} and friends behave.
 *
 * The case-mapping and folding routines are deliberately arithmetic where the
 * block layout allows it (the ASCII, Greek and Cyrillic blocks all have the
 * upper and lower halves a fixed distance apart).  Latin-1 is mostly regular
 * too, with a couple of holes at the multiplication and division signs.
 *
 * Everything outside the covered ranges maps to itself, which keeps the
 * matcher's Unicode mode a strict superset of its ASCII behaviour. */

#include "unicode.h"

#include "charset.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace hati {

namespace {

/* A closed inclusive range of code points.  We reuse the same little struct
 * for every category/script table below and walk them with a shared helper. */
struct Span {
    uint32_t lo;
    uint32_t hi;
};

/* Copy a table of spans into a CharSet and normalise it.  Every category and
 * script builder ends the same way, so this keeps the call sites to one line. */
void fill(CharSet *out, const Span *spans, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        out->add_range(spans[i].lo, spans[i].hi);
    }
    out->normalize();
}

template <size_t N>
void fill(CharSet *out, const Span (&spans)[N]) {
    fill(out, spans, N);
}

/* -------- ASCII ---------------------------------------------------------- */

bool is_ascii_upper(uint32_t c) { return c >= 'A' && c <= 'Z'; }
bool is_ascii_lower(uint32_t c) { return c >= 'a' && c <= 'z'; }

/* -------- Latin-1 supplement --------------------------------------------- */
/*
 * The letters in the Latin-1 supplement come in two contiguous runs 0x20
 * apart: uppercase 0xC0..0xDE and lowercase 0xE0..0xFE.  The regularity is
 * broken in exactly two places, though: 0xD7 is MULTIPLICATION SIGN (a math
 * symbol, not a capital letter) and 0xF7 is DIVISION SIGN.  We special-case
 * those so the arithmetic offset stays valid for every genuine letter.
 */

bool is_latin1_upper(uint32_t c) { return c >= 0xC0 && c <= 0xDE && c != 0xD7; }
bool is_latin1_lower(uint32_t c) { return c >= 0xE0 && c <= 0xFE && c != 0xF7; }

/* -------- Greek block ---------------------------------------------------- */
/*
 * The monotonic capitals ALPHA..OMEGA sit at 0x391..0x3A9 and the matching
 * small letters alpha..omega at 0x3B1..0x3C9, a constant +0x20 apart.  The
 * two reserved slots inside the capital run (0x3A2) have no letter, and the
 * lower run has some extra finals we do not need for folding, so we bound the
 * checks to the 24-letter classical alphabet only.
 */

bool is_greek_upper(uint32_t c) { return c >= 0x391 && c <= 0x3A9 && c != 0x3A2; }
bool is_greek_lower(uint32_t c) { return c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2; }

/* -------- Cyrillic block ------------------------------------------------- */
/*
 * Cyrillic is laid out in two mirrored halves.  The main alphabet A..YA runs
 * 0x410..0x42F (capitals) and 0x430..0x44F (small), +0x20 apart.  The archaic
 * / extended letters that precede it, 0x400..0x40F (capitals) and
 * 0x450..0x45F (small), are +0x50 apart instead.  Both offsets are exact, so
 * no table is required.
 */

bool is_cyrillic_main_upper(uint32_t c) { return c >= 0x410 && c <= 0x42F; }
bool is_cyrillic_main_lower(uint32_t c) { return c >= 0x430 && c <= 0x44F; }
bool is_cyrillic_ext_upper(uint32_t c) { return c >= 0x400 && c <= 0x40F; }
bool is_cyrillic_ext_lower(uint32_t c) { return c >= 0x450 && c <= 0x45F; }

}  // namespace

/* ========================================================================= *
 *  Case mapping
 * ========================================================================= */

uint32_t unicode_to_lower(uint32_t cp) {
    if (is_ascii_upper(cp)) return cp + 0x20;
    if (is_latin1_upper(cp)) return cp + 0x20;
    if (is_greek_upper(cp)) return cp + 0x20;
    if (is_cyrillic_main_upper(cp)) return cp + 0x20;
    if (is_cyrillic_ext_upper(cp)) return cp + 0x50;
    return cp;
}

uint32_t unicode_to_upper(uint32_t cp) {
    if (is_ascii_lower(cp)) return cp - 0x20;
    if (is_latin1_lower(cp)) return cp - 0x20;
    if (is_greek_lower(cp)) return cp - 0x20;
    if (is_cyrillic_main_lower(cp)) return cp - 0x20;
    if (is_cyrillic_ext_lower(cp)) return cp - 0x50;
    return cp;
}

/* ========================================================================= *
 *  Simple case folding
 * ========================================================================= *
 *
 * The "orbit" of a code point is the set of code points that fold together.
 * For the blocks hati covers every orbit has exactly two members — an upper
 * and a lower form — so folding is just "swap to the other case".  Callers
 * loop applying unicode_simple_fold until the value repeats, which for a
 * two-element orbit means one step to the sibling and a second step back.
 *
 * We express it directly in terms of the to_upper/to_lower helpers: if a code
 * point is an uppercase letter we return its lowercase partner, and vice
 * versa.  Anything without a case mapping is its own orbit and returns itself.
 */

uint32_t unicode_simple_fold(uint32_t cp) {
    /* Uppercase forms fold to their lowercase sibling. */
    if (is_ascii_upper(cp) || is_latin1_upper(cp) || is_greek_upper(cp) ||
        is_cyrillic_main_upper(cp) || is_cyrillic_ext_upper(cp)) {
        return unicode_to_lower(cp);
    }
    /* Lowercase forms fold back up to the uppercase sibling. */
    if (is_ascii_lower(cp) || is_latin1_lower(cp) || is_greek_lower(cp) ||
        is_cyrillic_main_lower(cp) || is_cyrillic_ext_lower(cp)) {
        return unicode_to_upper(cp);
    }
    /* Uncased: the orbit is the singleton {cp}. */
    return cp;
}

/* ========================================================================= *
 *  General categories
 * ========================================================================= *
 *
 * These are deliberately coarse.  A production engine would carry the full
 * per-code-point category table; hati carries just the ranges that make the
 * common properties useful.  Where a category is genuinely a union of several
 * blocks (letters, for instance) we spell the blocks out as a span table so
 * the intent stays readable.
 */

namespace {

/* Lu — uppercase letters across the covered blocks. */
const Span kUppercase[] = {
    {'A', 'Z'},        /* Basic Latin capitals */
    {0xC0, 0xD6},      /* Latin-1 capitals, first run (before MULTIPLICATION) */
    {0xD8, 0xDE},      /* Latin-1 capitals, second run (after MULTIPLICATION) */
    {0x391, 0x3A1},    /* Greek ALPHA..RHO */
    {0x3A3, 0x3A9},    /* Greek SIGMA..OMEGA (0x3A2 is unassigned) */
    {0x400, 0x42F},    /* Cyrillic capitals, extended + main runs */
};

/* Ll — lowercase letters across the covered blocks. */
const Span kLowercase[] = {
    {'a', 'z'},        /* Basic Latin smalls */
    {0xDF, 0xF6},      /* Latin-1 smalls incl. sharp s, up to DIVISION */
    {0xF8, 0xFF},      /* Latin-1 smalls after DIVISION SIGN */
    {0x3B1, 0x3C9},    /* Greek alpha..omega (incl. final sigma 0x3C2) */
    {0x430, 0x45F},    /* Cyrillic smalls, main + extended runs */
};

/* L — every letter we know about: the two cased runs above plus the big
 * uncased scripts (CJK, Hangul, Hebrew, Arabic) that have no case at all. */
const Span kLetters[] = {
    {'A', 'Z'},        {'a', 'z'},        /* ASCII */
    {0xC0, 0xD6},      {0xD8, 0xF6},      {0xF8, 0xFF},  /* Latin-1 letters */
    {0x391, 0x3A1},    {0x3A3, 0x3A9},    /* Greek capitals */
    {0x3B1, 0x3C9},    /* Greek smalls */
    {0x400, 0x45F},    /* Cyrillic */
    {0x5D0, 0x5EA},    /* Hebrew ALEF..TAV */
    {0x621, 0x64A},    /* Arabic HAMZA..YEH */
    {0x4E00, 0x9FFF},  /* CJK Unified Ideographs */
    {0xAC00, 0xD7A3},  /* Hangul syllables */
};

/* Nd — decimal digits.  ASCII plus a couple of the other digit blocks that
 * turn up often enough to be worth carrying. */
const Span kDecimal[] = {
    {'0', '9'},        /* ASCII digits */
    {0x660, 0x669},    /* Arabic-Indic digits */
    {0x6F0, 0x6F9},    /* Extended Arabic-Indic digits */
    {0x966, 0x96F},    /* Devanagari digits */
    {0xFF10, 0xFF19},  /* Fullwidth digits */
};

/* Mn — non-spacing combining marks.  A representative slice: the combining
 * diacritical marks block plus the common Arabic vowel/diacritic runs. */
const Span kCombining[] = {
    {0x300, 0x36F},    /* Combining Diacritical Marks */
    {0x483, 0x489},    /* Cyrillic combining marks */
    {0x591, 0x5BD},    /* Hebrew points (accents/vowels) */
    {0x610, 0x61A},    /* Arabic honorifics */
    {0x64B, 0x65F},    /* Arabic fathatan..wavy hamza below */
    {0x670, 0x670},    /* Arabic superscript alef */
    {0x6D6, 0x6DC},    /* Arabic small high marks */
};

/* P — punctuation.  The ASCII punctuation marks plus a handful of the general
 * punctuation block (dashes, quotes, bullet, ellipsis...). */
const Span kPunct[] = {
    {0x21, 0x23},      /* ! " # */
    {0x25, 0x2A},      /* % & ' ( ) * */
    {0x2C, 0x2F},      /* , - . / */
    {0x3A, 0x3B},      /* : ; */
    {0x3F, 0x40},      /* ? @ */
    {0x5B, 0x5D},      /* [ \ ] */
    {0x5F, 0x5F},      /* _ */
    {0x7B, 0x7B},      /* { */
    {0x7D, 0x7D},      /* } */
    {0xA1, 0xA1},      /* inverted exclamation */
    {0xBF, 0xBF},      /* inverted question */
    {0x2010, 0x2027},  /* hyphens, dashes, quotes, bullets, leaders */
    {0x2030, 0x205E},  /* per-mille, primes, brackets, dots */
};

/* Zs — space separators. */
const Span kSpaceSep[] = {
    {0x20, 0x20},      /* SPACE */
    {0xA0, 0xA0},      /* NO-BREAK SPACE */
    {0x2000, 0x200A},  /* EN QUAD .. HAIR SPACE */
    {0x202F, 0x202F},  /* NARROW NO-BREAK SPACE */
    {0x205F, 0x205F},  /* MEDIUM MATHEMATICAL SPACE */
    {0x3000, 0x3000},  /* IDEOGRAPHIC SPACE */
};

/* Sm — math symbols.  The ASCII operators, the multiplication/division signs
 * from Latin-1, and the whole Mathematical Operators block. */
const Span kMath[] = {
    {0x2B, 0x2B},      /* PLUS SIGN */
    {0x3C, 0x3E},      /* < = > */
    {0x7C, 0x7C},      /* VERTICAL LINE */
    {0x7E, 0x7E},      /* TILDE */
    {0xD7, 0xD7},      /* MULTIPLICATION SIGN */
    {0xF7, 0xF7},      /* DIVISION SIGN */
    {0x2200, 0x22FF},  /* Mathematical Operators */
};

}  // namespace

bool unicode_category(const std::string &name, CharSet *out) {
    if (name == "L") {
        fill(out, kLetters);
        return true;
    }
    if (name == "Lu") {
        fill(out, kUppercase);
        return true;
    }
    if (name == "Ll") {
        fill(out, kLowercase);
        return true;
    }
    if (name == "Nd" || name == "N") {
        /* We treat plain "N" as decimal digits; hati does not distinguish the
         * letter/other numeric sub-categories. */
        fill(out, kDecimal);
        return true;
    }
    if (name == "Mn") {
        fill(out, kCombining);
        return true;
    }
    if (name == "P") {
        fill(out, kPunct);
        return true;
    }
    if (name == "Zs") {
        fill(out, kSpaceSep);
        return true;
    }
    if (name == "Sm") {
        fill(out, kMath);
        return true;
    }
    return false;
}

/* ========================================================================= *
 *  Scripts
 * ========================================================================= *
 *
 * Script ranges are broader than the category ones — a script owns whole
 * blocks, symbols and marks included.  We list the primary block for each
 * script plus its supplement/extension block where one exists.
 */

namespace {

/* Latin: ASCII letters, Latin-1 letters, and the Latin Extended-A/-B blocks
 * that carry the accented forms up through 0x24F. */
const Span kLatin[] = {
    {0x41, 0x5A},      /* A..Z */
    {0x61, 0x7A},      /* a..z */
    {0xC0, 0x24F},     /* Latin-1 letters + Extended-A + Extended-B */
};

/* Greek: the main Greek and Coptic block plus Greek Extended. */
const Span kGreek[] = {
    {0x370, 0x3FF},    /* Greek and Coptic */
    {0x1F00, 0x1FFF},  /* Greek Extended (polytonic) */
};

/* Cyrillic: the base block plus the Cyrillic Supplement. */
const Span kCyrillic[] = {
    {0x400, 0x4FF},    /* Cyrillic */
    {0x500, 0x52F},    /* Cyrillic Supplement */
};

/* Han: the main CJK ideograph block plus Extension A. */
const Span kHan[] = {
    {0x4E00, 0x9FFF},  /* CJK Unified Ideographs */
    {0x3400, 0x4DBF},  /* CJK Unified Ideographs Extension A */
};

/* Arabic: the base block plus the Arabic Supplement. */
const Span kArabic[] = {
    {0x600, 0x6FF},    /* Arabic */
    {0x750, 0x77F},    /* Arabic Supplement */
};

/* Hebrew: the whole Hebrew block including points and punctuation. */
const Span kHebrew[] = {
    {0x591, 0x5F4},    /* Hebrew (accents, letters, ligatures) */
};

}  // namespace

bool unicode_script(const std::string &name, CharSet *out) {
    if (name == "Latin") {
        fill(out, kLatin);
        return true;
    }
    if (name == "Greek") {
        fill(out, kGreek);
        return true;
    }
    if (name == "Cyrillic") {
        fill(out, kCyrillic);
        return true;
    }
    if (name == "Han") {
        fill(out, kHan);
        return true;
    }
    if (name == "Arabic") {
        fill(out, kArabic);
        return true;
    }
    if (name == "Hebrew") {
        fill(out, kHebrew);
        return true;
    }
    return false;
}

}  // namespace hati
