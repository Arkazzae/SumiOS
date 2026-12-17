/* XML and XHTML a byte at a time, so a document can arrive in pieces of any size. It is forgiving:
 * a book with a broken tag still gives its text. Names lose their prefix and are lower case. */
#include <string.h>

#include "reader.h"

enum {
    TEXT,
    LT,
    TAG,
    END_TAG,
    IN_TAG,
    ATTR,
    AFTER_ATTR,
    BEFORE_VALUE,
    VALUE,
    SLASH,
    BANG,
    COMMENT,
    CDATA,
    DECLARATION,
    INSTRUCTION,
    ENTITY,
};

/* The named entities of HTML 4 whose names have at most six letters, all but eight Greek ones,
 * sorted for a search by halves. Old books write accented letters this way. Numbers cover the
 * rest. */
static const struct {
    char name[7];
    uint16_t code;
} entities[] = {
    {"AElig", 0xC6},    {"Aacute", 0xC1},   {"Acirc", 0xC2},    {"Agrave", 0xC0},
    {"Alpha", 0x391},   {"Aring", 0xC5},    {"Atilde", 0xC3},   {"Auml", 0xC4},
    {"Beta", 0x392},    {"Ccedil", 0xC7},   {"Chi", 0x3A7},     {"Dagger", 0x2021},
    {"Delta", 0x394},   {"ETH", 0xD0},      {"Eacute", 0xC9},   {"Ecirc", 0xCA},
    {"Egrave", 0xC8},   {"Eta", 0x397},     {"Euml", 0xCB},     {"Gamma", 0x393},
    {"Iacute", 0xCD},   {"Icirc", 0xCE},    {"Igrave", 0xCC},   {"Iota", 0x399},
    {"Iuml", 0xCF},     {"Kappa", 0x39A},   {"Lambda", 0x39B},  {"Mu", 0x39C},
    {"Ntilde", 0xD1},   {"Nu", 0x39D},      {"OElig", 0x152},   {"Oacute", 0xD3},
    {"Ocirc", 0xD4},    {"Ograve", 0xD2},   {"Omega", 0x3A9},   {"Oslash", 0xD8},
    {"Otilde", 0xD5},   {"Ouml", 0xD6},     {"Phi", 0x3A6},     {"Pi", 0x3A0},
    {"Prime", 0x2033},  {"Psi", 0x3A8},     {"Rho", 0x3A1},     {"Scaron", 0x160},
    {"Sigma", 0x3A3},   {"THORN", 0xDE},    {"Tau", 0x3A4},     {"Theta", 0x398},
    {"Uacute", 0xDA},   {"Ucirc", 0xDB},    {"Ugrave", 0xD9},   {"Uuml", 0xDC},
    {"Xi", 0x39E},      {"Yacute", 0xDD},   {"Yuml", 0x178},    {"Zeta", 0x396},
    {"aacute", 0xE1},   {"acirc", 0xE2},    {"acute", 0xB4},    {"aelig", 0xE6},
    {"agrave", 0xE0},   {"alpha", 0x3B1},   {"amp", 0x26},      {"and", 0x2227},
    {"ang", 0x2220},    {"apos", 0x27},     {"aring", 0xE5},    {"asymp", 0x2248},
    {"atilde", 0xE3},   {"auml", 0xE4},     {"bdquo", 0x201E},  {"beta", 0x3B2},
    {"brvbar", 0xA6},   {"bull", 0x2022},   {"cap", 0x2229},    {"ccedil", 0xE7},
    {"cedil", 0xB8},    {"cent", 0xA2},     {"chi", 0x3C7},     {"circ", 0x2C6},
    {"clubs", 0x2663},  {"cong", 0x2245},   {"copy", 0xA9},     {"crarr", 0x21B5},
    {"cup", 0x222A},    {"curren", 0xA4},   {"dArr", 0x21D3},   {"dagger", 0x2020},
    {"darr", 0x2193},   {"deg", 0xB0},      {"delta", 0x3B4},   {"diams", 0x2666},
    {"divide", 0xF7},   {"eacute", 0xE9},   {"ecirc", 0xEA},    {"egrave", 0xE8},
    {"empty", 0x2205},  {"emsp", 0x2003},   {"ensp", 0x2002},   {"equiv", 0x2261},
    {"eta", 0x3B7},     {"eth", 0xF0},      {"euml", 0xEB},     {"euro", 0x20AC},
    {"exist", 0x2203},  {"fnof", 0x192},    {"forall", 0x2200}, {"frac12", 0xBD},
    {"frac14", 0xBC},   {"frac34", 0xBE},   {"frasl", 0x2044},  {"gamma", 0x3B3},
    {"ge", 0x2265},     {"gt", 0x3E},       {"hArr", 0x21D4},   {"harr", 0x2194},
    {"hearts", 0x2665}, {"hellip", 0x2026}, {"iacute", 0xED},   {"icirc", 0xEE},
    {"iexcl", 0xA1},    {"igrave", 0xEC},   {"image", 0x2111},  {"infin", 0x221E},
    {"int", 0x222B},    {"iota", 0x3B9},    {"iquest", 0xBF},   {"isin", 0x2208},
    {"iuml", 0xEF},     {"kappa", 0x3BA},   {"lArr", 0x21D0},   {"lambda", 0x3BB},
    {"lang", 0x2329},   {"laquo", 0xAB},    {"larr", 0x2190},   {"lceil", 0x2308},
    {"ldquo", 0x201C},  {"le", 0x2264},     {"lfloor", 0x230A}, {"lowast", 0x2217},
    {"loz", 0x25CA},    {"lrm", 0x200E},    {"lsaquo", 0x2039}, {"lsquo", 0x2018},
    {"lt", 0x3C},       {"macr", 0xAF},     {"mdash", 0x2014},  {"micro", 0xB5},
    {"middot", 0xB7},   {"minus", 0x2212},  {"mu", 0x3BC},      {"nabla", 0x2207},
    {"nbsp", 0xA0},     {"ndash", 0x2013},  {"ne", 0x2260},     {"ni", 0x220B},
    {"not", 0xAC},      {"notin", 0x2209},  {"nsub", 0x2284},   {"ntilde", 0xF1},
    {"nu", 0x3BD},      {"oacute", 0xF3},   {"ocirc", 0xF4},    {"oelig", 0x153},
    {"ograve", 0xF2},   {"oline", 0x203E},  {"omega", 0x3C9},   {"oplus", 0x2295},
    {"or", 0x2228},     {"ordf", 0xAA},     {"ordm", 0xBA},     {"oslash", 0xF8},
    {"otilde", 0xF5},   {"otimes", 0x2297}, {"ouml", 0xF6},     {"para", 0xB6},
    {"part", 0x2202},   {"permil", 0x2030}, {"perp", 0x22A5},   {"phi", 0x3C6},
    {"pi", 0x3C0},      {"piv", 0x3D6},     {"plusmn", 0xB1},   {"pound", 0xA3},
    {"prime", 0x2032},  {"prod", 0x220F},   {"prop", 0x221D},   {"psi", 0x3C8},
    {"quot", 0x22},     {"rArr", 0x21D2},   {"radic", 0x221A},  {"rang", 0x232A},
    {"raquo", 0xBB},    {"rarr", 0x2192},   {"rceil", 0x2309},  {"rdquo", 0x201D},
    {"real", 0x211C},   {"reg", 0xAE},      {"rfloor", 0x230B}, {"rho", 0x3C1},
    {"rlm", 0x200F},    {"rsaquo", 0x203A}, {"rsquo", 0x2019},  {"sbquo", 0x201A},
    {"scaron", 0x161},  {"sdot", 0x22C5},   {"sect", 0xA7},     {"shy", 0xAD},
    {"sigma", 0x3C3},   {"sigmaf", 0x3C2},  {"sim", 0x223C},    {"spades", 0x2660},
    {"sub", 0x2282},    {"sube", 0x2286},   {"sum", 0x2211},    {"sup", 0x2283},
    {"sup1", 0xB9},     {"sup2", 0xB2},     {"sup3", 0xB3},     {"supe", 0x2287},
    {"szlig", 0xDF},    {"tau", 0x3C4},     {"there4", 0x2234}, {"theta", 0x3B8},
    {"thinsp", 0x2009}, {"thorn", 0xFE},    {"tilde", 0x2DC},   {"times", 0xD7},
    {"trade", 0x2122},  {"uArr", 0x21D1},   {"uacute", 0xFA},   {"uarr", 0x2191},
    {"ucirc", 0xFB},    {"ugrave", 0xF9},   {"uml", 0xA8},      {"upsih", 0x3D2},
    {"uuml", 0xFC},     {"weierp", 0x2118}, {"xi", 0x3BE},      {"yacute", 0xFD},
    {"yen", 0xA5},      {"yuml", 0xFF},     {"zeta", 0x3B6},    {"zwj", 0x200D},
    {"zwnj", 0x200C},
};

size_t utf8_put(char *out, size_t at, size_t size, uint32_t c)
{
    char b[4];
    size_t n;
    if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000))
        c = 0xFFFD;
    if (c < 0x80) {
        b[0] = (char)c;
        n = 1;
    } else if (c < 0x800) {
        b[0] = (char)(0xC0 | c >> 6);
        b[1] = (char)(0x80 | (c & 63));
        n = 2;
    } else if (c < 0x10000) {
        b[0] = (char)(0xE0 | c >> 12);
        b[1] = (char)(0x80 | (c >> 6 & 63));
        b[2] = (char)(0x80 | (c & 63));
        n = 3;
    } else {
        b[0] = (char)(0xF0 | c >> 18);
        b[1] = (char)(0x80 | (c >> 12 & 63));
        b[2] = (char)(0x80 | (c >> 6 & 63));
        b[3] = (char)(0x80 | (c & 63));
        n = 4;
    }
    if (at + n > size)
        return at;
    memcpy(out + at, b, n);
    return at + n;
}

void xml_start(xml_t *x, const xml_calls_t *calls, void *job, const char *wanted)
{
    memset(x, 0, sizeof *x);
    x->calls = calls;
    x->job = job;
    x->wanted = wanted;
}

static bool space(uint8_t b)
{
    return b == ' ' || b == '\t' || b == '\n' || b == '\r';
}

static char lower(uint8_t b)
{
    return (char)(b >= 'A' && b <= 'Z' ? b + 32 : b);
}

/* Adds to a name, dropping a prefix such as dc:, what does not fit, and zeros, which would end the
 * name early and leave it empty. */
static void name_add(char *name, uint8_t *len, size_t size, uint8_t b)
{
    if (b == ':') {
        *len = 0;
    } else if (b && *len < size - 1) {
        name[(*len)++] = lower(b);
    }
    name[*len] = 0;
}

static void value_add(xml_t *x, const char *data, size_t n)
{
    if (!x->keep)
        return;
    if (x->values_len + n + 1 >= XML_VALUES) {
        x->keep = false; /* Too long to be of use: the attribute is left out. */
        x->values_len = x->value_start;
        return;
    }
    memcpy(x->values + x->values_len, data, n);
    x->values_len = (uint16_t)(x->values_len + n);
}

static void attr_begin(xml_t *x, uint8_t b)
{
    x->attr_len = 0;
    name_add(x->attr, &x->attr_len, sizeof x->attr, b);
}

/* The name is complete: keep the attribute only if it is wanted. */
static void attr_named(xml_t *x)
{
    char look[sizeof x->attr + 2];
    look[0] = ' ';
    memcpy(look + 1, x->attr, x->attr_len);
    look[x->attr_len + 1] = ' ';
    look[x->attr_len + 2] = 0;
    x->value_start = x->values_len;
    x->keep =
        x->attr_len && strstr(x->wanted, look) && x->values_len + x->attr_len + 2 < XML_VALUES;
    if (x->keep) {
        memcpy(x->values + x->values_len, x->attr, x->attr_len + 1u);
        x->values_len = (uint16_t)(x->values_len + x->attr_len + 1);
    }
}

static void attr_done(xml_t *x)
{
    if (x->keep)
        x->values[x->values_len++] = 0;
    x->keep = false;
}

const char *xml_attr(const xml_t *x, const char *name)
{
    for (size_t at = 0; at < x->values_len;) {
        const char *n = x->values + at;
        size_t nl = strlen(n);
        const char *v = n + nl + 1;
        if (!strcmp(n, name))
            return v;
        at += nl + 1 + strlen(v) + 1;
    }
    return NULL;
}

static void emit_open(xml_t *x, bool empty)
{
    if (x->name_len) {
        x->calls->open(x->job, x->name, x, empty);
        if (empty)
            x->calls->close(x->job, x->name);
    }
    x->state = TEXT;
}

static void text_out(xml_t *x, const char *data, size_t n)
{
    for (size_t i = 0; i < n; i++)
        x->calls->text(x->job, (uint8_t)data[i]);
}

/* What `&name;` stands for, or 0 when it is not known. */
static uint32_t entity_code(const char *e, size_t n)
{
    if (n > 1 && e[0] == '#') {
        uint32_t c = 0;
        bool hex = e[1] == 'x' || e[1] == 'X';
        for (size_t i = hex ? 2 : 1; i < n; i++) {
            char d = lower((uint8_t)e[i]);
            uint32_t v = d >= '0' && d <= '9'          ? (uint32_t)(d - '0')
                         : hex && d >= 'a' && d <= 'f' ? (uint32_t)(d - 'a' + 10)
                                                       : 99;
            if (v >= (hex ? 16u : 10u) || c > 0x10FFFF)
                return 0;
            c = c * (hex ? 16 : 10) + v;
        }
        return c && c <= 0x10FFFF ? c : 0;
    }
    char key[7] = {0};
    if (n >= sizeof key)
        return 0;
    memcpy(key, e, n);
    size_t lo = 0, hi = sizeof entities / sizeof *entities;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        int order = strncmp(key, entities[mid].name, sizeof key);
        if (!order)
            return entities[mid].code;
        if (order < 0)
            hi = mid;
        else
            lo = mid + 1;
    }
    return 0;
}

static void entity_end(xml_t *x, uint8_t b)
{
    char out[4];
    uint32_t c = b == ';' ? entity_code(x->entity, x->entity_len) : 0;
    x->state = x->in_value ? VALUE : TEXT;
    if (c) {
        size_t n = utf8_put(out, 0, sizeof out, c);
        if (x->in_value)
            value_add(x, out, n);
        else
            text_out(x, out, n);
        return;
    }
    /* Not an entity: the text stays as it was. */
    if (x->in_value) {
        value_add(x, "&", 1);
        value_add(x, x->entity, x->entity_len);
    } else {
        text_out(x, "&", 1);
        text_out(x, x->entity, x->entity_len);
    }
    if (b != ';')
        xml_feed(x, &b, 1);
    else if (x->in_value)
        value_add(x, ";", 1);
    else
        text_out(x, ";", 1);
}

static void in_tag(xml_t *x, uint8_t b)
{
    if (b == '>') {
        emit_open(x, false);
    } else if (b == '/') {
        x->state = SLASH;
    } else if (!space(b)) {
        attr_begin(x, b);
        x->state = ATTR;
    }
}

static void byte(xml_t *x, uint8_t b)
{
    switch (x->state) {
    case TEXT:
        if (b == '<') {
            x->state = LT;
        } else if (b == '&') {
            x->state = ENTITY;
            x->in_value = false;
            x->entity_len = 0;
        } else {
            x->calls->text(x->job, b);
        }
        break;
    case LT:
        x->name_len = 0;
        x->name[0] = 0;
        x->values_len = 0;
        x->run = 0;
        if (b == '/') {
            x->state = END_TAG;
        } else if (b == '!') {
            x->state = BANG;
        } else if (b == '?') {
            x->state = INSTRUCTION;
        } else if (!space(b) && b != '>') {
            name_add(x->name, &x->name_len, sizeof x->name, b);
            x->state = TAG;
        } else {
            x->state = TEXT;
        }
        break;
    case TAG:
        if (space(b)) {
            x->state = IN_TAG;
        } else if (b == '>' || b == '/') {
            in_tag(x, b);
        } else {
            name_add(x->name, &x->name_len, sizeof x->name, b);
        }
        break;
    case END_TAG:
        if (b == '>') {
            if (x->name_len)
                x->calls->close(x->job, x->name);
            x->state = TEXT;
        } else if (!space(b)) {
            name_add(x->name, &x->name_len, sizeof x->name, b);
        }
        break;
    case IN_TAG:
        in_tag(x, b);
        break;
    case ATTR:
        if (b == '=') {
            attr_named(x);
            x->state = BEFORE_VALUE;
        } else if (space(b)) {
            x->state = AFTER_ATTR;
        } else if (b == '>' || b == '/') {
            in_tag(x, b);
        } else {
            name_add(x->attr, &x->attr_len, sizeof x->attr, b);
        }
        break;
    case AFTER_ATTR:
        if (b == '=') {
            attr_named(x);
            x->state = BEFORE_VALUE;
        } else if (!space(b)) {
            in_tag(x, b);
        }
        break;
    case BEFORE_VALUE:
        if (space(b))
            break;
        x->state = VALUE;
        x->quote = b == '"' || b == '\'' ? b : 0;
        if (!x->quote)
            byte(x, b);
        break;
    case VALUE:
        if (b == x->quote || (!x->quote && (space(b) || b == '>'))) {
            attr_done(x);
            x->state = IN_TAG;
            if (b == '>')
                emit_open(x, false);
        } else if (b == '&') {
            x->state = ENTITY;
            x->in_value = true;
            x->entity_len = 0;
        } else if (b) {
            value_add(x, (const char *)&b, 1); /* A zero would split the value in two. */
        }
        break;
    case SLASH:
        if (b == '>')
            emit_open(x, true);
        else
            in_tag(x, b);
        break;
    case BANG:
        /* <!-- is a comment, <![CDATA[ is text, anything else a declaration. */
        x->run++;
        if (x->run == 1 && b == '[') {
            x->state = CDATA;
            x->run = 0;
        } else if (x->run == 1 && b == '-') {
            break;
        } else if (x->run == 2 && b == '-') {
            x->state = COMMENT;
            x->run = 0;
        } else {
            x->state = b == '>' ? TEXT : DECLARATION;
            x->run = b == '[';
        }
        break;
    case COMMENT:
        if (b == '>' && x->run >= 2)
            x->state = TEXT;
        x->run = b == '-' ? (uint8_t)(x->run < 2 ? x->run + 1 : 2) : 0;
        break;
    case CDATA:
        /* "CDATA[" comes first, then text up to "]]>". */
        if (x->run < 6) {
            x->run++;
            break;
        }
        if (b == ']' && x->run < 8) {
            x->run++;
        } else if (b == '>' && x->run == 8) {
            x->state = TEXT;
        } else if (b == ']') {
            text_out(x, "]", 1); /* "]]]>": the first one is text. */
        } else {
            text_out(x, "]]", (size_t)(x->run - 6));
            x->run = 6;
            x->calls->text(x->job, b);
        }
        break;
    case DECLARATION:
        /* An internal subset in [ ] may hold > of its own. */
        if (b == '[')
            x->run = 1;
        else if (b == ']')
            x->run = 0;
        else if (b == '>' && !x->run)
            x->state = TEXT;
        break;
    case INSTRUCTION:
        if (b == '>' && x->run)
            x->state = TEXT;
        x->run = b == '?';
        break;
    case ENTITY:
        if (b == ';' || x->entity_len == sizeof x->entity ||
            !((b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9') ||
              b == '#')) {
            entity_end(x, b);
        } else {
            x->entity[x->entity_len++] = (char)b;
        }
        break;
    }
}

void xml_feed(xml_t *x, const uint8_t *data, size_t n)
{
    for (size_t i = 0; i < n; i++)
        byte(x, data[i]);
}
