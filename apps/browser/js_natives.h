/* The functions in C: F(what it is called here, its name in a script, `length`, NATIVE_ flags). */
/* clang-format off */
F(call, A_call, 1, 0) F(apply, A_apply, 2, 0) F(invoke, A_d_call, 2, 0)
F(print, A_print, 0, 0)
F(parse_int, A_parseInt, 2, 0) F(parse_float, A_parseFloat, 1, 0)
F(is_nan, A_isNaN, 1, 0) F(is_finite, A_isFinite, 1, 0)

F(object, A_Object, 1, NATIVE_NEW)
F(keys, A_keys, 1, 0) F(names, A_getOwnPropertyNames, 1, 0) F(create, A_create, 2, 0)
F(get_proto, A_getPrototypeOf, 1, 0) F(set_proto, A_setPrototypeOf, 2, 0)
F(define, A_defineProperty, 3, 0) F(describe, A_getOwnPropertyDescriptor, 2, 0)
F(freeze, A_freeze, 1, 0) F(is_frozen, A_isFrozen, 1, 0) F(has_own, A_hasOwn, 2, 0)
F(has_own_property, A_hasOwnProperty, 1, 0) F(is_proto_of, A_isPrototypeOf, 1, 0)
F(is_enumerable, A_propertyIsEnumerable, 1, 0)
F(object_text, A_toString, 0, 0) F(itself, A_valueOf, 0, 0) F(proto, A___proto__, 0, 0)

F(function, A_Function, 1, NATIVE_NEW) F(function_text, A_toString, 0, 0)

F(array, A_Array, 1, NATIVE_NEW) F(is_array, A_isArray, 1, 0)
F(push, A_push, 1, THIS_ARRAY | THIS_CHANGES) F(pop, A_pop, 0, THIS_ARRAY | THIS_CHANGES) F(shift, A_shift, 0, THIS_ARRAY | THIS_CHANGES) F(unshift, A_unshift, 1, THIS_ARRAY | THIS_CHANGES)
F(slice, A_slice, 2, THIS_ARRAY) F(splice, A_splice, 2, THIS_ARRAY | THIS_CHANGES) F(concat, A_concat, 1, THIS_ARRAY) F(join, A_join, 1, THIS_ARRAY | THIS_TEXT)
F(reverse, A_reverse, 0, THIS_ARRAY | THIS_CHANGES) F(index_of, A_indexOf, 1, THIS_ARRAY) F(includes, A_includes, 1, THIS_ARRAY)
F(array_text, A_toString, 0, THIS_ARRAY | THIS_TEXT)
F(array_keys, A_keys, 0, THIS_ARRAY) F(array_values, A_values, 0, THIS_ARRAY) F(array_entries, A_entries, 0, THIS_ARRAY)
F(next, A_next, 0, 0)

F(string, A_String, 1, NATIVE_NEW) F(from_char_code, A_fromCharCode, 1, 0)
F(char_at, A_charAt, 1, THIS_TEXT) F(char_code_at, A_charCodeAt, 1, THIS_TEXT)
F(string_index_of, A_indexOf, 1, THIS_TEXT) F(string_slice, A_slice, 2, THIS_TEXT)
F(substring, A_substring, 2, THIS_TEXT) F(split, A_split, 2, THIS_TEXT)
F(string_text, A_toString, 0, 0) F(string_values, A_symbol_iterator, 0, THIS_TEXT)

F(number, A_Number, 1, NATIVE_NEW) F(number_text, A_toString, 1, 0) F(number_value, A_valueOf, 0, 0)
F(is_integer, A_isInteger, 1, 0) F(number_is_nan, A_isNaN, 1, 0)
F(number_is_finite, A_isFinite, 1, 0)
F(boolean, A_Boolean, 1, NATIVE_NEW) F(boolean_text, A_toString, 0, 0)
F(boolean_value, A_valueOf, 0, 0)

F(symbol, A_Symbol, 0, 0) F(symbol_text, A_toString, 0, 0) F(description, A_description, 0, 0)

F(error, A_Error, 1, NATIVE_NEW) F(error_text, A_toString, 0, 0)

F(abs, A_abs, 1, 0) F(ceil, A_ceil, 1, 0) F(floor, A_floor, 1, 0) F(round, A_round, 1, 0)
F(trunc, A_trunc, 1, 0) F(sign, A_sign, 1, 0) F(sqrt, A_sqrt, 1, 0) F(pow, A_pow, 2, 0)
F(max, A_max, 2, 0) F(min, A_min, 2, 0) F(random, A_random, 0, 0)

F(is_object, A_d_object, 1, 0) F(all_keys, A_d_keys, 2, 0) F(set_own, A_d_define, 3, 0)
F(joining, A_d_join, 1, 0) F(throw, A_d_throw, 2, 0)
/* clang-format on */
