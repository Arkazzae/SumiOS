"""Writes apps/browser/js_names.h and the tables in apps/browser/js_lib.c, which have to stand in the
order of the names. Run it from the root of the repository after a change to the lists below:

    python3 -B tests/js/tables.py

tests/test_js_run.c checks the order."""
import re

NAMES = "apps/browser/js_names.h"
LIBRARY = "apps/browser/js_lib.c"
FIRST = 129  # the id of the first word. Before it come the letters and the empty name.

words = """
Array Boolean Error Function Infinity Iterator Math NaN Number Object RangeError ReferenceError
String Symbol SyntaxError TypeError E LN10 LN2 LOG10E LOG2E PI SQRT1_2 SQRT2 EPSILON
MAX_SAFE_INTEGER MAX_VALUE MIN_SAFE_INTEGER MIN_VALUE NEGATIVE_INFINITY POSITIVE_INFINITY __proto__
abs apply arguments assign at bind boolean bigint call callee cause caller charAt charCodeAt ceil
concat configurable constructor create defineProperties defineProperty default description done
entries enumerable every false filter find findIndex flat floor fill forEach freeze from
fromCharCode function get getOwnPropertyDescriptor getOwnPropertyNames getPrototypeOf globalThis has
hasInstance hasOwnProperty hasOwn includes index indexOf isArray isFinite isFrozen isInteger isNaN
isPrototypeOf isSealed isExtensible iterator join keys lastIndexOf length log map max message min
name next null number of object parseFloat parseInt pop pow preventExtensions print
propertyIsEnumerable prototype push random raw reduce replace return reverse round seal set
setPrototypeOf shift sign slice some sort splice split sqrt string substring symbol test toFixed
toLocaleString toPrimitive toString toStringTag trunc true undefined unshift value valueOf values
window writable size add delete clear then document
""".split()
words = [w for w in words if len(w) > 1]
internal = """
apply array call copy define defineProperty fields gather hasInstance instance join keys make object
others primitive toPrimitive TypeError
""".split()
symbols = {"symbol_fields": "fields", "symbol_iterator": "Symbol.iterator",
           "symbol_to_primitive": "Symbol.toPrimitive", "symbol_has_instance": "Symbol.hasInstance",
           "symbol_tag": "Symbol.toStringTag"}

# What each builtin has: the kind, the name, and what it is.
#   F a function in C    L one of js_library.h   C a builtin       P the prototype, which stays
#   V a constant number  D the same, one letter  I a small number  N a name
#   S a symbol           G a getter in C         E the empty text
TABLES = {
    "global": """
        C Array B_ARRAY; C Boolean B_BOOLEAN; C Error B_ERROR; C Function B_FUNCTION
        V Infinity D_INFINITY; V NaN D_NAN; C Math B_MATH; C Number B_NUMBER; C Object B_OBJECT
        C RangeError B_RANGE_ERROR; C ReferenceError B_REFERENCE_ERROR; C String B_STRING
        C Symbol B_SYMBOL; C SyntaxError B_SYNTAX_ERROR; C TypeError B_TYPE_ERROR
        C globalThis B_GLOBAL; F isFinite is_finite; F isNaN is_nan; F parseFloat parse_float
        F parseInt parse_int; F print print""",
    "internal": """
        F d_apply apply; F d_call invoke; F d_define set_own; F d_defineProperty define
        S d_hasInstance symbol_has_instance; F d_join joining; F d_keys all_keys; F d_make create
        F d_object is_object; S d_toPrimitive symbol_to_primitive; C d_TypeError B_TYPE_ERROR""",
    "math": """
        D @E D_E; V LN10 D_LN10; V LN2 D_LN2; V LOG10E D_LOG10E; V LOG2E D_LOG2E; V PI D_PI
        V SQRT1_2 D_SQRT1_2; V SQRT2 D_SQRT2; F abs abs; F ceil ceil; F floor floor; F max max
        F min min; F pow pow; F random random; F round round; F sign sign; F sqrt sqrt; F trunc trunc""",
    "iterator_proto": "F symbol_iterator itself",
    "cursor_proto": "F next next",
    "object": """
        L assign assign; L create create; L defineProperties define_all; F defineProperty define
        L entries entries; F freeze freeze; F getOwnPropertyDescriptor describe
        F getOwnPropertyNames names; F getPrototypeOf get_proto; F hasOwn has_own
        F isFrozen is_frozen; F keys keys; I length 1; N name Object; P prototype B_OBJECT_PROTO
        F setPrototypeOf set_proto; L values values""",
    "object_proto": """
        G __proto__ proto; C constructor B_OBJECT; F hasOwnProperty has_own_property
        F isPrototypeOf is_proto_of; F propertyIsEnumerable is_enumerable
        F toLocaleString object_text; F toString object_text; F valueOf itself""",
    "function": "I length 1; N name Function; P prototype B_FUNCTION_PROTO",
    "function_proto": """
        F apply apply; L bind bind; F call call; C constructor B_FUNCTION; F toString function_text""",
    "array": "F isArray is_array; I length 1; N name Array; P prototype B_ARRAY_PROTO",
    "array_proto": """
        F concat concat; C constructor B_ARRAY; F entries array_entries; L filter filter
        L forEach for_each; F includes includes; F indexOf index_of; F join join; F keys array_keys
        L map map; F pop pop; F push push; L reduce reduce; F reverse reverse; F shift shift
        F slice slice; F splice splice; F toString array_text; F unshift unshift
        F values array_values; F symbol_iterator array_values""",
    "string": """
        F fromCharCode from_char_code; I length 1; N name String; P prototype B_STRING_PROTO""",
    "string_proto": """
        F charAt char_at; F charCodeAt char_code_at; C constructor B_STRING; F indexOf string_index_of
        F slice string_slice; F split split; F substring substring; F toString string_text
        F valueOf string_text; F symbol_iterator string_values""",
    "number": """
        V EPSILON D_EPSILON; V MAX_SAFE_INTEGER D_MAX_SAFE; V MAX_VALUE D_MAX
        V MIN_SAFE_INTEGER D_MIN_SAFE; V MIN_VALUE D_MIN; V NEGATIVE_INFINITY D_NEGATIVE; V NaN D_NAN
        V POSITIVE_INFINITY D_INFINITY; F isFinite number_is_finite; F isInteger is_integer
        F isNaN number_is_nan; I length 1; N name Number; F parseFloat parse_float
        F parseInt parse_int; P prototype B_NUMBER_PROTO""",
    "number_proto": """
        C constructor B_NUMBER; F toString number_text; F valueOf number_value""",
    "boolean": "I length 1; N name Boolean; P prototype B_BOOLEAN_PROTO",
    "boolean_proto": """
        C constructor B_BOOLEAN; F toString boolean_text; F valueOf boolean_value""",
    "symbol": """
        S hasInstance symbol_has_instance; S iterator symbol_iterator; I length 0; N name Symbol
        P prototype B_SYMBOL_PROTO; S toPrimitive symbol_to_primitive; S toStringTag symbol_tag""",
    "symbol_proto": """
        C constructor B_SYMBOL; G description description; F toString symbol_text; F valueOf itself""",
}
for kind in ["", "Type", "Range", "Reference", "Syntax"]:
    name = (kind.lower() + "_error").lstrip("_")
    builtin = "B_" + name.upper()
    TABLES[name] = f"I length 1; N name {kind}Error; P prototype {builtin}_PROTO"
    TABLES[name + "_proto"] = (("" if kind else "F toString error_text; ") +
                               f"E message; C constructor {builtin}; N name {kind}Error")


HIDDEN = "KEY_HIDDEN"
FIXED = "KEY_HIDDEN | KEY_CONST | KEY_FIXED"


def write_names():
    entries = [(w, f"A({w})") for w in set(words)]
    entries += [("$" + w, f'W(d_{w}, "${w}")') for w in internal]
    entries.sort(key=lambda e: e[0].encode())
    lines, line = [], ""
    for _, entry in entries:
        if len(line) + len(entry) + 1 > 100:
            lines.append(line)
            line = ""
        line = (line + " " + entry).strip()
    lines.append(line)
    line = ""
    for key, text in symbols.items():
        entry = f'S({key}, "{text}")'
        if len(line) + len(entry) + 1 > 100:
            lines.append(line)
            line = ""
        line = (line + " " + entry).strip()
    lines.append(line)
    old = open(NAMES).read()
    head = old[:old.index("/* clang-format off */")]
    with open(NAMES, "w") as f:
        f.write(head + "/* clang-format off */\n" + "\n".join(lines) + "\n/* clang-format on */\n")
    order = [re.match(r"\w\((\w+)", e).group(1) for _, e in entries] + list(symbols)
    return {name: FIRST + i for i, name in enumerate(order)}


def row(kind, name, value):
    what, flags, text = {
        "F": ("FIXED_NATIVE", HIDDEN, "FN_" + value),
        "L": ("FIXED_LIBRARY", HIDDEN, "LIB_" + value),
        "C": ("FIXED_BUILTIN", HIDDEN, value),
        "P": ("FIXED_BUILTIN", FIXED, value),
        "V": ("FIXED_DOUBLE", FIXED, value),
        "D": ("FIXED_DOUBLE", FIXED, value),
        "I": ("FIXED_INT", "KEY_HIDDEN | KEY_CONST", value),
        "N": ("FIXED_NAME", HIDDEN, "A_" + value),
        "S": ("FIXED_SYMBOL", FIXED, "A_" + value),
        # Only __proto__ can be set as well.
        "G": ("FIXED_NATIVE", "KEY_HIDDEN | KEY_PAIR" + ("" if value == "proto" else " | KEY_CONST"),
              "FN_" + value),
        "E": ("FIXED_NAME", HIDDEN, "NAME_EMPTY"),
    }[kind]
    return f"    {{{name}, {what}, {flags}, {text}}},"


def write_tables(ids):
    out = []
    for table, text in TABLES.items():
        rows = {}
        for entry in filter(None, (e.split() for e in re.split(r"[;\n]", text))):
            kind, name, value = entry[0], entry[1], entry[2] if len(entry) > 2 else ""
            letter = name.startswith("@")  # A name of one letter is the letter itself.
            key = ord(name[1]) if letter else ids[name]
            assert key not in rows, (table, name)
            rows[key] = row(kind, f"'{name[1]}'" if letter else "A_" + name, value)
        body = "\n".join(rows[key] for key in sorted(rows))
        out.append(f"static const js_fixed_t {table}_table[] = {{\n{body}\n}};")
    source = open(LIBRARY).read()
    begin, end = source.index("/* tables */"), source.index("/* end of the tables */")
    with open(LIBRARY, "w") as f:
        f.write(source[:begin] + "/* tables */\n" + "\n".join(out) + "\n" + source[end:])


write_tables(write_names())
