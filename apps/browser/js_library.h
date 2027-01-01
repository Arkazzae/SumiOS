/* The functions of the library that are themselves in JavaScript, as they call what a script gives
 * them: L(what it is called here, its name in a script, `length`, the function from its bracket
 * on).
 *
 * A page can change everything that it reaches, so these use only what begins with $, and the
 * values that they are given. */
/* clang-format off */

/* What an object is as a simple value. The machine puts it in the place of the object. */
L(primitive, A_d_primitive, 2, "(v, hint) {"
    "const f = v[$toPrimitive];"
    "if (f !== undefined && f !== null) {"
        "const r = $call(f, v, hint);"
        "if (!$object(r)) return r"
    "} else for (let i = 0; i < 2; i++) {"
        "const f = (hint === 'string') === !i ? v.toString : v.valueOf;"
        "if (typeof f === 'function') {"
            "const r = $call(f, v);"
            "if (!$object(r)) return r"
        "}"
    "}"
    "throw new $TypeError('Cannot convert object to primitive value')"
"}")
/* The fields of a class, for a new object. */
L(fields, A_d_fields, 2, "(o, list) {"
    "for (let i = 0; i < list.length; i += 2) {"
        "const f = list[i + 1];"
        "$define(o, list[i], f === undefined ? f : $call(f, o))"
    "}"
"}")
/* The constructor of a class that has none. */
L(base, NAME_EMPTY, 0, "() {}")
L(derived, NAME_EMPTY, 0, "(...a) {super(...a)}")
/* What an iterator has left. */
L(gather, A_d_gather, 2, "(i, next) {"
    "const all = [];"
    "for (let r; !(r = $call(next, i)).done;) all[all.length] = r.value;"
    "return all"
"}")
/* What `next` returned, when reading that calls functions. */
L(result, NAME_EMPTY, 1, "(r) {return {done: r.done, value: r.value}}")
/* join() of an array with objects in it */
L(join, NAME_EMPTY, 2, "(a, between) {"
    "let all = '';"
    "if ($join(a)) try {"
        "for (let i = 0; i < a.length; i++) {"
            "const v = a[i];"
            "if (i) all += between;"
            "if (v !== undefined && v !== null) all += `${v}`"
        "}"
    "} finally {$join()}"
    "return all"
"}")
/* {...v}, when reading v calls functions. */
L(copy, A_d_copy, 2, "(o, v) {"
    "const k = $keys(v);"
    "for (let i = 0; i < k.length; i++) $define(o, k[i], v[k[i]]);"
    "return o"
"}")
/* const {a, ...o} = v */
L(others, A_d_others, 2, "(v, without) {"
    "const k = $keys(v), o = {};"
    "next: for (let i = 0; i < k.length; i++) {"
        "for (let j = 0; j < without.length; j++) if (without[j] === k[i]) continue next;"
        "$define(o, k[i], v[k[i]])"
    "}"
    "return o"
"}")
/* instanceof with a class that decides for itself */
L(instance, A_d_instance, 2, "(v, f) {return !!f[$hasInstance](v)}")
/* An array with what something like an array has. */
L(list, A_d_array, 1, "(v) {"
    "const all = [], n = v.length;"
    "for (let i = 0; i < n; i++) all[i] = v[i];"
    "return all"
"}")

L(bind, A_bind, 1, "(o, ...a) {"
    "const f = this;"
    "if (typeof f !== 'function') throw new $TypeError('Bind must be called on a function');"
    "return function (...b) {"
        "if (new.target) return new f(...a, ...b);"
        "return $call($apply, f, o, a.length ? [...a, ...b] : b)"
    "}"
"}")

L(create, A_create, 2, "(proto, all) {"
    "const o = $make(proto);"
    "if (all !== undefined) {"
        "const k = $keys(all);"
        "for (let i = 0; i < k.length; i++) $defineProperty(o, k[i], all[k[i]])"
    "}"
    "return o"
"}")
L(define_all, A_defineProperties, 2, "(o, all) {"
    "const k = $keys(all);"
    "for (let i = 0; i < k.length; i++) $defineProperty(o, k[i], all[k[i]]);"
    "return o"
"}")
L(values, A_values, 1, "(o) {"
    "const k = $keys(o), all = [];"
    "for (let i = 0; i < k.length; i++) all[i] = o[k[i]];"
    "return all"
"}")
L(entries, A_entries, 1, "(o) {"
    "const k = $keys(o), all = [];"
    "for (let i = 0; i < k.length; i++) all[i] = [k[i], o[k[i]]];"
    "return all"
"}")
L(assign, A_assign, 2, "(o, ...from) {"
    "for (let i = 0; i < from.length; i++) {"
        "const v = from[i];"
        "if (v === undefined || v === null) continue;"
        "const k = $keys(v);"
        "for (let j = 0; j < k.length; j++) o[k[j]] = v[k[j]]"
    "}"
    "return o"
"}")

L(for_each, A_forEach, 1, "(f, o) {"
    "for (let i = 0; i < this.length; i++) if (i in this) $call(f, o, this[i], i, this)"
"}")
L(map, A_map, 1, "(f, o) {"
    "const all = [], n = this.length;"
    "for (let i = 0; i < n; i++) if (i in this) all[i] = $call(f, o, this[i], i, this);"
    "all.length = n;"
    "return all"
"}")
L(filter, A_filter, 1, "(f, o) {"
    "const all = [];"
    "for (let i = 0; i < this.length; i++) if (i in this) {"
        "const v = this[i];"
        "if ($call(f, o, v, i, this)) all[all.length] = v"
    "}"
    "return all"
"}")
L(reduce, A_reduce, 1, "(f, v) {"
    "let i = 0;"
    "if (arguments.length < 2) {"
        "while (i < this.length && !(i in this)) i++;"
        "if (i >= this.length) throw new $TypeError('Reduce of empty array with no initial value');"
        "v = this[i++]"
    "}"
    "for (; i < this.length; i++) if (i in this) v = $call(f, undefined, v, this[i], i, this);"
    "return v"
"}")
/* clang-format on */
