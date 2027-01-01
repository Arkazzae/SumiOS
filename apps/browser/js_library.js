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
        if ($callable(f)) {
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
    if (!$callable(f)) $throw(E_NOT_FUNCTION, f);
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

// push() on what is only like an array
//: push_on A_push 1
function (...a) {
    let n = this.length >>> 0;
    for (let i = 0; i < a.length; i++) this[n++] = a[i];
    return this.length = n
}
//: same A_is 2
function (a, b) {return a === b ? a !== 0 || 1 / a === 1 / b : a !== a && b !== b}
//: describe_all A_getOwnPropertyDescriptors 1
function (o) {
    const k = $names(o), all = {};
    for (let i = 0; i < k.length; i++) $define(all, k[i], $describe(o, k[i]));
    return all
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

//: reduce_right A_reduceRight 1
function (f, ...v) {
    const n = this.length - 1;
    return this.slice().reverse().reduce((v, x, i) => f(v, x, n - i, this), ...v)
}

// What replace() and replaceAll() do.
//: swap A_d_replace 4
function (text, what, to, all) {
    const s = `${text}`, over = $global(what), call = $callable(to);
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
    if (most >= 0 && most < all.length) all.length = most;
    return all
}

//: regex_text A_toString 0
function () {return `/${this.source}/${this.flags}`}

// Where in an array a function says yes, or no for the first time
//: seek A_d_seek 4
function (a, f, o, no) {
    for (let i = 0; i < a.length; i++) if (!$call(f, o, a[i], i, a) === !!no) return i;
    return -1
}
//: find A_find 1
function (f, o) {return this[$seek(this, f, o)]}
//: find_index A_findIndex 1
function (f, o) {return $seek(this, f, o)}
//: some A_some 1
function (f, o) {return $seek(this, f, o) >= 0}
//: every A_every 1
function (f, o) {return $seek(this, f, o, true) < 0}
//: last_index_of A_lastIndexOf 1
function (v) {
    let i = this.length;
    while (i-- && this[i] !== v);
    return i
}
//: fill A_fill 1
function (v, from = 0, to = this.length) {
    for (; from < to; from++) this[from] = v;
    return this
}
//: flat A_flat 0
function (deep = 1) {
    let all = [];
    for (let i = 0; i < this.length; i++) if (i in this) {
        const v = this[i];
        all = all.concat(deep > 0 && $isArray(v) ? v.flat(deep - 1) : [v])
    }
    return all
}
//: flat_map A_flatMap 1
function (f, o) {return this.map(f, o).flat()}
//: at A_at 1
function (i) {
    i = i | 0;
    return this[i < 0 ? i + this.length : i]
}
//: from A_from 1
function (v, f, o) {
    const all = v[$iterator] != null ? [...v] : $list(v);
    return f ? all.map(f, o) : all
}
//: of A_of 0
function (...a) {return a}
// A merge sort from pairs up, as it leaves alone what is the same and needs few comparisons.
//: sort A_sort 1
function (f) {
    const n = this.length;
    let a = [], b = [], most = 0;
    for (let i = 0; i < n; i++) if (this[i] !== undefined) a[most++] = this[i];
    for (let size = 1; size < most; size *= 2) {
        for (let at = 0; at < most; at += 2 * size) {
            let i = at, j = at + size, k = at;
            const middle = j, end = $min(j + size, most);
            while (k < end) {
                const x = a[i], y = a[j];
                b[k++] = j >= end || (i < middle && !(f ? f(x, y) > 0 : `${x}` > `${y}`)) ? (i++, x) : (j++, y)
            }
        }
        [a, b] = [b, a]
    }
    for (let i = 0; i < n; i++) this[i] = a[i];
    return this
}
//: from_entries A_fromEntries 1
function (all) {
    const o = {};
    for (const e of all) $define(o, e[0], e[1]);
    return o
}
//: pad_start A_padStart 2
function (n, by = ' ') {return $pad(`${this}`, n, `${by}`) + this}
//: pad_end A_padEnd 2
function (n, by = ' ') {return this + $pad(`${this}`, n, `${by}`)}
//: pad A_d_pad 3
function (s, n, by) {
    let all = '';
    n -= s.length;
    while (by && all.length < n) all += by;
    return $slice(all, 0, n > 0 ? n : 0)
}
//: compare A_localeCompare 1
function (to) {return this < `${to}` ? -1 : +(this > `${to}`)}

// A replacer can be a function or a list of keys.
//: stringify A_stringify 3
function (v, f, gap) {
    const around = [], call = $callable(f);
    gap = typeof gap === 'number' ? $slice('          ', 0, gap) : gap ? $slice(gap, 0, 10) : '';
    const one = (o, k, before) => {
        let v = o[k];
        if (v != null && $callable(v.toJSON)) v = v.toJSON(k);
        if (call) v = $call(f, o, k, v);
        if (typeof v === 'string') return $quote(v);
        if (typeof v === 'number') return v - v === 0 ? `${v}` : 'null';
        if (v === null || typeof v === 'boolean') return `${v}`;
        if (typeof v !== 'object') return;
        if (around.includes(v)) $throw(E_CYCLIC);
        around.push(v);
        const list = $isArray(v), keys = list ? v : $isArray(f) ? f : $ownKeys(v), inside = before + gap, all = [];
        for (let i = 0; i < keys.length; i++) {
            const k = list ? i : keys[i], text = one(v, `${k}`, inside);
            if (list) all.push(text || 'null');
            else if (text) all.push($quote(`${k}`) + (gap ? ': ' : ':') + text)
        }
        around.pop();
        const text = gap && all.length ? inside + all.join(`,${inside}`) + before : all.join();
        return list ? `[${text}]` : `{${text}}`
    };
    return one({'': v}, '', '\n')
}

// Map, Set, WeakMap and WeakSet hold two arrays, which are one for a set. What is deleted leaves a
// hole. The weak ones hold on to their keys as well.
//: collection A_Map 0
function (all) {
    $call($clear, this);
    if (all != null) for (const e of all) this.add ? this.add(e) : this.set(e[0], e[1])
}
// Iterators still have the old array, and find the one that came in its place in `next`.
//: clear A_clear 0
function () {
    const old = this.#$k, k = [];
    if (old) old.length = 0, old.next = k;
    this.#$k = k;
    this.#$v = this.add ? k : [];
    this.#$n = 0
}
//: get A_get 1
function (k) {return this.#$v[$find(k, 0, this.#$k)]}
//: has A_has 1
function (k) {return $find(k, 0, this.#$k) >= 0}
//: put A_set 2
function (key, v) {
    const k = this.#$k;
    let i = $find(key, 0, k);
    if (i < 0) i = k.length, k[i] = key === 0 ? 0 : key, this.#$n++;
    this.#$v[i] = v;
    return this
}
//: add A_add 1
function (v) {return $call($put, this, v, v === 0 ? 0 : v)}
//: remove A_delete 1
function (key) {
    const k = this.#$k, v = this.#$v, i = $find(key, 0, k);
    if (i < 0) return false;
    delete k[i];
    delete v[i];
    if (k.length > 2 * --this.#$n + 32) {
        this.#$k = k.next = k.flat(0);
        this.#$v = k === v ? k.next : v.flat(0)
    }
    return true
}
//: size A_size 0
function () {return this.#$n}
//: walk A_d_walk 2
function (of, what) {
    let k = of.#$k, i = 0;
    return {
        __proto__: $Iterator,
        next: () => {
            for (; k.next; k = k.next) {
                let at = 0;
                while (i) if (--i in k) at++;
                i = at
            }
            while (i < k.length && !(i in k)) i++;
            if (i >= k.length) return {value: void 0, done: !!(k = [])};
            const key = k[i], v = of.#$v[i++];
            return {value: what ? what > 1 ? [key, v] : v : key, done: false}
        }
    }
}
//: keys_of A_keys 0
function () {return $walk(this, 0)}
//: values_of A_values 0
function () {return $walk(this, 1)}
//: pairs A_entries 0
function () {return $walk(this, 2)}
//: each A_forEach 1
function (f, o) {for (const e of $walk(this, 2)) $call(f, o, e[1], e[0], this)}

// A promise waits with what is to run then, and has a state: 1 for a value, 2 for an error.
//: promise A_Promise 1
function (f) {
    if (!$callable(f)) $throw(E_NOT_FUNCTION, f);
    $begin(this, f)
}
// Calls f with the two functions that end p. Only the first call of them counts.
//: begin A_d_begin 3
function (p, f, o) {
    let open = true;
    const end = state => v => {
        if (open) open = false, $settle(p, state, v)
    };
    try {
        $call(f, o, end(1), end(2))
    } catch (e) {
        end(2)(e)
    }
}
//: settle A_d_settle 3
function (p, state, v) {
    if (state < 2 && $object(v))
        try {
            const f = v === p ? $throw(E_CYCLIC) : v.then;
            if ($callable(f)) {
                $later(() => $begin(p, f, v));
                return p
            }
        } catch (e) {
            state = 2;
            v = e
        }
    const all = p.#$w || [];
    p.#$s = state;
    p.#$v = v;
    for (let i = 0; i < all.length; i++) $later(all[i]);
    p.#$w = 0;
    return p
}
//: wait A_d_wait 0
function () {return {__proto__: $Promise.prototype}}
//: behind A_d_behind 2
function (p, f) {
    if (p.#$s) return $later(f);
    const all = p.#$w = p.#$w || [];
    all[all.length] = f
}
// What a function does that waits for v. g is its own promise.
//: await A_d_await 3
function (g, how, v) {
    v = $resolve(v);
    $behind(v, () => $goOn(v.#$v, g, v.#$s));
    return g
}
//: then A_then 2
function (ok, no) {
    if (!(this instanceof $Promise)) $throw(E_NOT_THIS, this);
    const p = $wait();
    $behind(this, () => {
        let state = this.#$s, v = this.#$v;
        const f = state < 2 ? ok : no;
        if ($callable(f))
            try {
                v = f(v);
                state = 1
            } catch (e) {
                v = e;
                state = 2
            }
        $settle(p, state, v)
    });
    return p
}
//: catch A_catch 1
function (f) {return this.then(void 0, f)}
//: finally A_finally 1
function (f) {
    return this.then(v => $resolve(f()).then(() => v), e => $resolve(f()).then(() => {throw e}))
}
//: resolved A_resolve 1
function (v) {
    if (v instanceof $Promise) return v;
    const p = $wait();
    $settle(p, 1, v);
    return p
}
//: rejected A_reject 1
function (v) {
    const p = $wait();
    $settle(p, 2, v);
    return p
}
//: all A_all 1
function (all) {
    return new $Promise((ok, no) => {
        const out = [];
        let left = 1;
        const end = () => {if (!--left) ok(out)};
        for (const p of all) {
            const i = out.length;
            out[i] = void left++;
            $resolve(p).then(v => {
                out[i] = v;
                end()
            }, no)
        }
        end()
    })
}
//: race A_race 1
function (all) {
    return new $Promise((ok, no) => {
        for (const p of all) $resolve(p).then(ok, no)
    })
}
//: soon A_queueMicrotask 1
function (f) {$later(() => f())}

//: date_primitive A_toPrimitive 1
function (hint) {return hint === 'number' ? this.getTime() : this.toString()}

//: repeat A_repeat 1
function (n) {
    let s = `${this}`, all = '';
    n = +n || 0;
    if (n < 0 || n * s.length > 1e5) $throw(E_RANGE);
    for (;;) {
        if (n & 1) all += s;
        if (!(n >>= 1)) return all;
        s += s
    }
}

// Events. What listens to something is in a list of it: type, function, whether on the way down,
// whether once.
//: listen_to A_d_listen 5
function (t, type, f, o, add) {
    const down = !!o && (o === true || !!o.capture);
    t = t || $window;
    const all = (t.#$e || []).filter((v, i, a) => (i -= i % 4, a[i] !== type || a[i + 1] !== f || a[i + 2] !== down));
    if (add && f) all.push(type, f, down, !!o && o.once);
    t.#$e = all
}
//: listen A_addEventListener 2
function (type, f, o) {$listen(this, type, f, o, true)}
//: unlisten A_removeEventListener 2
function (type, f, o) {$listen(this, type, f, o)}

// Tells `t` and all above it. What fails in one of them is an error of its own.
//: fire A_d_fire 2
function (t, e) {
    const path = [], on = `on${e.type}`;
    for (let n = t; n; n = n.parentNode || (n === $document && $window)) path[path.length] = n;
    e.target = t;
    e.#$s = 0;
    for (let i = -path.length; i < (e.bubbles ? path.length : 1) && !e.#$s; i++) {
        const n = path[i < 0 ? ~i : i], all = [...n.#$e || []], has = t === $window ? $document.body : n;
        let own = n[on];
        if (i >= 0) {
            if (!$callable(own)) own = has && has.getAttribute && (own = has.getAttribute(on)) ? $Function('event', own) : 0;
            if (own) all.push(e.type, own, false)
        }
        e.currentTarget = n;
        for (let j = 0; j < all.length && e.#$s < 2; j += 4) if (all[j] === e.type && all[j + 2] === i < 0) {
            const f = all[j + 1];
            if (all[j + 3]) $listen(n, e.type, f, all[j + 2]);
            try {
                if (($callable(f) ? $call(f, n, e) : f.handleEvent(e)) === false && f === own) e.preventDefault()
            } catch (x) {
                $later(() => {throw x})
            }
        }
    }
    return !e.defaultPrevented
}
//: dispatch A_dispatchEvent 1
function (e) {return $fire(this || $window, e)}
// What the page itself and the browser tell
//: send A_d_send 2
function (t, type) {
    const up = type !== 'load' && type !== 'error';
    return $fire(t, new $Event(type, {bubbles: up, cancelable: up}))
}
//: click A_click 0
function () {$send(this, 'click')}
//: event A_Event 1
function (type, o) {
    this.type = type;
    if (o) $copy(this, o)
}
//: init_event A_initEvent 1
function (type, up, stops, detail) {
    this.type = type;
    this.bubbles = up;
    this.cancelable = stops;
    this.detail = detail
}
//: create_event A_createEvent 1
function () {return new $Event('')}
//: prevent A_preventDefault 0
function () {if (this.cancelable) this.defaultPrevented = true}
//: stop A_stopPropagation 0
function () {this.#$s = 1}
//: stop_all A_stopImmediatePropagation 0
function () {this.#$s = 2}

// What an element that comes into view does can be done at once. The observers of changes, which
// give options, hear nothing.
//: observer A_IntersectionObserver 1
function (f) {this.#$f = f}
//: observe A_observe 1
function (t, o) {if (!o && t.nodeType) $later(() => this.#$f([{target: t, isIntersecting: true, intersectionRatio: 1}], this))}

// localStorage and sessionStorage are one object, for as long as the page is there.
//: get_item A_getItem 1
function (k) {return $own(this, k) ? this[k] : null}
//: set_item A_setItem 2
function (k, v) {this[k] = `${v}`}
//: remove_item A_removeItem 1
function (k) {delete this[k]}
//: clear_items A_clear 0
function () {for (const k of $ownKeys(this)) delete this[k]}
//: key_at A_key 1
function (i) {return $ownKeys(this)[i]}
//: items A_length 0
function () {return $ownKeys(this).length}

// What a page gets from the network. $ask() has the host's answer: null when it cannot be had, and
// undefined when it comes before the next run, so that nothing is heard of it in this one.
//: fetch A_fetch 1
function (a, o) {
    return (async () => {
        const url = $ask(a.url || a), p = $wait();
        o = o || {};
        const how = o.method || a.method, signal = o.signal || a.signal;
        if ((how && how !== 'GET' && how !== 'get') || (o.body ?? a.body) != null) $throw(E_FETCH);
        $soon(() => $settle(p, 1));
        await p;
        if (signal && signal.aborted) throw signal.reason;
        const all = $ask(url, [0, 0, 0]);
        if (!all) all === null ? $throw(E_FETCH) : await $wait();
        return $response(url, all)
    })()
}
//: response A_d_response 2
function (url, all) {
    const text = all[0], code = all[1], get = k => $header(all[2], k);
    return {
        url: url, status: code, ok: code > 199 && code < 300, statusText: '', redirected: false, type: 'basic', bodyUsed: false,
        headers: {get: get, has: k => !!get(k)},
        text: async () => text,
        json: async () => $json(text),
        clone: () => $response(url, all)
    }
}
// Only the type of the content is known.
//: header A_d_header 2
function (type, k) {return $call($lower, k) === 'content-type' && type || null}
//: named A_d_named 1
function (name) {
    const e = new $Error(name);
    e.name = name;
    return e
}
// Each time it is another class, which does as well and takes no table.
//: aborters A_AbortController 0
function () {
    return class {
        signal = {__proto__: $Node.prototype, parentNode: null, aborted: false};
        abort(why) {
            const s = this.signal;
            if (s.aborted) return;
            s.aborted = true;
            s.reason = why || $named('AbortError');
            $send(s, 'abort')
        }
    }
}
// A request has in #$q what open() was told. Another one there, or none: the one before is over.
//: open A_open 2
function (how, url, soon) {
    this.#$q = {url: $ask(url), get: how === 'GET' || how === 'get', waits: soon !== void 0 && !soon, sent: false};
    this.status = 0;
    this.response = this.responseText = this.responseURL = '';
    this.readyState = 1;
    $send(this, 'readystatechange')
}
//: send_out A_send 1
function () {
    const q = this.#$q;
    if (!q || q.sent || q.waits) throw $named(q && q.waits ? 'NetworkError' : 'InvalidStateError');
    q.sent = true;
    $soon(() => {
        if (this.#$q !== q) return;
        const all = q.get ? $ask(q.url, [0, 0, 0]) : null, type = this.responseType;
        if (all === void 0) return;
        if (all) {
            let v = all[0];
            this.status = all[1];
            this.#$t = all[2];
            this.responseURL = q.url;
            if (!type || type === 'text') this.responseText = v;
            else try {
                v = type === 'json' ? $json(v) : null
            } catch (e) {
                v = null
            }
            this.response = v
        }
        this.readyState = 4;
        for (const e of ['readystatechange', all ? 'load' : 'error', 'loadend']) if (this.#$q === q) $send(this, e)
    })
}
//: abort A_abort 0
function () {
    const runs = this.#$q && this.#$q.sent && this.readyState < 4;
    this.#$q = this.readyState = this.status = 0;
    if (runs) for (const e of ['abort', 'loadend']) $send(this, e)
}
//: header_of A_getResponseHeader 1
function (k) {return $header(this.#$t, k)}
//: headers_of A_getAllResponseHeaders 0
function () {return this.#$t ? 'content-type: ' + this.#$t + '\r\n' : ''}

// URLSearchParams has a list of pairs, and the URL that it belongs to, if there is one.
//: params A_URLSearchParams 0
function (v) {
    let all = [];
    if ($object(v)) all = [...v[$iterator] ? v : $entries(v)].map(e => [`${e[0]}`, `${e[1]}`]);
    else if (v != null) for (const e of `${v}`.split('&')) {
        const text = all.length || e[0] !== '?' ? e : $slice(e, 1), [k, ...v] = text.split('=').map(s => $decode(s.replaceAll('+', ' ')));
        if (text) all.push([k, v.join('=')])
    }
    this.#$p = all
}
//: params_of A_searchParams 0
function () {
    const p = new $URLSearchParams(this.search);
    p.#$u = this;
    return p
}
//: params_set A_set 2
function (k, v) {
    const all = this.#$p, e = all.find(e => e[0] === k);
    if (e) this.#$p = all.filter(x => x === e || x[0] !== k), e[1] = `${v}`;
    else all.push([`${k}`, `${v}`]);
    $changed(this)
}
//: params_append A_append 2
function (k, v) {
    this.#$p.push([`${k}`, `${v}`]);
    $changed(this)
}
//: params_remove A_delete 1
function (k) {
    this.#$p = this.#$p.filter(e => e[0] !== k);
    $changed(this)
}
//: params_changed A_d_changed 1
function (p) {if (p.#$u) p.#$u.search = p}
//: params_get A_get 1
function (k) {
    const e = this.#$p.find(e => e[0] === k);
    return e ? e[1] : null
}
//: params_get_all A_getAll 1
function (k) {return this.#$p.filter(e => e[0] === k).map(e => e[1])}
//: params_has A_has 1
function (k) {return this.#$p.some(e => e[0] === k)}
//: params_each A_forEach 1
function (f, o) {this.#$p.forEach(e => $call(f, o, e[1], e[0], this))}
//: params_pairs A_entries 0
function () {return this.#$p.values()}
//: params_keys A_keys 0
function () {return this.#$p.map(e => e[0]).values()}
//: params_values A_values 0
function () {return this.#$p.map(e => e[1]).values()}
//: params_text A_toString 0
function () {return this.#$p.map(e => e.map(s => $encode(s).replaceAll('%20', '+')).join('=')).join('&')}

//: attributes A_attributes 0
function () {
    const all = this.getAttributeNames().map(k => ({name: k, nodeName: k, value: this.getAttribute(k), specified: true}));
    for (const v of [...all]) all[v.name] = all[v.name] || v;
    all.getNamedItem = k => all.find(v => v.name === k) || null;
    return all
}
//: form A_form 0
function () {return this.closest('form')}
// The options of a list, and what a form sends
//: options A_options 0
function () {return this.querySelectorAll(this.localName === 'form' ? 'input,select,textarea,button' : 'option')}
//: chosen A_selectedIndex 0
function (to) {
    const all = this.options, i = all.findIndex(o => o.selected);
    if (!arguments.length) return i < 0 && all.length ? 0 : i;
    for (let i = 0; i < all.length; i++) all[i].selected = i === to
}
//: import_node A_importNode 2
function (n, deep) {return n.cloneNode(deep)}
//: adjacent A_insertAdjacentHTML 2
function (where, v) {
    if (typeof v !== 'object') v = $parse(v);
    where = where.toLowerCase();
    where === 'beforebegin' ? this.before(v) : where === 'afterbegin' ? this.prepend(v) : where === 'beforeend' ? this.append(v) : this.after(v)
}
//: box A_getBoundingClientRect 0
function () {return {top: 0, left: 0, right: 0, bottom: 0, width: 0, height: 0, x: 0, y: 0}}
//: media A_matchMedia 1
function (q) {return {__proto__: $Node.prototype, matches: false, media: q, addListener() {}}}
//: title A_title 0
function (v) {
    const t = this.querySelector('title');
    if (!arguments.length) return t ? t.textContent : '';
    if (t) t.textContent = v
}
//: write_all A_write 1
function (...a) {$write(a.join(''))}
//: none A_getEntriesByType 1
function () {return []}
