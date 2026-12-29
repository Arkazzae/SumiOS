/* Characters: which the fonts have, what stands in for the others, and letters without case and
 * marks for searching. */
#pragma once
#include "gfx/font.h"

#include "../common/scene.h"

static bool known(uint32_t c)
{
    if (c < 0x7f)
        return c >= 32;
    const gfx_font_t *f = os_font(Small);
    for (int i = 0; i < f->range_count; i++)
        if (c >= f->ranges[i].first && c - f->ranges[i].first < f->ranges[i].count) {
            /* A range can have gaps, which show the replacement box. */
            const gfx_glyph_t *g = &f->glyphs[f->ranges[i].glyph + c - f->ranges[i].first];
            return g->bitmap != f->glyphs[f->missing].bitmap;
        }
    return false;
}

static size_t utf8(char out[4], uint32_t c)
{
    if (c < 0x80) {
        out[0] = (char)c;
        return 1;
    }
    size_t n = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
    for (size_t i = n; --i; c >>= 6)
        out[i] = (char)(0x80 | (c & 63));
    out[0] = (char)((0xf00 >> n & 0xff) | c);
    return n;
}

/* The letter under the marks, or 0. */
static char bare(uint32_t c)
{
    static const char latin[] =
        /* From U+00C0. */
        "AAAAAAACEEEEIIIIDNOOOOO.OUUUUYTsaaaaaaaceeeeiiiidnooooo.ouuuuyty"
        "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLl."
        ".LlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs"
        "bB.....CcDD...EA.FfGG..IKkl.WNnOOoO.Pp.S...tTtTUu.VYyZz........."
        ".............AaIiOoUuUuUuUuUueAaAaAaGgGgKkOoOo..j...Gg..NnAaAaOo"
        "AaAaEeEeIiIiOoOoRrRrUuUuSsTt..Hh.dOoZzAaEeOoOoOoOoYylntj..ACcLTs"
        "z..BU.EeJj..RrYy";
    static const char more[] =
        /* From U+1E00. */
        "AaBbBbBbCcDdDdDdDdDdEeEeEeEeEeFfGgHhHhHhHhHhIiIiKkKkKkLlLlLlLlMm"
        "MmMmNnNnNnNnOoOoOoOoPpPpRrRrRrRrSsSsSsSsSsTtTtTtTtUuUuUuUuUuVvVv"
        "WwWwWwWwWwXxXxYyZzZzZzhtwy.sssS.AaAaAaAaAaAaAaAaAaAaAaAaEeEeEeEe"
        "EeEeEeEeIiIiOoOoOoOoOoOoOoOoOoOoOoOoUuUuUuUuUuUuUuYyYyYyYy......";
    char l = c >= 0xc0 && c < 0x250      ? latin[c - 0xc0]
             : c >= 0x1e00 && c < 0x1f00 ? more[c - 0x1e00]
                                         : 0;
    return l == '.' ? 0 : l;
}

/* For comparing what somebody types with a title. */
static uint32_t simple(uint32_t c)
{
    char l = bare(c);
    c = l ? (uint32_t)lower(l) : folded(c);
    /* The other capitals of Cyrillic, from Ѐ to Џ, and Ґ. */
    return c >= 0x400 && c < 0x410 ? c + 80 : c == 0x490 ? 0x491 : c == 0x2019 ? '\'' : c;
}
static bool letter_or_digit(uint32_t c)
{
    return (c >= '0' && c <= '9') || (lower((int)c) >= 'a' && lower((int)c) <= 'z') || bare(c) ||
           (c >= 0x400 && c < 0x530);
}
/* How many bytes at the start of the title are what was typed, 0 when it starts otherwise. */
static size_t same_start(const char *title, const char *typed)
{
    const char *t = title, *end = t + strlen(t), *stop = typed + strlen(typed);
    while (typed < stop)
        if (t == end || simple(gfx_utf8(&t, end)) != simple(gfx_utf8(&typed, stop)))
            return 0;
    return (size_t)(t - title);
}
static bool has(const char *title, const char *typed)
{
    for (; *title; title = next_char(title))
        if (same_start(title, typed))
            return true;
    return false;
}

/* Invisible marks, the direction of writing, soft hyphens, accents that stand alone, and the signs
 * for a triangle, a square and an angle: ABC says as much without them. */
static bool unseen(uint32_t c)
{
    return c == 0xad || (c >= 0x300 && c < 0x370) || (c >= 0x200b && c < 0x2010) ||
           (c >= 0x2028 && c < 0x202f) || (c >= 0x2060 && c < 0x2065) || c == 0x203e ||
           c == 0x25b3 || c == 0x25fb || (c >= 0x2220 && c < 0x2223) ||
           (c >= 0x20d0 && c < 0x2100) || (c >= 0xfe00 && c < 0xfe10) || c == 0xfeff || c < 32;
}
static bool blank(uint32_t c)
{
    return c == ' ' || c == '\t' || (c >= 0x2000 && c < 0x200b) || c == 0x202f || c == 0x205f ||
           c == 0x3000;
}

/* Signs that have a plain counterpart. */
static const char *counterpart(uint32_t c)
{
    static const struct {
        uint16_t from;
        char to[8];
    } signs[] = {
        {0x02b9, "'"},       {0x02bb, "'"},      {0x02bc, "'"},      {0x02be, "'"},
        {0x02bf, "'"},       {0x2010, "-"},      {0x2011, "-"},      {0x2012, "\u2013"},
        {0x2015, "\u2014"},  {0x2016, "||"},     {0x201b, "'"},      {0x201f, "\""},
        {0x2020, "+"},       {0x2024, "."},      {0x2025, ".."},     {0x2032, "'"},
        {0x2033, "\""},      {0x2034, "'''"},    {0x2035, "`"},      {0x203b, "*"},
        {0x2043, "-"},       {0x2044, "/"},      {0x20a4, "\u00a3"}, {0x20a9, "KRW"},
        {0x20aa, "ILS"},     {0x20b4, "UAH"},    {0x20b9, "INR"},    {0x20ba, "TRY"},
        {0x20bd, "RUB"},     {0x20bf, "BTC"},    {0x2102, "C"},      {0x2103, "\u00b0C"},
        {0x2109, "\u00b0F"}, {0x210e, "h"},      {0x210f, "h"},      {0x2113, "l"},
        {0x2115, "N"},       {0x2119, "P"},      {0x211a, "Q"},      {0x211d, "R"},
        {0x2122, "(TM)"},    {0x2124, "Z"},      {0x212a, "K"},      {0x212b, "\u00c5"},
        {0x2194, "<->"},     {0x21d2, "=>"},     {0x21d4, "<=>"},    {0x2202, "d"},
        {0x2205, "\u00d8"},  {0x2211, "Sigma "}, {0x2213, "-+"},     {0x2215, "/"},
        {0x2216, "\\"},      {0x2217, "*"},      {0x2218, "\u00b0"}, {0x2219, "\u00b7"},
        {0x221a, "sqrt "},   {0x221e, "inf"},    {0x2223, "|"},      {0x2225, "||"},
        {0x2236, ":"},       {0x223c, "~"},      {0x2243, "~"},      {0x2245, "~"},
        {0x2248, "~"},       {0x2260, "!="},     {0x2261, "="},      {0x2264, "<="},
        {0x2265, ">="},      {0x226a, "<<"},     {0x226b, ">>"},     {0x22c5, "\u00b7"},
        {0x22c6, "*"},       {0x22ef, "\u2026"}, {0x25aa, "\u2022"}, {0x25cf, "\u2022"},
        {0x25e6, "\u2022"},  {0x2605, "*"},      {0x2606, "*"},      {0x266d, "b"},
        {0x266f, "#"},       {0x27e8, "<"},      {0x27e9, ">"},      {0x27f9, "=>"},
        {0xfb01, "fi"},      {0xfb02, "fl"},
    };
    for (size_t i = 0; i < sizeof signs / sizeof *signs; i++)
        if (signs[i].from == c)
            return signs[i].to;
    /* Roman numerals of one character. */
    static const char roman[][5] = {"I",  "II", "III", "IV",  "V", "VI", "VII", "VIII",
                                    "IX", "X",  "XI",  "XII", "L", "C",  "D",   "M",
                                    "i",  "ii", "iii", "iv",  "v", "vi", "vii", "viii",
                                    "ix", "x",  "xi",  "xii", "l", "c",  "d",   "m"};
    if (c >= 0x2160 && c < 0x2180)
        return roman[c - 0x2160];
    static const char part[][5] = {"1/7", "1/9", "1/10", "1/3", "2/3", "1/5", "2/5", "3/5",
                                   "4/5", "1/6", "5/6",  "1/8", "3/8", "5/8", "7/8"};
    if (c >= 0x2150 && c < 0x215f)
        return part[c - 0x2150];
    return NULL;
}

/* Bold and italic letters of formulas as ordinary ones, Greek included. */
static uint32_t upright(uint32_t c)
{
    if (c >= 0x1d400 && c < 0x1d6a4) {
        uint32_t i = (c - 0x1d400) % 52;
        return i < 26 ? 'A' + i : 'a' + i - 26;
    }
    if (c >= 0x1d6a8 && c < 0x1d7ca) {
        uint32_t i = (c - 0x1d6a8) % 58;
        return i < 25 ? 0x391 + i : i > 25 && i < 51 ? 0x3b1 + i - 26 : c;
    }
    if (c >= 0x1d7ce && c < 0x1d800)
        return '0' + (c - 0x1d7ce) % 10;
    if (c >= 0xff01 && c < 0xff5f) /* Wide forms between Chinese characters. */
        return c - 0xff01 + '!';
    return c == 0x2126 ? 0x3a9 : c == 0x2206 ? 0x394 : c;
}

static bool greek(uint32_t c)
{
    return (c >= 0x370 && c < 0x400) || (c >= 0x1f00 && c < 0x2000);
}
static const char *greek_name(uint32_t c, char out[10])
{
    static const char names[][8] = {
        "alpha", "beta",   "gamma",   "delta", "epsilon", "zeta",    "eta",  "theta", "iota",
        "kappa", "lambda", "mu",      "nu",    "xi",      "omicron", "pi",   "rho",   "sigma",
        "sigma", "tau",    "upsilon", "phi",   "chi",     "psi",     "omega"};
    static const struct {
        uint16_t from, to;
    } other[] = {{0x3d1, 0x3b8}, {0x3d5, 0x3c6}, {0x3d6, 0x3c0}, {0x3f0, 0x3ba},
                 {0x3f1, 0x3c1}, {0x3f4, 0x398}, {0x3f5, 0x3b5}};
    for (size_t i = 0; i < sizeof other / sizeof *other; i++)
        if (other[i].from == c)
            c = other[i].to;
    if (c == 0x3bc) /* As in μm. */
        return "\u00b5";
    bool capital = c >= 0x391 && c <= 0x3a9;
    if (!capital && (c < 0x3b1 || c > 0x3c9))
        return NULL;
    memcpy(out, names[c - (capital ? 0x391 : 0x3b1)], 8);
    if (capital)
        out[0] = (char)(out[0] - 32);
    return out;
}

/* A title or a description as the fonts can show it. */
static const char *tidy(char *out, size_t room, const char *t)
{
    const char *end = t + strlen(t);
    size_t n = 0;
    bool gap = false;
    while (t < end) {
        uint32_t c = upright(gfx_utf8(&t, end));
        char bytes[10] = "";
        const char *s = bytes;
        if (unseen(c))
            continue;
        if (blank(c))
            c = ' ';
        if (known(c))
            bytes[utf8(bytes, c)] = 0;
        else if (bare(c))
            bytes[0] = bare(c);
        else if (!(s = counterpart(c)) && !(s = greek_name(c, bytes)))
            s = gap ? "" : "\u2026";
        gap = !known(c) && (!*s || !strcmp(s, "\u2026"));
        size_t more = strlen(s);
        if (n + more >= room)
            break;
        memcpy(out + n, s, more);
        n += more;
    }
    out[n] = 0;
    return out;
}
