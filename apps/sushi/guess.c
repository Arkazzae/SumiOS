/* What the data looks like. Each kind has a cheap test of its characters first. Then the step runs, and
 * it is offered only when something readable comes out. */
#include "ops.h"

#include <string.h>

static bool letter(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool space(int c)
{
    return c == ' ' || c == '\n' || c == '\t' || c == '\r';
}

/* The start of gzip or zlib data, which the next guess opens. */
static bool packed(const uint8_t *p, size_t n)
{
    return n >= 8 && ((p[0] == 0x1f && p[1] == 0x8b && p[2] == 8) ||
                      (p[0] == 0x78 && (p[0] << 8 | p[1]) % 31 == 0 && !(p[1] & 32)));
}

/* Runs the step, and says how long the result is when it can be read or opened, else 0. */
static size_t reads(step_t *out, int op, const uint8_t *in, size_t n, uint8_t *work)
{
    int bad;
    out->op = (uint8_t)op;
    int r = op_run(out, in, n, work, DATA_MAX, &bad);
    return r > 0 && (op_text(work, (size_t)r) || packed(work, (size_t)r)) ? (size_t)r : 0;
}

/* Most of it is letters, digits and spaces, or it starts like JSON or a page. For short results,
 * which can be readable by chance. */
static bool plain(const uint8_t *p, size_t n)
{
    size_t good = 0;
    for (size_t i = 0; i < n; i++)
        good += letter(p[i]) || (p[i] >= '0' && p[i] <= '9') || p[i] == ' ' || p[i] >= 0x80;
    return good * 4 >= n * 3 || p[0] == '{' || p[0] == '[' || p[0] == '<' || packed(p, n);
}

/* What the characters are. `in` has no white space at its ends. */
typedef struct {
    size_t spaces, breaks, upper, lower, digits, hex, bits, dots, dashes, percent, slashes, signs;
    bool one_case; /* Small letters, maybe after a large one, as a word or a name has. */
} sight_t;

static void see(const uint8_t *in, size_t n, sight_t *s)
{
    memset(s, 0, sizeof *s);
    for (size_t i = 0; i < n; i++) {
        int c = in[i];
        s->spaces += c == ' ' || c == '\t';
        s->breaks += c == '\n' || c == '\r';
        s->upper += c >= 'A' && c <= 'Z';
        s->lower += c >= 'a' && c <= 'z';
        s->digits += c >= '0' && c <= '9';
        s->hex += (c | 32) >= 'a' && (c | 32) <= 'f' && letter(c);
        s->bits += c == '0' || c == '1';
        s->dots += c == '.';
        s->dashes += c == '-';
        s->percent += c == '%';
        s->slashes += c == '/';
        s->signs += c == '=';
    }
    s->one_case = !s->digits && (!s->lower || !s->upper || (s->upper == 1 && in[0] >= 'A' && in[0] <= 'Z'));
}

static bool escaped(const uint8_t *in, size_t n, const sight_t *s)
{
    size_t last = 0, dot = 0;
    bool strong = false, line = false;
    for (size_t i = 0; i + 1 < n; i++) {
        if (in[i] == '.')
            dot = i;
        if (in[i] != '\\')
            continue;
        int c = in[i + 1];
        strong |= c == 'u' || c == 'x' || c == '"';
        line |= c == 'n' || c == 't' || c == 'r';
        last = i++;
    }
    if (strong)
        return true;
    /* C:\new\table, \\server\name, ..\new and my files\new\table.txt are paths. */
    if (!line || !s->spaces || in[0] == '\\' || in[0] == '.' || (n > 2 && in[1] == ':' && in[2] == '\\'))
        return false;
    return dot < last || dot + 5 < n || dot + 1 == n;
}

/* How often a letter comes after another, in English and in Polish without its marks. A row for the
 * first one, a column for the second, the last of both for the space between words. 'k' is as often as
 * by chance, a step is 2/3 of a bit. Counted in the project's texts and in the words of menus. */
static const char pairs[2][27][28] = {
    {
        "ajmlagkakagmjnalamlnjjdekal",
        "mgdbpcaakhanecmdaliflaaalak",
        "nekbnaamkallbaobbkfmkaaahak",
        "leejnehameafffldaijdiedagap",
        "kfkmjhfbfadjjmghhmmkbihihap",
        "lbcblkaaoaajaboaamfljaaaian",
        "leaaoaimkaakdkjdalkfkaaafap",
        "naaepaaanaafgcnaahfkgaaafbn",
        "ihmkkjkaaagmkomkbkmmdjaeahi",
        "naejobadmagbbcohaegaoaaaaai",
        "iffgpgidldbhgjhgaflhiaiafap",
        "mgdkofbamaeneamgafiijcdakan",
        "okaeobbamaacifnlaajakadahan",
        "kbkmmhmbjagidjleadknjhbagao",
        "hgjjekgahdgjlnijanjlnkkeban",
        "ndejnddlkabncemnamjkjadagam",
        "dabcbaabdaaedacabgafpafaaah",
        "lfjkoehamaifjimfajkkhhdakao",
        "jcjdneaklahhffkjfalmjaiahap",
        "lbhanbaonaagccndakjjiehaiao",
        "jijkleiajabllmdlaonmceaabam",
        "naedpabaoaaaablfaecabaaadaj",
        "naabmcamoaahalmcahjaaabaaan",
        "kclclddfnaadfabnaeepdaaciao",
        "ehhcjadahaahiipjafkfbaeabap",
        "mdbepcadlabiddneadcdedaagil",
        "mklkjlhilegjkkllekmnjikckca",
    },
    {
        "cinladiagkkljmakakkkhckafko",
        "mafbmaaanehnaglaamkblaaanan",
        "kdcbmaannmhhcfjaafdghacajoo",
        "nhieleeajihkgkohakhhjchaknm",
        "hflkdgkackkkkmgjemljcdidajp",
        "ldfdmiaapacjbhncamhimaabfal",
        "meaklachmaamejpdamfelafacak",
        "malekcaakaaeignbakfhiahagep",
        "nfkipehafhliilkiagkiiehaain",
        "ncdipaaamahdgiheaekciadaaao",
        "obkahaaanackaioaaljllahaafm",
        "ogghnddanakgglndaaghmacajal",
        "nhdembbanagdfiojabealaaajao",
        "najimhgapaiaajlbaailiacamal",
        "ckjmagiagijkkmfjalmkhenbaln",
        "lbhelcailafnakokaofhjaaaiaj",
        "fcdfacaegaaifaaaejchpajaacj",
        "ndiimdfajahfihnfadjlkdialok",
        "kemdkcaglhllhikkafgokaiakml",
        "nagbngahjakidjndamfelflamam",
        "kkkliejaflkjklfjammkdajaamo",
        "mfiipbfeoabeeemjbeecdbacddn",
        "obhglabanagjalmfagkegaeanfn",
        "kglglggglaaeicelbiinedahlep",
        "ajnicjhaaikkmkekafmlaalaahp",
        "nhhjoagakchhimlhafggiajanan",
        "kjklhiigljljkllmbjlllemcbma",
    },
};

/* Finds the shift that makes text out of the letters. */
static bool shifted(const uint8_t *in, size_t n, step_t *out)
{
    enum { MOST = 512, GAP = 26, OTHER = 27 };
    uint8_t text[MOST];
    int count = 0, letters = 0, others = 0;
    for (size_t i = 0; i < n && count < MOST; i++) {
        int c = in[i], symbol = letter(c) ? (c | 32) - 'a' : c >= 0x80 ? OTHER : GAP;
        if (c == '\'')
            continue;
        letters += symbol < GAP;
        others += (c & 0xc0) == 0xc0;
        if (symbol < GAP || !count || text[count - 1] != symbol)
            text[count++] = (uint8_t)symbol;
    }
    if (letters < 14 || others > letters / 2)
        return false;
    int best = 0, most = -1000000, now = most, seen = 0;
    for (int shift = 0; shift < 26; shift++) {
        for (int language = 0; language < 2; language++) {
            int score = 0, before = GAP;
            seen = 0;
            for (int i = 0; i <= count; i++) {
                int symbol = i == count ? GAP : text[i];
                if (symbol < GAP)
                    symbol = (symbol + shift) % 26;
                if (before != OTHER && symbol != OTHER && (before != GAP || symbol != GAP)) {
                    score += pairs[language][before][symbol] - 'k';
                    seen++;
                }
                before = symbol;
            }
            if (!shift && score > now)
                now = score;
            if (score > most)
                most = score, best = shift;
        }
    }
    out->op = CAESAR;
    out->shift = (int8_t)best;
    /* Near the average of real text, and far above what the letters say as they are. */
    return best && most * 10 > seen * 8 && (most - now) * 10 > seen * 20;
}

bool op_guess(const uint8_t *in, size_t n, step_t *out, uint8_t *work)
{
    memset(out, 0, sizeof *out);
    if (packed(in, n))
        return reads(out, GUNZIP, in, n, work);
    while (n && space(in[n - 1]))
        n--;
    while (n && space(in[0]))
        in++, n--;
    if (n < 5 || !op_text(in, n))
        return false;
    sight_t s;
    see(in, n, &s);
    size_t marks = n - s.spaces - s.breaks, r;

    if (n > 20 && !memcmp(in, "eyJ", 3) && s.dots == 2 && reads(out, JWT, in, n, work))
        return true;
    if (!s.breaks && (in[0] == '{' || (in[0] == '[' && (memchr(in, ',', n) || memchr(in, '{', n)))) &&
        (r = reads(out, JSON, in, n, work)) && r != n)
        return true;
    if (s.bits >= 8 && s.bits % 8 == 0 && s.digits == s.bits && !s.upper && !s.lower)
        return reads(out, FROM_BINARY, in, n, work);
    if (s.digits == n)
        return n == 10 && (in[0] < '4' || memcmp(in, "4102444800", 10) < 0) && in[0] != '0' &&
               reads(out, DATE, in, n, work);

    /* Digits alone can be a telephone, a card or an account, unless there are many. */
    bool prefix = n > 5 && (in[0] == '0' || in[0] == '\\') && in[1] == 'x';
    if ((s.hex || prefix || s.digits >= 32) && s.digits + s.hex >= 6 && !s.dots && !s.dashes &&
        (r = reads(out, FROM_HEX, in, n, work)) && (prefix || plain(work, r)))
        return true;
    if (s.percent && !s.spaces && (r = reads(out, FROM_URL, in, n, work)) && r != n)
        return true;
    if (memchr(in, '&', n) && memchr(in, ';', n) && (r = reads(out, FROM_HTML, in, n, work)) && r != n)
        return true;
    if (memchr(in, '\\', n) && escaped(in, n, &s) && reads(out, FROM_ESCAPES, in, n, work))
        return true;

    /* Not a word, a name or a path: those have one case, or a large letter only at the start. */
    if (!s.spaces && marks >= 8 && (s.signs || !s.one_case) && (r = reads(out, FROM_BASE64, in, n, work)) &&
        (r >= 16 || plain(work, r)))
        return true;
    if (!s.spaces && marks >= 8 && !s.lower && s.upper && (s.signs || s.digits || marks >= 24) &&
        (r = reads(out, FROM_BASE32, in, n, work)) && plain(work, r))
        return true;
    if (s.dots && s.dashes && s.dots + s.dashes >= 5 && s.spaces && s.dots + s.dashes + s.slashes == marks)
        return reads(out, FROM_MORSE, in, n, work);
    if (s.spaces && shifted(in, n, out))
        return true;
    return false;
}
