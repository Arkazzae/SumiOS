/* The names that are there from the start: their ids are numbers in the code, and they take no
 * memory. In the order of their bytes, as js_heap.c looks for a name by halves. W is for what is no
 * word of C. Behind them come symbols, which no text leads to. tests/test_js_run.c checks the
 * order. */
/* clang-format off */
W(d_apply, "$apply") W(d_array, "$array") W(d_call, "$call") W(d_copy, "$copy")
W(d_define, "$define") W(d_defineAll, "$defineAll") W(d_defineProperty, "$defineProperty")
W(d_fields, "$fields") W(d_gather, "$gather") W(d_hasInstance, "$hasInstance")
W(d_instance, "$instance") W(d_join, "$join") W(d_keys, "$keys") W(d_make, "$make")
W(d_object, "$object") W(d_others, "$others") W(d_primitive, "$primitive") W(d_throw, "$throw")
W(d_toPrimitive, "$toPrimitive") A(Array) A(Boolean) A(EPSILON) A(Error) A(Function) A(Infinity)
A(Iterator) A(LN10) A(LN2) A(LOG10E) A(LOG2E) A(MAX_SAFE_INTEGER) A(MAX_VALUE) A(MIN_SAFE_INTEGER)
A(MIN_VALUE) A(Math) A(NEGATIVE_INFINITY) A(NaN) A(Number) A(Object) A(PI) A(POSITIVE_INFINITY)
A(RangeError) A(ReferenceError) A(SQRT1_2) A(SQRT2) A(String) A(Symbol) A(SyntaxError) A(TypeError)
A(__proto__) A(abs) A(add) A(apply) A(arguments) A(assign) A(at) A(bigint) A(bind) A(boolean)
A(call) A(callee) A(caller) A(cause) A(ceil) A(charAt) A(charCodeAt) A(clear) A(concat)
A(configurable) A(constructor) A(create) A(default) A(defineProperties) A(defineProperty) A(delete)
A(description) A(document) A(done) A(entries) A(enumerable) A(every) A(false) A(fill) A(filter)
A(find) A(findIndex) A(flat) A(floor) A(forEach) A(freeze) A(from) A(fromCharCode) A(function)
A(get) A(getOwnPropertyDescriptor) A(getOwnPropertyNames) A(getPrototypeOf) A(globalThis) A(has)
A(hasInstance) A(hasOwn) A(hasOwnProperty) A(includes) A(index) A(indexOf) A(isArray)
A(isExtensible) A(isFinite) A(isFrozen) A(isInteger) A(isNaN) A(isPrototypeOf) A(isSealed)
A(iterator) A(join) A(keys) A(lastIndexOf) A(length) A(log) A(map) A(max) A(message) A(min) A(name)
A(next) A(null) A(number) A(object) A(of) A(parseFloat) A(parseInt) A(pop) A(pow)
A(preventExtensions) A(print) A(propertyIsEnumerable) A(prototype) A(push) A(random) A(raw)
A(reduce) A(replace) A(return) A(reverse) A(round) A(seal) A(set) A(setPrototypeOf) A(shift) A(sign)
A(size) A(slice) A(some) A(sort) A(splice) A(split) A(sqrt) A(string) A(substring) A(symbol) A(test)
A(then) A(toFixed) A(toLocaleString) A(toPrimitive) A(toString) A(toStringTag) A(true) A(trunc)
A(undefined) A(unshift) A(value) A(valueOf) A(values) A(window) A(writable)
S(symbol_fields, "fields") S(symbol_iterator, "Symbol.iterator")
S(symbol_to_primitive, "Symbol.toPrimitive") S(symbol_has_instance, "Symbol.hasInstance")
S(symbol_tag, "Symbol.toStringTag")
/* clang-format on */
