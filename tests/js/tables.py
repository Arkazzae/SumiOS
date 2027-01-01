"""Writes apps/browser/js_names.h and the tables in apps/browser/js_lib.c, which have to stand in the
order of the names, and apps/browser/js_library.h from js_library.js. Run it from the root of the
repository after a change to that file or to the lists below:

    python3 -B tests/js/tables.py

tests/test_js_run.c checks the order."""
import re

NAMES = "apps/browser/js_names.h"
LIBRARY = "apps/browser/js_lib.c"
SCRIPTS = "apps/browser/js_library"
ERRORS = "apps/browser/js_errors.h"
FIRST = 129  # the id of the first word. Before it come the letters and the empty name.

words = """
Array Boolean Error Function Infinity Iterator Math NaN Number Object RangeError ReferenceError
String Symbol SyntaxError TypeError E LN10 LN2 PI EPSILON MAX_SAFE_INTEGER MAX_VALUE
MIN_SAFE_INTEGER MIN_VALUE NEGATIVE_INFINITY POSITIVE_INFINITY __proto__ abs apply arguments assign
at bind boolean bigint call callee cause caller charAt charCodeAt ceil concat configurable
constructor create defineProperties defineProperty default description done entries enumerable
every false filter find findIndex flat floor fill forEach freeze from fromCharCode function get
getOwnPropertyDescriptor getOwnPropertyNames getPrototypeOf globalThis has hasInstance
hasOwnProperty hasOwn includes index indexOf isArray isFinite isFrozen isInteger isNaN
isPrototypeOf isSealed isExtensible iterator join keys lastIndexOf length log map max message min
name next null number of object parseFloat parseInt pop pow preventExtensions print
propertyIsEnumerable prototype push random raw reduce replace return reverse round seal set
setPrototypeOf shift sign slice some sort splice split sqrt string substring symbol test toFixed
toLocaleString toPrimitive toString toStringTag trunc true undefined unshift value valueOf values
window writable size add delete clear then document RegExp exec source flags global ignoreCase
multiline lastIndex input match matchAll replaceAll search startsWith endsWith trim trimStart
trimEnd toLowerCase toUpperCase toLocaleLowerCase toLocaleUpperCase repeat substr fromCodePoint
getOwnPropertySymbols isSafeInteger exp log2 log10 sin cos atan atan2 hypot imul padStart padEnd
localeCompare normalize fromEntries flatMap for encodeURIComponent encodeURI escape
decodeURIComponent decodeURI unescape Date UTC now getTime setTime getTimezoneOffset toISOString
toUTCString toGMTString toDateString toLocaleDateString toLocaleTimeString getFullYear
getUTCFullYear getMonth getUTCMonth getDate getUTCDate getHours getUTCHours getMinutes
getUTCMinutes getSeconds getUTCSeconds getMilliseconds getUTCMilliseconds getDay getUTCDay
setFullYear setMonth setDate setHours setMinutes setSeconds setMilliseconds Promise resolve reject
all race catch finally queueMicrotask Map Set WeakMap WeakSet JSON parse stringify toJSON
Node Element Document html head body title textarea script style noscript template svg pre table
class type src async defer nomodule
firstChild lastChild nextSibling previousSibling firstElementChild lastElementChild
nextElementSibling previousElementSibling parentNode parentElement children childNodes contains
isConnected nodeType nodeName localName tagName appendChild insertBefore replaceChild append prepend
replaceChildren before after replaceWith removeChild remove cloneNode createElement createElementNS
createTextNode createComment createDocumentFragment Image img textContent innerText data nodeValue
innerHTML outerHTML getAttribute hasAttribute setAttribute removeAttribute querySelector
getElementById matches closest querySelectorAll getElementsByTagName getElementsByClassName
getElementsByName dataset classList getComputedStyle setProperty getPropertyValue removeProperty
toggle cssText documentElement readyState currentScript loading interactive complete select option
selected checked disabled hidden content id className href target HTMLElement activeElement rel
htmlFor placeholder alt
""".split()
words = [w for w in words if len(w) > 1]
internal = """
find apply array call copy define defineAll defineProperty fields gather hasInstance instance join
keys make object others primitive throw toPrimitive exec global fill replace findAll RegExp values
slice seek list iterator isArray min pad later Promise begin settle wait resolve put clear walk
Iterator quote ownKeys parse document window
""".split()
symbols = {"symbol_fields": "fields", "symbol_iterator": "Symbol.iterator",
           "symbol_to_primitive": "Symbol.toPrimitive", "symbol_has_instance": "Symbol.hasInstance",
           "symbol_tag": "Symbol.toStringTag"}

# What the nodes of a document that are no elements are called.
marks = {"n_comment": "#comment", "n_document": "#document", "n_fragment": "#document-fragment",
         "n_text": "#text", "ld_json": "application/ld+json"}

# What each builtin has: the kind, the name, and what it is.
#   F a function in C    L one of js_library.h   C a builtin       P the prototype, which stays
#   V a constant number  D the same, one letter  I a small number  N a name
#   W a small number that can be set
#   S a symbol           G a getter in C         H a getter of js_library.h
#   E the empty text     A a getter and setter in C             R what stands for an attribute, and
#   B both of js_library.h                                     Y whether there is such an attribute
TABLES = {
    "global": """
        C Array B_ARRAY; C Boolean B_BOOLEAN; C Error B_ERROR; C Function B_FUNCTION
        V Infinity D_INFINITY; V NaN D_NAN; C Math B_MATH; C Number B_NUMBER; C Object B_OBJECT
        C RangeError B_RANGE_ERROR; C RegExp B_REGEXP; C ReferenceError B_REFERENCE_ERROR
        C String B_STRING; C Symbol B_SYMBOL; C SyntaxError B_SYNTAX_ERROR
        C TypeError B_TYPE_ERROR; C globalThis B_GLOBAL; C window B_GLOBAL; C JSON B_JSON
        F encodeURIComponent encode; F encodeURI encode_uri; F escape escape
        F decodeURIComponent decode; F decodeURI decode_uri; F unescape unescape; C Date B_DATE
        C Promise B_PROMISE; L queueMicrotask soon; C Map B_MAP; C Set B_SET
        C WeakMap B_WEAK_MAP; C WeakSet B_WEAK_SET; F isFinite is_finite; F isNaN is_nan
        F parseFloat parse_float; F parseInt parse_int; F print print; C Node B_NODE
        C Element B_ELEMENT; C HTMLElement B_ELEMENT; C Document B_DOCUMENT; F Image image
        F getComputedStyle computed_style""",
    "internal": """
        F d_apply apply; F d_call invoke; F d_define set_own; F d_defineProperty define
        L d_defineAll define_all; S d_hasInstance symbol_has_instance; F d_join joining
        F d_keys all_keys; F d_make create; F d_object is_object
        S d_toPrimitive symbol_to_primitive; F d_throw throw; F d_exec exec_from
        F d_global goes_over; F d_fill fill; L d_replace swap; L d_findAll find_all
        C d_RegExp B_REGEXP; F d_values array_values; F d_slice cut; L d_seek seek
        L d_list list; S d_iterator symbol_iterator; F d_isArray is_array; F d_min min
        L d_pad pad; F d_quote quote; F d_ownKeys keys; F d_parse parse_html; C d_window B_GLOBAL; F d_later later; C d_Promise B_PROMISE
        L d_begin begin; L d_settle settle; L d_wait wait; L d_resolve resolved; F d_find find
        L d_put put; L d_clear clear; L d_walk walk; C d_Iterator B_ITERATOR_PROTO""",
    "math": """
        D @E D_E; V LN10 D_LN10; V LN2 D_LN2; V PI D_PI; F abs abs; F ceil ceil; F floor floor
        F max max; F min min; F pow pow; F random random; F round round; F sign sign
        F sqrt sqrt; F trunc trunc; F exp exp; F log log; F log2 log2; F log10 log10; F sin sin
        F cos cos; F atan atan; F atan2 atan2; F hypot hypot; F imul imul""",
    "iterator_proto": "F symbol_iterator itself",
    "json": "F parse json_parse; L stringify stringify",
    "cursor_proto": "F next next",
    "object": """
        L assign assign; L create create; L defineProperties define_all; F defineProperty define
        L entries entries; F freeze freeze; F getOwnPropertyDescriptor describe
        F getOwnPropertyNames names; F getPrototypeOf get_proto; F hasOwn has_own
        F isFrozen is_frozen; F keys keys; I length 1; N name Object; P prototype B_OBJECT_PROTO
        F setPrototypeOf set_proto; L values values; F getOwnPropertySymbols symbols
        F isExtensible is_extensible; F isSealed is_frozen; F seal first
        F preventExtensions first; L fromEntries from_entries""",
    "object_proto": """
        G __proto__ proto; C constructor B_OBJECT; F hasOwnProperty has_own_property
        F isPrototypeOf is_proto_of; F propertyIsEnumerable is_enumerable
        F toLocaleString object_text; F toString object_text; F valueOf itself""",
    "function": "I length 1; N name Function; P prototype B_FUNCTION_PROTO",
    "function_proto": """
        F apply apply; L bind bind; F call call; C constructor B_FUNCTION
        F toString function_text""",
    "array": "F isArray is_array; L from from; L of of; I length 1; N name Array; P prototype B_ARRAY_PROTO",
    "array_proto": """
        F concat concat; C constructor B_ARRAY; F entries array_entries; L filter filter
        L forEach for_each; F includes includes; F indexOf index_of; F join join
        F keys array_keys; L map map; F pop pop; L some some; L every every; L find find
        L findIndex find_index; L lastIndexOf last_index_of; L sort sort; L fill fill
        L flat flat; L flatMap flat_map; L at at; F push push; L reduce reduce
        F reverse reverse; F shift shift; F slice slice; F splice splice; F toString array_text
        F unshift unshift; F values array_values; F symbol_iterator array_values""",
    "string": """
        F fromCharCode from_char_code; F fromCodePoint from_code_point; I length 1
        N name String; P prototype B_STRING_PROTO""",
    "string_proto": """
        F charAt char_at; F charCodeAt char_code_at; C constructor B_STRING
        F indexOf string_index_of; F slice string_slice; F split split; F substring substring
        F toString string_text; L replace replace; L replaceAll replace_all; L match match
        L matchAll match_all; L search search; F includes string_includes
        F startsWith starts_with; F endsWith ends_with; F lastIndexOf string_last_index_of
        F trim trim; F trimStart trim_start; F trimEnd trim_end; F toLowerCase lower
        F toUpperCase upper; F toLocaleLowerCase lower; F toLocaleUpperCase upper
        L repeat repeat; F concat string_concat; F substr substr; L at at; L padStart pad_start
        L padEnd pad_end; L localeCompare compare; F normalize string_text
        F valueOf string_text; F symbol_iterator string_values""",
    "number": """
        V EPSILON D_EPSILON; V MAX_SAFE_INTEGER D_MAX_SAFE; V MAX_VALUE D_MAX
        V MIN_SAFE_INTEGER D_MIN_SAFE; V MIN_VALUE D_MIN; V NEGATIVE_INFINITY D_NEGATIVE
        V NaN D_NAN; V POSITIVE_INFINITY D_INFINITY; F isFinite number_is_finite
        F isInteger is_integer; F isNaN number_is_nan; F isSafeInteger is_safe; I length 1
        N name Number; F parseFloat parse_float; F parseInt parse_int
        P prototype B_NUMBER_PROTO""",
    "number_proto": """
        C constructor B_NUMBER; F toString number_text; F toFixed to_fixed
        F toLocaleString number_text; F valueOf number_value""",
    "boolean": "I length 1; N name Boolean; P prototype B_BOOLEAN_PROTO",
    "boolean_proto": """
        C constructor B_BOOLEAN; F toString boolean_text; F valueOf boolean_value""",
    "symbol": """
        S hasInstance symbol_has_instance; F for symbol_for; S iterator symbol_iterator
        I length 0; N name Symbol; P prototype B_SYMBOL_PROTO; S toPrimitive symbol_to_primitive
        S toStringTag symbol_tag""",
    "regexp": "I length 2; N name RegExp; P prototype B_REGEXP_PROTO",
    "regexp_proto": """
        C constructor B_REGEXP; F exec exec; G flags flags; G global global; W lastIndex 0
        G ignoreCase ignore_case; G multiline multiline; G source source; F test test
        L toString regex_text""",
    "map": "I length 0; N name Map; P prototype B_MAP_PROTO",
    "map_proto": """
        C constructor B_MAP; L get get; L set put; L has has; L delete remove; L clear clear
        H size size; L forEach each; L entries pairs; L keys keys_of; L values values_of
        L symbol_iterator pairs; N symbol_tag Map""",
    "set": "I length 0; N name Set; P prototype B_SET_PROTO",
    "set_proto": """
        C constructor B_SET; L add add; L has has; L delete remove; L clear clear; H size size
        L forEach each; L entries pairs; L keys values_of; L values values_of
        L symbol_iterator values_of; N symbol_tag Set""",
    "weak_map": "I length 0; N name WeakMap; P prototype B_WEAK_MAP_PROTO",
    "weak_map_proto": """
        C constructor B_WEAK_MAP; L get get; L set put; L has has; L delete remove
        N symbol_tag WeakMap""",
    "weak_set": "I length 0; N name WeakSet; P prototype B_WEAK_SET_PROTO",
    "weak_set_proto": """
        C constructor B_WEAK_SET; L add add; L has has; L delete remove; N symbol_tag WeakSet""",
    "promise": """
        I length 1; N name Promise; P prototype B_PROMISE_PROTO; L resolve resolved
        L reject rejected; L all all; L race race""",
    "promise_proto": """
        C constructor B_PROMISE; L then then; L catch catch; L finally finally
        N symbol_tag Promise""",
    "date": """
        I length 7; N name Date; P prototype B_DATE_PROTO; F UTC date_utc; F now now
        F parse date_parse""",
    "date_proto": """
        C constructor B_DATE; F getFullYear get_year; F getMonth get_month; F getDate get_day
        F getHours get_hours; F getMinutes get_minutes; F getSeconds get_seconds
        F getMilliseconds get_milliseconds; F getDay get_weekday; F getUTCFullYear get_utc_year
        F getUTCMonth get_utc_month; F getUTCDate get_utc_day; F getUTCHours get_utc_hours
        F getUTCMinutes get_utc_minutes; F getUTCSeconds get_utc_seconds
        F getUTCMilliseconds get_utc_milliseconds; F getUTCDay get_utc_weekday
        F getTimezoneOffset date_zone; F setFullYear set_year; F setMonth set_month
        F setDate set_day; F setHours set_hours; F setMinutes set_minutes
        F setSeconds set_seconds; F setMilliseconds set_milliseconds; F getTime number_value
        F valueOf number_value; F setTime set_time; F toISOString date_iso; F toJSON date_json
        F toUTCString date_utc_text; F toGMTString date_utc_text; F toString date_text
        F toDateString date_text_date; F toLocaleString date_local
        F toLocaleDateString date_local_date; F toLocaleTimeString date_local_time
        L symbol_to_primitive date_primitive; N symbol_tag Date""",
    "node": "I length 0; N name Node; P prototype B_NODE_PROTO",
    "node_proto": """
        C constructor B_NODE; G firstChild first_child; G lastChild last_child
        G nextSibling next_sibling; G previousSibling previous_sibling
        G firstElementChild first_element; G lastElementChild last_element
        G nextElementSibling next_element; G previousElementSibling previous_element
        G parentNode parent; G parentElement parent_element; G children children
        G childNodes child_nodes; F contains contains; G isConnected is_connected
        G nodeType node_type; G nodeName node_name; G tagName node_name; G localName local_name
        F appendChild append_child; F insertBefore insert_before; F replaceChild replace_child
        F append append; F prepend prepend; F replaceChildren replace_children; F before before
        F after after; F replaceWith replace_with; F remove remove_node
        F removeChild remove_child; F cloneNode clone_node; A textContent text
        A innerText text; A data text; A nodeValue text; F querySelector query
        F getElementById by_id; F querySelectorAll query_all; F getElementsByTagName by_tag
        F getElementsByClassName by_class; F getElementsByName by_name""",
    "element": "I length 0; N name Element; P prototype B_ELEMENT_PROTO",
    "element_proto": """
        C constructor B_ELEMENT; A innerHTML html; A outerHTML outer_html
        F getAttribute get_attribute; F hasAttribute has_attribute; F setAttribute set_attribute
        F removeAttribute remove_attribute; F matches matches; F closest closest; A value value
        A style style; G dataset dataset; G classList classes; R id id; R className class
        R href href; R src src; R name name; R type type; R title title; R rel rel; R alt alt
        R target target; R htmlFor for; R content content; R placeholder placeholder
        Y checked checked; Y selected selected; Y disabled disabled; Y hidden hidden
        Y async async; Y defer defer""",
    "document": "I length 0; N name Document; P prototype B_DOCUMENT_PROTO",
    "document_proto": """
        C constructor B_DOCUMENT; G documentElement document_element; G head head; G body body
        G activeElement body; F createElement create_element; F createElementNS create_in_space
        F createTextNode create_text; F createComment create_comment
        F createDocumentFragment create_fragment; G readyState ready_state
        G currentScript current_script""",
    "style_proto": """
        F setProperty set_property; F getPropertyValue get_property
        F removeProperty remove_property""",
    "classes_proto": """
        F add class_add; F remove class_remove; F toggle class_toggle
        F contains class_contains""",
    "symbol_proto": """
        C constructor B_SYMBOL; G description description; F toString symbol_text
        F valueOf itself""",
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
    entries += [(text, f'W({key}, "{text}")') for key, text in marks.items()]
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
        "W": ("FIXED_INT", HIDDEN, value),
        "N": ("FIXED_NAME", HIDDEN, "A_" + value),
        "S": ("FIXED_SYMBOL", FIXED, "A_" + value),
        # Only __proto__ can be set as well.
        "H": ("FIXED_LIBRARY", "KEY_HIDDEN | KEY_PAIR | KEY_CONST", "LIB_" + value),
        "G": ("FIXED_NATIVE", "KEY_HIDDEN | KEY_PAIR" + ("" if value == "proto" else " | KEY_CONST"),
              "FN_" + value),
        "E": ("FIXED_NAME", HIDDEN, "NAME_EMPTY"),
        "A": ("FIXED_NATIVE", "KEY_HIDDEN | KEY_PAIR", "FN_" + value),
        "B": ("FIXED_LIBRARY", "KEY_HIDDEN | KEY_PAIR", "LIB_" + value),
        "R": ("FIXED_ATTRIBUTE", "KEY_HIDDEN | KEY_PAIR", "A_" + value),
        "Y": ("FIXED_ATTRIBUTE", "KEY_HIDDEN | KEY_PAIR", "NATIVE_ID + 1 + A_" + value),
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


TOKEN = re.compile(r"""(?P<space>\s+|//[^\n]*)|(?P<word>[\w$#]+)|(?P<text>'(?:[^'\\]|\\.)*')|
    (?P<sign>\.\.\.|=>|[=!]==?|[<>]=|&&|\|\||\?\?|\+\+|--|[-+*|&^/%]=|<<|>>>?|[`{}()\[\];,<>+\-*/%&|^!~?:=.])""", re.X)


def short(code):
    """The same function in fewer bytes: its variables get names of one letter."""
    tokens, at = [], 0
    while at < len(code):
        m = TOKEN.match(code, at)
        assert m, code[at:at + 40]
        at = m.end()
        if m.lastgroup != "space":
            tokens.append(m.group())
    word = re.compile(r"[A-Za-z_]\w*$")
    own, depth = [], 0
    for i, t in enumerate(tokens):
        # What stands behind let, const, catch and function, and between commas at the same depth.
        if t in ("let", "const"):
            depth, j = 0, i + 1
            names = True
            while depth or tokens[j] not in (";", "of", "in"):
                if names and word.match(tokens[j]):
                    own.append(tokens[j])
                    names = False
                depth += (tokens[j] in "([{") - (tokens[j] in ")]}")
                names = names or (not depth and tokens[j] == ",")
                j += 1
        elif t in ("function", "catch") and tokens[i + 1] == "(":
            j = i + 2
            while tokens[j] != ")":
                if word.match(tokens[j]) and tokens[j] != "this" and tokens[j - 1] != ".":
                    own.append(tokens[j])
                j += 1
    own = list(dict.fromkeys(own))
    others = {t for i, t in enumerate(tokens) if word.match(t) and t not in own}
    free = [c for c in "abcdefghijklmnopqrstuvwxyzABCDEFGH" if c not in others]
    to = {name: name for name in own if len(name) == 1}
    for name in own:
        if name not in to:
            to[name] = next(c for c in free if c not in to.values())
    out = ""
    for i, t in enumerate(tokens):
        before, behind = tokens[i - 1] if i else "", tokens[i + 1] if i + 1 < len(tokens) else ""
        key = before == "." or (behind == ":" and before in ("{", ","))
        t = "let" if t == "const" else to.get(t, t) if not key else t
        if out and re.match(r"[\w$]", t[0]) and re.match(r"[\w$]", out[-1]):
            out += " "
        out += t
    return out.replace(";}", "}")


def write_library():
    source = open(SCRIPTS + ".js").read()
    errors = re.findall(r"^E\((\w+)", open(ERRORS).read(), re.M)  # $throw(E_X) gets its number.
    out = []
    for m in re.finditer(r"^//: (\w+) (\w+) (\d+)\nfunction (.*?)(?=^//|\Z)", source, re.M | re.S):
        text = short("function " + m[4].strip())[len("function"):]
        text = re.sub(r"\bE_(\w+)", lambda e: str(errors.index(e[1])), text)
        text = text.replace("\\", "\\\\").replace('"', '\\"')
        lines = [text[i:i + 90] for i in range(0, len(text), 90)]
        while len(lines) > 1 and any(line.endswith("\\") for line in lines[:-1]):
            i = next(i for i, line in enumerate(lines[:-1]) if line.endswith("\\"))
            lines[i], lines[i + 1] = lines[i][:-1], "\\" + lines[i + 1]
        out.append(f"L({m[1]}, {m[2]}, {m[3]},\n" + "\n".join(f'  "{line}"' for line in lines) + ")")
    with open(SCRIPTS + ".h", "w") as f:
        f.write("/* L(what it is called in C, its name, `length`, its text from the bracket on). Made from\n"
                " * js_library.js by tests/js/tables.py. */\n/* clang-format off */\n" +
                "\n".join(out) + "\n/* clang-format on */\n")


write_library()
write_tables(write_names())
