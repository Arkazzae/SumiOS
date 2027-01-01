// The functions of the library that are themselves in JavaScript, as they call what a script gives
// them. tests/js/tables.py makes js_library.h from this file, with short names and without space.
//
// In front of each stands what it is called in C, its name in a script (an A_ or NAME_ of
// js_names.h) and its `length`.
//
// A page can change everything that it reaches, so these use only what begins with $, and the
// values that they are given. `v == null` is true for undefined as well.

// What an object is as a simple value. The machine puts it in the place of the object.
//: primitive A_d_primitive 2
function (v, hint) {
    const f = v[$toPrimitive];
    if (f != null) {
        const r = $call(f, v, hint);
        if (!$object(r)) return r
    } else for (let i = 0; i < 2; i++) {
        const f = (hint === 'string') === !i ? v.toString : v.valueOf;
        if (typeof f === 'function') {
            const r = $call(f, v);
            if (!$object(r)) return r
        }
    }
    $throw(E_PRIMITIVE)
}

// The fields of a class, for a new object.
//: fields A_d_fields 2
function (o, list) {
    for (let i = 0; i < list.length; i += 2) {
        const f = list[i + 1];
        $define(o, list[i], f && $call(f, o))
    }
}

// The constructor of a class that has none.
//: base NAME_EMPTY 0
function () {}
//: derived NAME_EMPTY 0
function (...a) {super(...a)}

// What an iterator has left.
//: gather A_d_gather 2
function (i, next) {
    const all = [];
    for (let r; !(r = $call(next, i)).done;) all[all.length] = r.value;
    return all
}

// What `next` returned, when reading that calls functions.
//: result NAME_EMPTY 1
function (r) {return {done: r.done, value: r.value}}

// join() of an array with objects in it
//: join NAME_EMPTY 2
function (a, between) {
    let all = '';
    if ($join(a)) try {
        for (let i = 0; i < a.length; i++) {
            const v = a[i];
            if (i) all += between;
            if (v != null) all += `${v}`
        }
    } finally {$join()}
    return all
}

// {...v}, when reading v calls functions.
//: copy A_d_copy 2
function (o, v) {
    const k = $keys(v);
    for (let i = 0; i < k.length; i++) $define(o, k[i], v[k[i]]);
    return o
}

// const {a, ...o} = v
//: others A_d_others 2
function (v, without) {
    const k = $keys(v), o = {};
    next: for (let i = 0; i < k.length; i++) {
        for (let j = 0; j < without.length; j++) if (without[j] === k[i]) continue next;
        $define(o, k[i], v[k[i]])
    }
    return o
}

// instanceof with a class that decides for itself
//: instance A_d_instance 2
function (v, f) {return !!f[$hasInstance](v)}

// An array with what something like an array has.
//: list A_d_array 1
function (v) {
    const all = [], n = v.length;
    for (let i = 0; i < n; i++) all[i] = v[i];
    return all
}

//: bind A_bind 1
function (o, ...a) {
    const f = this;
    if (typeof f !== 'function') $throw(E_NOT_FUNCTION, f);
    return function (...b) {
        if (new.target) return new f(...a, ...b);
        return $call($apply, f, o, a.length ? [...a, ...b] : b)
    }
}

//: create A_create 2
function (proto, all) {
    const o = $make(proto);
    return all === undefined ? o : $defineAll(o, all)
}
//: define_all A_defineProperties 2
function (o, all) {
    const k = $keys(all);
    for (let i = 0; i < k.length; i++) $defineProperty(o, k[i], all[k[i]]);
    return o
}
//: values A_values 1
function (o) {
    const k = $keys(o), all = [];
    for (let i = 0; i < k.length; i++) all[i] = o[k[i]];
    return all
}
//: entries A_entries 1
function (o) {
    const k = $keys(o), all = [];
    for (let i = 0; i < k.length; i++) all[i] = [k[i], o[k[i]]];
    return all
}
//: assign A_assign 2
function (o, ...from) {
    for (let i = 0; i < from.length; i++) {
        const v = from[i];
        if (v == null) continue;
        const k = $keys(v);
        for (let j = 0; j < k.length; j++) o[k[j]] = v[k[j]]
    }
    return o
}

//: for_each A_forEach 1
function (f, o) {
    for (let i = 0; i < this.length; i++) if (i in this) $call(f, o, this[i], i, this)
}
//: map A_map 1
function (f, o) {
    const all = [], n = this.length;
    for (let i = 0; i < n; i++) if (i in this) all[i] = $call(f, o, this[i], i, this);
    all.length = n;
    return all
}
//: filter A_filter 1
function (f, o) {
    const all = [];
    for (let i = 0; i < this.length; i++) if (i in this) {
        const v = this[i];
        if ($call(f, o, v, i, this)) all[all.length] = v
    }
    return all
}
//: reduce A_reduce 1
function (f, v) {
    let i = 0;
    if (arguments.length < 2) {
        while (i < this.length && !(i in this)) i++;
        if (i >= this.length) $throw(E_REDUCE);
        v = this[i++]
    }
    for (; i < this.length; i++) if (i in this) v = $call(f, undefined, v, this[i], i, this);
    return v
}

// What replace() and replaceAll() do.
//: swap A_d_replace 4
function (text, what, to, all) {
    const s = `${text}`, over = $global(what), call = typeof to === 'function';
    if (over == null) what = `${what}`;
    else all = over;
    if (!call) to = `${to}`;
    let out = '', at = 0, from = 0;
    for (let m; m = $exec(what, s, from);) {
        const i = m.index;
        from = i + m[0].length;
        out += $slice(s, at, i) + (call ? `${to(...m, i, s)}` : $fill(to, m));
        at = from;
        if (at === i) from++;
        if (!all) break
    }
    return out + $slice(s, at)
}
//: replace A_replace 2
function (what, to) {return $replace(this, what, to)}
//: replace_all A_replaceAll 2
function (what, to) {return $replace(this, what, to, true)}

// Every match, or only its text
//: find_all A_d_findAll 3
function (what, s, text) {
    const all = [];
    for (let m, at = 0; m = $exec(what, s, at);) {
        all[all.length] = text ? m[0] : m;
        at = m.index + (m[0].length || 1)
    }
    return all
}
//: match A_match 1
function (what) {
    const s = `${this}`;
    if ($global(what) == null) what = new $RegExp(what);
    if (!$global(what)) return $exec(what, s, 0);
    const all = $findAll(what, s, true);
    return all.length ? all : null
}
//: match_all A_matchAll 1
function (what) {
    if ($global(what) == null) what = new $RegExp(what, 'g');
    return $call($values, $findAll(what, `${this}`))
}
//: search A_search 1
function (what) {
    const m = $exec($global(what) == null ? new $RegExp(what) : what, `${this}`, 0);
    return m ? m.index : -1
}

// split() with a regular expression. The function in C calls it.
//: split A_split 2
function (by, most) {
    const s = `${this}`, all = [];
    let at = 0, from = 0;
    for (let m; m = $exec(by, s, from);) {
        const i = m.index, end = i + m[0].length;
        if (i >= s.length && at < i) break;
        if (end === at) {
            if (!s) return all;
            from = i + 1;
            continue
        }
        m[0] = $slice(s, at, i);
        for (let i = 0; i < m.length; i++) all[all.length] = m[i];
        at = from = end
    }
    all[all.length] = $slice(s, at);
    if (most < all.length) all.length = most;
    return all
}

//: regex_text A_toString 0
function () {return `/${this.source}/${this.flags}`}
