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
htmlFor placeholder alt ownerDocument addEventListener removeEventListener dispatchEvent Event
CustomEvent MouseEvent KeyboardEvent createEvent initEvent initCustomEvent preventDefault bubbles
stopPropagation stopImmediatePropagation cancelable defaultPrevented detail click load error
DOMContentLoaded setTimeout setInterval requestAnimationFrame clearTimeout clearInterval
cancelAnimationFrame IntersectionObserver MutationObserver ResizeObserver observe unobserve
disconnect localStorage sessionStorage getItem setItem removeItem key insertAdjacentHTML
insertAdjacentElement getBoundingClientRect matchMedia write writeln location protocol host hostname
port pathname hash origin reload submit navigator screen history performance console userAgent
SumiBrowser language en width height availWidth availHeight pushState replaceState warn info debug
mark measure getEntriesByType innerWidth innerHeight pageXOffset pageYOffset scrollX scrollY
devicePixelRatio scrollTo scrollBy focus blur scrollIntoView open close alert self top parent frames
defaultView referrer offsetWidth offsetHeight offsetTop offsetLeft clientWidth clientHeight
scrollWidth scrollHeight scrollTop scrollLeft customElements timeStamp maxTouchPoints URL
URLSearchParams searchParams getAll DOMParser parseFromString implementation createHTMLDocument
compareDocumentPosition getAttributeNames attributes importNode NodeList HTMLCollection Text Comment
DocumentFragment SVGElement define whenDefined visibilityState visible form button iframe is
getOwnPropertyDescriptors platform onhashchange getRootNode defaultValue time timeEnd reduceRight
scrollingElement baseURI domain getEntriesByName btoa atob DOMTokenList PerformanceObserver
tan asin acos toPrecision text dir lang action method media getClientRects ShadowRoot options
elements selectedIndex throw fetch XMLHttpRequest send abort setRequestHeader getResponseHeader
getAllResponseHeaders overrideMimeType status statusText response responseText responseType
responseURL timeout withCredentials DONE AbortController FormData cookie
""".split()
words = [w for w in words if len(w) > 1]
symbols = {"symbol_fields": "fields", "symbol_iterator": "Symbol.iterator",
           "symbol_to_primitive": "Symbol.toPrimitive", "symbol_has_instance": "Symbol.hasInstance",
           "symbol_tag": "Symbol.toStringTag"}

# What the nodes of a document that are no elements are called.
marks = {"n_comment": "#comment", "n_document": "#document", "n_fragment": "#document-fragment",
         "n_text": "#text", "ld_json": "application/ld+json"}

# What only the library has, where $ stands before the names. The kinds are those of TABLES.
INTERNAL = """
        F apply apply; F call invoke; F define set_own; F defineProperty define
        L defineAll define_all; S hasInstance symbol_has_instance; F join joining
        F keys all_keys; F make create; F object is_object; F callable callable
        S toPrimitive symbol_to_primitive; F throw throw; F exec exec_from
        F global goes_over; F fill fill; L replace swap; L findAll find_all
        C RegExp B_REGEXP; F values array_values; F slice cut; L seek seek
        L list list; S iterator symbol_iterator; F isArray is_array; F min min
        L pad pad; F quote quote; F ownKeys keys; F parse parse_html; C window B_GLOBAL
        L listen listen_to; L fire fire; L send send; C Event B_EVENT; F own has_own
        C Node B_NODE; C document B_PAGE; L copy copy; F write write; C Function B_FUNCTION; F later later; C Promise B_PROMISE
        L begin begin; L settle settle; L wait wait; L resolve resolved; F find find
        L put put; L clear clear; L walk walk; C URLSearchParams B_PARAMS
        F decode decode; F encode encode; L changed params_changed; L entries entries;
        F names names; F describe describe; L behind behind; F goOn go_on; C Iterator B_ITERATOR_PROTO
        F soon soon; F ask ask; F lower lower; F json json_parse; C Error B_ERROR
        L header header; L response response; L named named
"""

# What each builtin has: the kind, the name, and what it is.
#   F a function in C    L one of js_library.h   C a builtin       P the prototype, which stays
#   V a constant number  D the same, one letter  I a small number  N a name
#   W a small number that can be set
#   S a symbol           G a getter in C         H a getter of js_library.h
#   E the empty text     A a getter and setter in C             R what stands for an attribute, and
#   B both of js_library.h                                     Y whether there is such an attribute
#   T the class of the nodes with that name
TABLES = {
    "global": """
        C Array B_ARRAY; C Boolean B_BOOLEAN; C Error B_ERROR; C Function B_FUNCTION
        V Infinity D_INFINITY; V NaN D_NAN; C Math B_MATH; C Number B_NUMBER; C Object B_OBJECT
        C RangeError B_RANGE_ERROR; C RegExp B_REGEXP; C ReferenceError B_REFERENCE_ERROR
        C String B_STRING; C Symbol B_SYMBOL; C SyntaxError B_SYNTAX_ERROR
        C TypeError B_TYPE_ERROR; C globalThis B_GLOBAL; C window B_GLOBAL; C document B_PAGE; C JSON B_JSON
        F encodeURIComponent encode; F encodeURI encode_uri; F escape escape
        F decodeURIComponent decode; F decodeURI decode_uri; F unescape unescape; C Date B_DATE
        C Promise B_PROMISE; L queueMicrotask soon; C Map B_MAP; C Set B_SET
        C WeakMap B_WEAK_MAP; C WeakSet B_WEAK_SET; F isFinite is_finite; F isNaN is_nan
        F parseFloat parse_float; F parseInt parse_int; F print print; C Node B_NODE
        C Element B_ELEMENT; C HTMLElement B_ELEMENT; C Document B_DOCUMENT; F Image image
        F getComputedStyle computed_style; C self B_GLOBAL; C top B_GLOBAL; C parent B_GLOBAL
        C frames B_GLOBAL; L addEventListener listen; L removeEventListener unlisten
        L dispatchEvent dispatch; C Event B_EVENT; C URL B_URL; C URLSearchParams B_PARAMS
        C NodeList B_ARRAY; C HTMLCollection B_ARRAY; C DOMTokenList B_ARRAY; W onhashchange 0
        F btoa btoa; F atob atob; C PerformanceObserver B_OBSERVER; T Text n_text; T Comment n_comment
        T DocumentFragment n_fragment; T SVGElement svg; T ShadowRoot ShadowRoot; T FormData FormData
        F DOMParser parser
        C customElements B_BROWSER; F setTimeout set_timeout; F setInterval set_interval
        F requestAnimationFrame frame; F clearTimeout clear_timeout; F clearInterval clear_timeout
        F cancelAnimationFrame clear_timeout; C IntersectionObserver B_OBSERVER
        C MutationObserver B_OBSERVER; C ResizeObserver B_OBSERVER; C localStorage B_STORAGE
        C sessionStorage B_STORAGE; L matchMedia media; A location location
        C navigator B_BROWSER; C screen B_BROWSER; C history B_BROWSER; C performance B_BROWSER
        C console B_BROWSER; I innerWidth 240; I innerHeight 135; I pageXOffset 0
        I pageYOffset 0; I scrollX 0; I scrollY 0; I devicePixelRatio 1; F scrollTo nothing
        F scrollBy nothing; F focus nothing; F open nothing; F close nothing; F alert nothing
        L fetch fetch; C XMLHttpRequest B_REQUEST; H AbortController aborters""",
    "event": "I length 1; N name Event; P prototype B_EVENT_PROTO",
    "event_proto": """
        C constructor B_EVENT; W bubbles 0; W cancelable 0; W defaultPrevented 0; W detail 0
        I timeStamp 0; L preventDefault prevent; L stopPropagation stop
        L stopImmediatePropagation stop_all; L initEvent init_event; L initCustomEvent init_event""",
    "observer": "I length 1; N name IntersectionObserver; P prototype B_OBSERVER_PROTO",
    "observer_proto": """
        C constructor B_OBSERVER; L observe observe; F unobserve nothing; F disconnect nothing""",
    "browser": """
        N userAgent SumiBrowser; N language en; I maxTouchPoints 0; I width 240; I height 135
        I availWidth 240; I availHeight 135; I length 1; F pushState push_state
        F replaceState push_state; F log print; F warn print; F error print; F info print
        F debug print; F now elapsed; F mark nothing; F measure nothing
        L getEntriesByType none; L getEntriesByName none; F time nothing; F timeEnd nothing
        N platform SumiBrowser; F define nothing; F get nothing; L whenDefined wait""",
    "storage": """
        L getItem get_item; L setItem set_item; L removeItem remove_item; L clear clear_items
        L key key_at; H length items""",
    "location": "F assign go; F replace go; F reload reload",
    "url": "I length 1; N name URL; P prototype B_URL_PROTO",
    "url_proto": """
        C constructor B_URL; A href href; G protocol protocol; A host host; A hostname hostname
        A port port; A pathname pathname; A search search_part; A hash hash; G origin origin
        F toString href_text; F toJSON href_text; H searchParams params_of""",
    "params": "I length 0; N name URLSearchParams; P prototype B_PARAMS_PROTO",
    "params_proto": """
        C constructor B_PARAMS; L get params_get; L getAll params_get_all; L set params_set
        L append params_append; L delete params_remove; L has params_has; L forEach params_each
        L entries params_pairs; L keys params_keys; L values params_values
        L toString params_text; L symbol_iterator params_pairs""",
    "request": "I length 0; N name XMLHttpRequest; P prototype B_REQUEST_PROTO; I DONE 4",
    "request_proto": """
        C constructor B_REQUEST; L open open; L send send_out; L abort abort; I DONE 4
        L addEventListener listen; L removeEventListener unlisten; W readyState 0; W status 0
        L getResponseHeader header_of; L getAllResponseHeaders headers_of; W timeout 0
        F setRequestHeader nothing; F overrideMimeType nothing; W withCredentials 0
        E statusText; E response; E responseText; E responseType; E responseURL""",
    "math": """
        D @E D_E; V LN10 D_LN10; V LN2 D_LN2; V PI D_PI; F abs abs; F ceil ceil; F floor floor
        F max max; F min min; F pow pow; F random random; F round round; F sign sign
        F sqrt sqrt; F trunc trunc; F exp exp; F log log; F log2 log2; F log10 log10; F sin sin
        F cos cos; F atan atan; F tan tan; F asin asin; F acos acos; F atan2 atan2; F hypot hypot; F imul imul""",
    "iterator_proto": "F symbol_iterator itself",
    "generator_proto": "F next resume; F throw gen_throw; F return gen_return",
    "json": "F parse json_parse; L stringify stringify",
    "cursor_proto": "F next next",
    "object": """
        L assign assign; L create create; L defineProperties define_all; F defineProperty define
        L entries entries; F freeze freeze; F getOwnPropertyDescriptor describe
        F getOwnPropertyNames names; F getPrototypeOf get_proto; F hasOwn has_own
        F isFrozen is_frozen; F keys keys; I length 1; N name Object; P prototype B_OBJECT_PROTO
        F setPrototypeOf set_proto; L values values; F getOwnPropertySymbols symbols
        F isExtensible is_extensible; F isSealed is_frozen; F seal first
        F preventExtensions first; L fromEntries from_entries; L is same
        L getOwnPropertyDescriptors describe_all""",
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
        L flat flat; L flatMap flat_map; L at at; F push push; L reduce reduce; L reduceRight reduce_right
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
        C constructor B_NUMBER; F toString number_text; F toFixed to_fixed; F toPrecision to_precision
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
        G parentNode parent; G parentElement parent_element; F getRootNode root; G children children
        G childNodes child_nodes; F contains contains; F normalize nothing; G isConnected is_connected
        F compareDocumentPosition compare_position
        G nodeType node_type; G nodeName node_name; G tagName node_name; G localName local_name
        F appendChild append_child; F insertBefore insert_before; F replaceChild replace_child
        F append append; F prepend prepend; F replaceChildren replace_children; F before before
        F after after; F replaceWith replace_with; F remove remove_node
        F removeChild remove_child; F cloneNode clone_node; A textContent text
        A innerText text; A data text; A nodeValue text; F querySelector query
        F getElementById by_id; F querySelectorAll query_all; F getElementsByTagName by_tag
        F getElementsByClassName by_class; F getElementsByName by_name; G ownerDocument owner
        L addEventListener listen; L removeEventListener unlisten; L dispatchEvent dispatch""",
    "element": "I length 0; N name Element; P prototype B_ELEMENT_PROTO",
    "element_proto": """
        C constructor B_ELEMENT; A innerHTML html; A outerHTML outer_html
        F getAttribute get_attribute; F hasAttribute has_attribute; F setAttribute set_attribute
        F removeAttribute remove_attribute; F getAttributeNames attribute_names
        H attributes attributes; F matches matches; F closest closest; A value value
        A style style; G dataset dataset; G classList classes; R id id; R className class
        A href href; G protocol protocol; A host host; A hostname hostname; A port port
        A pathname pathname; A search search_part; A hash hash; R src src; R name name; R type type; R title title; R defaultValue value; R rel rel; R alt alt
        R target target; R htmlFor for; R content content; R placeholder placeholder; R dir dir
        R lang lang; R action action; R method method; R media media; A text text; H form form
        H options options; H elements options; B selectedIndex chosen; L getClientRects none
        Y checked checked; Y selected selected; Y disabled disabled; Y hidden hidden
        Y async async; Y defer defer; L click click; L insertAdjacentHTML adjacent
        L insertAdjacentElement adjacent; L getBoundingClientRect box; F submit submit
        F focus nothing; F blur nothing; F scrollIntoView nothing; I offsetWidth 240
        I offsetHeight 135; I offsetTop 0; I offsetLeft 0; I clientWidth 240; I clientHeight 135
        I scrollWidth 240; I scrollHeight 135; W scrollTop 0; W scrollLeft 0""",
    "document": "I length 0; N name Document; P prototype B_DOCUMENT_PROTO",
    "document_proto": """
        C constructor B_DOCUMENT; G documentElement document_element; G head head; G body body
        G activeElement body; G scrollingElement document_element; G baseURI href_text
        G URL href_text; G domain hostname; F createElement create_element; F createElementNS create_in_space
        F createTextNode create_text; F createComment create_comment
        F createDocumentFragment create_fragment; G readyState ready_state
        G currentScript current_script; L createEvent create_event; B title title; L write write_all
        L writeln write_all; F open nothing; F close nothing; A location location
        C defaultView B_GLOBAL; E referrer; E cookie; G implementation owner
        F createHTMLDocument new_document; F parseFromString parse_document; L importNode import_node
        N visibilityState visible""",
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
        "T": ("FIXED_ATTRIBUTE", HIDDEN, "FIXED_CLASS + A_" + value),
        "Y": ("FIXED_ATTRIBUTE", "KEY_HIDDEN | KEY_PAIR", "NATIVE_ID + 1 + A_" + value),
    }[kind]
    return f"    {{{name}, {what}, {flags}, {text}}},"


def internals():
    """What begins with $ in the library gets a shorter name, which says where it is in its table:
    a capital letter, or $ and a small letter or then a capital one for those that come least often."""
    source = open(SCRIPTS + ".js").read()
    rows = {e.split()[1]: e.split() for e in re.split(r"[;\n]", INTERNAL) if e.strip()}
    used = re.findall(r"(?<!#)\$(\w+)", source)
    assert not set(used) - set(rows), set(used) - set(rows)
    names = sorted((name for name in rows if name in used), key=lambda name: -used.count(name))
    assert len(names) <= 78
    shorter = {"$" + name: chr(65 + i) if i < 26 else "$" + chr(97 + i - 26 if i < 52 else 65 + i - 52)
               for i, name in enumerate(names)}
    return shorter, [row(rows[name][0], "0", rows[name][2]) for name in names]


def write_tables(ids):
    body = "\n".join(internals()[1])
    out = [f"static const js_fixed_t internal_table[] = {{\n{body}\n}};"]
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


def short(code, shorter):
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
    free = [c for c in "abcdefghijklmnopqrstuvwxyz" if c not in others]
    to = {name: name for name in own if len(name) == 1}
    for name in own:
        if name not in to:
            to[name] = next(c for c in free if c not in to.values())
    out = ""
    for i, t in enumerate(tokens):
        before, behind = tokens[i - 1] if i else "", tokens[i + 1] if i + 1 < len(tokens) else ""
        key = before == "." or (behind == ":" and before in ("{", ","))
        t = "let" if t == "const" else to.get(t, t) if not key else t
        t = shorter.get(t, t)
        if out and re.match(r"[\w$]", t[0]) and re.match(r"[\w$]", out[-1]):
            out += " "
        out += t
    return out.replace(";}", "}")


def write_library():
    source = open(SCRIPTS + ".js").read()
    errors = re.findall(r"^E\((\w+)", open(ERRORS).read(), re.M)  # $throw(E_X) gets its number.
    out, shorter = [], internals()[0]
    for m in re.finditer(r"^//: (\w+) (\w+) (\d+)\nfunction (.*?)(?=^//|\Z)", source, re.M | re.S):
        text = short("function " + m[4].strip(), shorter)[len("function"):]
        text = re.sub(r"\bE_(\w+)", lambda e: str(errors.index(e[1])), text)
        text = text.replace("\\", "\\\\").replace('"', '\\"')
        lines = [text[i:i + 90] for i in range(0, len(text), 90)]
        while len(lines) > 1 and any(line.endswith("\\") for line in lines[:-1]):
            i = next(i for i, line in enumerate(lines[:-1]) if line.endswith("\\"))
            lines[i], lines[i + 1] = lines[i][:-1], "\\" + lines[i + 1]
        out.append(f"L({m[1]}, {'NAME_EMPTY' if m[2].startswith('A_d_') else m[2]}, {m[3]},\n" + "\n".join(f'  "{line}"' for line in lines) + ")")
    with open(SCRIPTS + ".h", "w") as f:
        f.write("/* L(what it is called in C, its name, `length`, its text from the bracket on). Made from\n"
                " * js_library.js by tests/js/tables.py. */\n/* clang-format off */\n" +
                "\n".join(out) + "\n/* clang-format on */\n")


write_library()
write_tables(write_names())
