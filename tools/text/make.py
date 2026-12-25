#!/usr/bin/env python3
"""Turns the translations in one folder into C, for the system or an app.

    python3 tools/text/make.py components/shell/text build/text

Reads <code>.json files in the i18next JSON v4 format, flat, and writes text.h and text.c, only
when their content changes. en.json is the reference. docs/translating.md describes the format.
Stops with a message for the translator when a file is wrong. Needs the standard library only.
"""

import json
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LATIN = ROOT / "components" / "gfx" / "assets" / "latin.c"

FORMS = ("zero", "one", "two", "few", "many", "other")

# CLDR's plural rules for whole numbers that are not negative: (languages, [(form, condition)],
# the form for every other number). A condition is Python and becomes C with && and ||. CLDR's
# `many` for millions in es, fr, it, pt and ca is left out.
RULES = [
    ("en de nl sv da nb nn fi et hu it es ca gl eu sq tr", [("one", "n == 1")], "other"),
    ("fr pt", [("one", "n <= 1")], "other"),
    ("pl", [("one", "n == 1"),
            ("few", "n % 10 >= 2 and n % 10 <= 4 and (n % 100 < 12 or n % 100 > 14)")], "many"),
    ("ru uk be", [("one", "n % 10 == 1 and n % 100 != 11"),
                  ("few", "n % 10 >= 2 and n % 10 <= 4 and (n % 100 < 12 or n % 100 > 14)")],
     "many"),
    ("cs sk", [("one", "n == 1"), ("few", "n >= 2 and n <= 4")], "other"),
    ("ro", [("one", "n == 1"), ("few", "n == 0 or (n % 100 >= 1 and n % 100 <= 19)")], "other"),
    ("lt", [("one", "n % 10 == 1 and (n % 100 < 11 or n % 100 > 19)"),
            ("few", "n % 10 >= 2 and (n % 100 < 11 or n % 100 > 19)")], "other"),
    ("lv", [("zero", "n % 10 == 0 or (n % 100 >= 11 and n % 100 <= 19)"),
            ("one", "n % 10 == 1 and n % 100 != 11")], "other"),
    ("sl", [("one", "n % 100 == 1"), ("two", "n % 100 == 2"),
            ("few", "n % 100 == 3 or n % 100 == 4")], "other"),
    ("hr bs", [("one", "n % 10 == 1 and n % 100 != 11"),
               ("few", "n % 10 >= 2 and n % 10 <= 4 and (n % 100 < 12 or n % 100 > 14)")],
     "other"),
    ("is", [("one", "n % 10 == 1 and n % 100 != 11")], "other"),
    ("ga", [("one", "n == 1"), ("two", "n == 2"), ("few", "n >= 3 and n <= 6"),
            ("many", "n >= 7 and n <= 10")], "other"),
    ("cy", [("zero", "n == 0"), ("one", "n == 1"), ("two", "n == 2"), ("few", "n == 3"),
            ("many", "n == 6")], "other"),
    ("mt", [("one", "n == 1"), ("two", "n == 2"),
            ("few", "n == 0 or (n % 100 >= 3 and n % 100 <= 10)"),
            ("many", "n % 100 >= 11 and n % 100 <= 19")], "other"),
]
RULE = {code: (forms, rest) for codes, forms, rest in RULES for code in codes.split()}

KEY = re.compile(r"[a-z0-9_]+")
PLACEHOLDER = re.compile(r"\{\{(.*?)\}\}")
NAME = re.compile(r"\s*([a-z][a-z0-9_]*)\s*(?:,\s*(number|fraction)\s*)?")
# Names the generated C needs for itself.
TAKEN_KEYS = {"count", "languages", "codes", "in"}
TAKEN_NAMES = set("""language out size forms digits args find fill number form written asm auto
break case char const continue default do double else enum extern float for goto if inline int long
register restrict return short signed sizeof static struct switch typedef union unsigned void
volatile while bool true false""".split())


class Fail(Exception):
    pass


def plural(code, n):
    """The form CLDR gives the whole number `n` in the language `code`."""
    forms, rest = RULE[code]
    return next((form for form, rule in forms if eval(rule, {"n": n})), rest)


def forms_of(code):
    forms, rest = RULE[code]
    return {form for form, _ in forms} | {rest}


def drawable():
    """The code points every text font has, from the shared table of the fonts."""
    out = set()
    for first, count in re.findall(r"\{0x([0-9a-f]+), (\d+), \d+\}", LATIN.read_text()):
        out.update(range(int(first, 16), int(first, 16) + int(count)))
    return out


def shown(path):
    try:
        return str(Path(path).resolve().relative_to(ROOT))
    except ValueError:
        return str(path)


def read(path, errors):
    """The texts of one file as {key: value}. Adds what is wrong to `errors`."""
    name = shown(path)

    def pairs(items):
        out = {}
        for key, value in items:
            if key in out:
                errors.append(f"{name}: {key} is there twice. Keep one of them.")
            out[key] = value
        return out

    try:
        data = json.loads(Path(path).read_text(encoding="utf-8-sig"), object_pairs_hook=pairs)
    except UnicodeDecodeError:
        raise Fail(f"{name}: the file is not UTF-8. Save it as UTF-8.")
    except json.JSONDecodeError as e:
        raise Fail(f"{name}, line {e.lineno}, column {e.colno}: this is not valid JSON ({e.msg}). "
                   "Look for a missing comma or quotation mark just before.")
    if not isinstance(data, dict):
        raise Fail(f'{name}: the file has to be one object, {{"key": "text", ...}}.')
    font = drawable()
    for key, value in data.items():
        if not KEY.fullmatch(key):
            errors.append(f"{name}: {key}: a key has only lower case letters a to z, digits and _.")
        elif not isinstance(value, str):
            errors.append(f"{name}: {key}: the value has to be text in quotation marks, "
                          "not a number, a list or a group of keys.")
        elif any(ord(c) < 0x20 or 0x7F <= ord(c) < 0xA0 for c in value):
            errors.append(f"{name}: {key}: the text has a line break or another control "
                          "character. A text is one line.")
        else:
            for c in dict.fromkeys(value):
                if ord(c) not in font:
                    errors.append(f"{name}: {key}: the fonts have no {c} (U+{ord(c):04X}). "
                                  "Use another character.")
    return {k: v for k, v in data.items() if KEY.fullmatch(k) and isinstance(v, str) and v}


def holes(name, key, value, errors):
    """The placeholders of a text as {name: 'int' or 'char'}."""
    out = {}
    for inside in PLACEHOLDER.findall(value):
        m = NAME.fullmatch(inside)
        if not m:
            errors.append(f"{name}: {key}: {{{{{inside}}}}} is not a placeholder this system "
                          "knows. Write {{name}} for a word or {{name, number}} for a number.")
            continue
        kind = {"number": "int", "fraction": "fraction"}.get(
            m.group(2), "int" if m.group(1) == "count" else "char")
        if kind == "fraction" and m.group(1) != "count":
            errors.append(f"{name}: {key}: only {{{{count, fraction}}}} can be a fraction.")
        if out.get(m.group(1), kind) != kind:
            errors.append(f"{name}: {key}: {{{{{m.group(1)}}}}} is once a number and once not.")
        out[m.group(1)] = kind
    return out


def spell(hole, kind):
    if kind == "fraction":
        return "{{count, fraction}}"
    return f"{{{{{hole}, number}}}}" if kind == "int" and hole != "count" else f"{{{{{hole}}}}}"


class Text:
    """One text: plain, with placeholders, or with plural forms. `args` are its placeholders in
    the order of the English text, `by_language` its forms in every language that has it."""

    def __init__(self, key, plural):
        self.key = key
        self.plural = plural
        self.english = {}
        self.args = {}
        self.by_language = {}


def load(folder):
    folder = Path(folder)
    errors = []
    files = sorted(folder.glob("*.json"))
    for path in files:
        if not re.fullmatch(r"[a-z]{2}", path.stem):
            errors.append(f"{shown(path)}: the name has to be the two letter code of the language "
                          "in ISO 639-1, such as pl.json.")
    files = [p for p in files if re.fullmatch(r"[a-z]{2}", p.stem)]
    english = folder / "en.json"
    if not english.exists():
        raise Fail(f"{shown(english)}: there is no English text. en.json is the reference.")
    order = ["en"] + sorted(p.stem for p in files if p.stem != "en")
    data = {code: read(folder / f"{code}.json", errors) for code in order}
    texts = reference(data["en"], shown(english), errors)
    missing = {}
    for code in order:
        missing[code] = translate(code, data[code], texts, shown(folder / f"{code}.json"), errors)
    if errors:
        raise Fail("\n".join(errors))
    return order, texts, missing


def split(key, english):
    m = re.fullmatch(r"(.+)_(zero|one|two|few|many|other)", key)
    if m and f"{m.group(1)}_other" in english:
        return m.group(1), m.group(2)
    return key, None


def reference(english, name, errors):
    texts = {}
    for key, value in english.items():
        base, form = split(key, english)
        if base in TAKEN_KEYS:
            errors.append(f"{name}: {base}: the code uses this name. Choose another key.")
        texts.setdefault(base, Text(base, bool(form))).english[form or "other"] = value
    for text in texts.values():
        for form in sorted(text.english, key=lambda f: f != "other"):
            for hole, kind in holes(name, text.key, text.english[form], errors).items():
                if text.args.setdefault(hole, kind) != kind:
                    errors.append(f"{name}: {text.key}: {{{{{hole}}}}} is once a number and once "
                                  "not.")
        if text.plural and "count" not in text.args:
            text.args = {"count": "int", **text.args}
        if text.args.get("count") == "fraction" and not text.plural:
            errors.append(f"{name}: {text.key}: {{{{count, fraction}}}} needs plural forms, "
                          f"such as {text.key}_one and {text.key}_other.")
        for hole in text.args:
            if hole in TAKEN_NAMES:
                errors.append(f"{name}: {text.key}: the code uses the name {{{{{hole}}}}}. "
                              "Choose another name.")
        if len(text.args) > 31:
            errors.append(f"{name}: {text.key}: a text has at most 31 placeholders.")
    return texts


def examples(code, form, fraction):
    whole = [str(n) for n in range(201) if plural(code, n) == form][:4]
    return ", ".join(whole + ["1.5"] if fraction and form == "other" else whole)


def translate(code, data, texts, name, errors):
    """Checks one language and keeps its texts in `texts`. Returns how many are missing."""
    found = {}
    plurals = {f"{t.key}_other" for t in texts.values() if t.plural}
    for key, value in data.items():
        base, form = split(key, plurals)
        text = texts.get(base)
        if not text or text.plural != bool(form):
            errors.append(f"{name}: {key} is not a key in en.json. Check the spelling, "
                          "or add the text to en.json first.")
            continue
        want = text.args
        got = holes(name, key, value, errors)
        for hole, kind in got.items():
            if hole not in want:
                errors.append(f"{name}: {key}: {{{{{hole}}}}} is not in the English text. It has "
                              + (", ".join(spell(h, k) for h, k in want.items()) or "none") + ".")
            elif kind != want[hole]:
                errors.append(f"{name}: {key}: write {spell(hole, want[hole])}, as in English.")
        for hole, kind in want.items():
            if hole not in got and not (text.plural and hole == "count"):
                errors.append(f"{name}: {key}: {spell(hole, kind)} is missing. The English text "
                              "has it, and the translation needs it too.")
        found.setdefault(base, {})[form or "other"] = value
    for base, forms in found.items():
        if not texts[base].plural:
            texts[base].by_language[code] = forms
            continue
        if code not in RULE:
            errors.append(f"{name}: the plural forms of language {code} are not known yet. "
                          "They go into RULES in tools/text/make.py.")
            continue
        # A fraction takes the form `other`, which Polish, for one, has for nothing else.
        fraction = texts[base].args["count"] == "fraction"
        need = forms_of(code) | ({"other"} if fraction else set())
        for form in sorted(need - set(forms), key=FORMS.index):
            errors.append(f"{name}: {base}_{form} is needed as well, for numbers such as "
                          f"{examples(code, form, fraction)}.")
        texts[base].by_language[code] = {f: v for f, v in forms.items() if f in need}
    return len(texts) - len(found)


# --- C ---


def literal(value, args):
    """A C string literal, with the bytes 1 to 31 for the placeholders."""
    out = []
    at = 0
    for m in PLACEHOLDER.finditer(value):
        out.append(escape(value[at:m.start()]))
        out.append(f"\\{list(args).index(NAME.fullmatch(m.group(1)).group(1)) + 1:03o}")
        at = m.end()
    out.append(escape(value[at:]))
    return '"' + "".join(out) + '"'


def escape(s):
    return s.replace("\\", "\\\\").replace('"', '\\"').replace("??", "?\\?")


def signature(text):
    """The declaration, wrapped at 100 columns as clang-format does."""
    line = f"char *text_{text.key}(const char *language, char *out, size_t size"
    indent = " " * (line.index("(") + 1)
    lines = []
    for param in params(text).split(", ")[1:]:
        if len(line) + len(param) + 3 > 100:
            lines.append(line + ",")
            line = indent + param
        else:
            line += ", " + param
    return "\n".join(lines + [line + ")"])


def params(text):
    return "".join(f", int {h}" if k == "int" else f", const char *{h}"
                   for h, k in text.args.items())


def header(source, order, texts):
    simple = [t for t in texts.values() if not t.args]
    filled = [t for t in texts.values() if t.args]
    out = [f"/* Made by tools/text/make.py from {source}.\n * Change the JSON files, not this. */",
           "#pragma once", "", "#include <stddef.h>", ""]
    if simple:
        out += ["typedef enum {", *[f"    TEXT_{t.key.upper()}," for t in simple],
                "    TEXT_COUNT", "} text_t;", ""]
    out += [f"enum {{ TEXT_LANGUAGES = {len(order)} }};", "",
            '/* "en" first, the others by code. */',
            "extern const char text_codes[TEXT_LANGUAGES][3];", ""]
    if simple:
        out += ['/* `language` is a code such as "pl". English for NULL, for a language that is '
                "not there\n * and for texts that are not translated. */",
                "const char *text_in(const char *language, text_t id);", ""]
    if filled:
        out += ["/* Texts with something to fill in, which comes in the order of the English "
                "text. `size` is at\n * least 1. They always end with a zero, cut between "
                "characters when `size` is too small, and\n * return `out`. */"]
        for t in filled:
            out.append(signature(t) + ";")
        out.append("")
    return "\n".join(out[:-1]) + "\n"


FIND = """static int find(const char *language)
{
    for (int i = TEXT_LANGUAGES - 1; language && i > 0; i--)
        if (language[0] == text_codes[i][0] && language[1] == text_codes[i][1] && !language[2])
            return i;
    return 0;
}
"""

NUMBER = """/* `n` in decimal. `out` has room for 12 bytes. */
static const char *number(char *out, int n)
{
    unsigned u = n < 0 ? 0u - (unsigned)n : (unsigned)n;
    char *p = out + 11;
    *p = 0;
    do
        *--p = (char)('0' + u % 10);
    while (u /= 10);
    if (n < 0)
        *--p = '-';
    return p;
}
"""

FILL = """/* Copies `from` with args[k - 1] in place of the byte k. Cuts between characters. */
static char *fill(char *out, size_t size, const char *from, const char *const *args)
{
    const char *arg = "";
    size_t n = 0;
    for (;;) {
        char c = *arg;
        if (c) {
            arg++;
        } else if ((unsigned char)(c = *from++) - 1u < 31u) {
            arg = args[c - 1];
            continue;
        }
        if (!c)
            break;
        if (n + 1 == size) {
            if ((c & 0xc0) == 0x80)
                while (n && (out[--n] & 0xc0) == 0x80)
                    ;
            break;
        }
        out[n++] = c;
    }
    out[n] = 0;
    return out;
}
"""


def condition(rule):
    return rule.replace(" and ", " && ").replace(" or ", " || ")


def plural_c(codes):
    lines = ["/* The plural form for `count`, from CLDR's rules for whole numbers. */",
             "static int plural(int language, int count)", "{",
             "    unsigned n = count < 0 ? 0u - (unsigned)count : (unsigned)count;",
             "    switch (language) {"]
    for codes_, forms, rest in RULES:
        here = [(i, c) for i, c in enumerate(codes) if c in codes_.split()]
        if not here:
            continue
        lines += [f"    case {i}: /* {c} */" for i, c in here]
        for form, rule in forms:
            lines += [f"        if ({condition(rule)})", f"            return {form.upper()};"]
        lines.append(f"        return {rest.upper()};")
    lines += ["    }", "    return OTHER;", "}", ""]
    return "\n".join(lines)


def function(t, order):
    out = [signature(t), "{"]
    ints = [h for h, k in t.args.items() if k == "int"]
    if t.plural:
        out.append("    static const char *const forms[TEXT_LANGUAGES][PLURALS] = {")
        for code in order:
            forms = t.by_language.get(code)
            if not forms:
                out.append(f"        {{0}}, /* {code} */")
                continue
            out.append("        {")
            out += [f"            [{f.upper()}] = {literal(forms[f], t.args)},"
                    for f in FORMS if f in forms]
            out.append(f"        }}, /* {code} */")
    else:
        out.append("    static const char *const forms[TEXT_LANGUAGES] = {")
        for code in order:
            value = t.by_language.get(code, t.by_language["en"])["other"]
            out.append(f"        {literal(value, t.args)}, /* {code} */")
    out.append("    };")
    if ints:
        out.append(f"    char digits[{len(ints)}][12];")
    args = ", ".join(f"number(digits[{ints.index(h)}], {h})" if k == "int" else h
                     for h, k in t.args.items())
    out.append(f"    const char *const args[] = {{{args}}};")
    which = "form(forms, find(language), count)" if t.plural else "forms[find(language)]"
    if t.args.get("count") == "fraction":
        which = "written(forms, find(language), count)"
    out += [f"    return fill(out, size, {which}, args);", "}", ""]
    return "\n".join(out)


FORM = """/* The form for `count`, in English when the language has none. */
static const char *form(const char *const forms[][PLURALS], int language, int count)
{
    const char *s = forms[language][plural(language, count)];
    return s ? s : forms[0][plural(0, count)];
}
"""

WRITTEN = """/* The form for `count` in digits. A fraction, with a point or comma, takes OTHER.
 * Above 199 the rules see only the last two digits, so a number of any length keeps its form. */
static const char *written(const char *const forms[][PLURALS], int language, const char *count)
{
    int n = 0;
    count += *count == '-';
    for (; *count >= '0' && *count <= '9'; count++) {
        n = n * 10 + (*count - '0');
        if (n >= 200)
            n = 100 + n % 100;
    }
    if ((*count == '.' || *count == ',') && count[1] >= '0' && count[1] <= '9')
        return forms[language][OTHER] ? forms[language][OTHER] : forms[0][OTHER];
    return form(forms, language, n);
}
"""


def align(text):
    """Lines in a row that end with a comment get it in one column, as clang-format does."""
    lines = text.split("\n")
    trailing = re.compile(r"(.*\S) +(/\*.*\*/)$")
    i = 0
    while i < len(lines):
        j = i
        while (j < len(lines) and trailing.match(lines[j])
               and not lines[j].lstrip().startswith("/*")):
            j += 1
        if j > i:
            parts = [trailing.match(line).groups() for line in lines[i:j]]
            width = max(len(code) for code, _ in parts)
            lines[i:j] = [f"{code.ljust(width)} {comment}" for code, comment in parts]
        i = j + 1
    return "\n".join(lines)


def source(source_name, order, texts):
    simple = [t for t in texts.values() if not t.args]
    filled = [t for t in texts.values() if t.args]
    plurals = [t for t in filled if t.plural]
    out = [f"/* Made by tools/text/make.py from {source_name}.\n"
           " * Change the JSON files, not this. */",
           '#include "text.h"', ""]
    if plurals:
        out += ["enum { ZERO, ONE, TWO, FEW, MANY, OTHER, PLURALS };", ""]
    out += ["const char text_codes[TEXT_LANGUAGES][3] = {"
            + ", ".join(f'"{c}"' for c in order) + "};", ""]
    for code in order:
        if not simple:
            break
        out.append(f"static const char *const in_{code}[TEXT_COUNT] = {{")
        for t in simple:
            value = t.by_language.get(code, t.by_language["en"])["other"]
            out.append(f"    [TEXT_{t.key.upper()}] = {literal(value, {})},")
        out += ["};", ""]
    if simple or filled:
        out.append(FIND)
    if simple:
        out += ["const char *text_in(const char *language, text_t id)", "{",
                "    static const char *const *const texts[TEXT_LANGUAGES] = {"
                + ", ".join(f"in_{c}" for c in order) + "};",
                "    return texts[find(language)][id];", "}", ""]
    if filled:
        if any("int" in t.args.values() for t in filled):
            out.append(NUMBER)
        out.append(FILL)
    if plurals:
        used = [c for c in order if c == "en" or any(c in t.by_language for t in plurals)]
        out.append(plural_c([c if c in used else None for c in order]))
        out.append(FORM)
        if any(t.args["count"] == "fraction" for t in plurals):
            out.append(WRITTEN)
    out += [function(t, order) for t in filled]
    return align("\n".join(out).rstrip("\n") + "\n")


def write(path, content):
    path = Path(path)
    if path.exists() and path.read_text(encoding="utf-8") == content:
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(path.suffix + ".new")
    tmp.write_text(content, encoding="utf-8")
    os.replace(tmp, path)


def main(argv):
    if len(argv) != 3:
        sys.exit(__doc__.strip())
    folder, out = Path(argv[1]), Path(argv[2])
    try:
        order, texts, missing = load(folder)
    except Fail as e:
        print(e, file=sys.stderr)
        return 1
    for code in order:
        if missing[code]:
            print(f"{shown(folder / (code + '.json'))}: {missing[code]} of {len(texts)} texts are "
                  "not translated yet, so they are shown in English.")
    name = shown(folder)
    write(out / "text.h", header(name, order, texts))
    write(out / "text.c", source(name, order, texts))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
