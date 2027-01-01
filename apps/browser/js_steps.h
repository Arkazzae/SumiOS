/* The steps of the machine: OP(name, bytes, whether the two bytes behind it are a name, how many
 * words the stack grows when it does not jump. What depends on a number in the step is not in it).
 *
 * The comments show the stack before and behind a step, its top on the right. A jump has 2 bytes
 * for how far it goes from its own start, `s` is a variable in the call, and a scope is so many
 * scopes up. */

/* --- Values --- */
OP(NONE, 1, 0, 1) /* -> V_NONE */
OP(UNDEFINED, 1, 0, 1)
OP(NULL, 1, 0, 1)
OP(FALSE, 1, 0, 1)
OP(TRUE, 1, 0, 1)
OP(THIS, 1, 0, 1)
OP(SELF, 1, 0, 1)    /* the function that runs */
OP(TARGET, 1, 0, 1)  /* new.target */
OP(GLOBAL, 1, 0, 1)
OP(BYTE, 2, 0, 1)    /* a whole number */
OP(SHORT, 3, 0, 1)
OP(NAME, 3, 1, 1)    /* a string */
OP(CONSTANT, 3, 0, 1)
OP(REGEX, 3, 0, 1)   /* a new object for the one among the constants */
OP(FUNCTION, 3, 0, 1) /* a new closure of the function among the constants */
OP(ARGUMENTS, 2, 0, 1) /* kept in s */
OP(REST, 2, 0, 1)    /* an array of the arguments from that one on */

/* --- The stack --- */
OP(POP, 1, 0, -1)
OP(DROP, 2, 0, 0)    /* so many */
OP(DUP, 1, 0, 1)
OP(DUP2, 1, 0, 2)    /* a b -> a b a b */
OP(PICK, 2, 0, 1)    /* the one so many below the top */
OP(NIP, 1, 0, -1)     /* a b -> b */
OP(SWAP, 1, 0, 0)
OP(ROLL, 1, 0, 0)    /* a b c -> b c a */
OP(TUCK, 1, 0, 1)    /* a b -> b a b */
OP(TUCK2, 1, 0, 1)   /* a b c -> c a b c */
OP(LEAVE, 2, 0, 0)   /* takes so many away below the top */

/* --- Variables. SET leaves the value, PUT takes it. --- */
OP(GET_LOCAL, 2, 0, 1)
OP(SET_LOCAL, 2, 0, 0)
OP(PUT_LOCAL, 2, 0, -1)
OP(LATE_LOCAL, 2, 0, 0)   /* an error when it has no value yet */
OP(CLEAR, 3, 0, 0)        /* so many from s on have no value yet */
OP(ADD_LOCAL, 3, 0, 0)    /* adds a small number */
OP(GET_SCOPE0, 2, 0, 1)
OP(PUT_SCOPE0, 2, 0, -1)
OP(GET_SCOPE1, 2, 0, 1)
OP(GET_SCOPE, 4, 0, 1)    /* scopes up, 2 bytes for the variable */
OP(SET_SCOPE, 4, 0, 0)
OP(PUT_SCOPE, 4, 0, -1)
OP(LATE_SCOPE, 4, 0, 0)
OP(ENTER, 3, 0, 0)        /* a new scope with the names among the constants */
OP(EXIT, 1, 0, 0)
OP(AGAIN, 1, 0, 0)        /* the scope of a loop, copied for the next turn */
OP(GET_GLOBAL, 5, 1, 1)   /* name, 2 bytes for where it was the last time */
OP(ASK_GLOBAL, 5, 1, 1)   /* undefined when there is none */
OP(SET_GLOBAL, 5, 1, 0)
OP(SET_STRICT, 5, 1, 0)   /* an error when there is none */
OP(MAKE_GLOBAL, 3, 1, 0)  /* var */
OP(MAKE_LEXICAL, 4, 1, 0) /* let, or const when the byte is 1 */
OP(FIRST_GLOBAL, 3, 1, -1) /* v -> : the first value of a let, const or class */
OP(CONSTANT_SET, 3, 1, 0) /* an error */

/* --- Properties --- */
OP(GET, 4, 1, 0)          /* o -> v. The byte is where it was the last time. */
OP(GET_METHOD, 4, 1, 1)   /* o -> o v */
OP(SET, 4, 1, -1)          /* o v -> v */
OP(PUT, 4, 1, -2)          /* o v -> */
OP(DELETE, 3, 1, 0)
OP(GET_SUPER, 3, 1, 1)    /* -> v, what the class above has under the name */
OP(GET_AT, 1, 0, -1)       /* o k -> v */
OP(GET_METHOD_AT, 1, 0, 0) /* o k -> o v */
OP(SET_AT, 1, 0, -2)       /* o k v -> v */
OP(PUT_AT, 1, 0, -3)
OP(DELETE_AT, 1, 0, -1)
OP(OBJECT, 2, 0, 1)       /* with room for so many properties */
OP(DEFINE, 3, 1, -1)       /* o v -> o */
OP(DEFINE_AT, 1, 0, -2)    /* o k v -> o */
OP(DEFINE_METHOD, 2, 0, -2) /* o k f -> o. JS_GET, JS_SET or 0, and 128 in a class */
OP(DEFINE_PROTO, 1, 0, -1) /* o v -> o, for __proto__: v */
OP(COPY, 1, 0, -1)         /* o v -> o with what v has */
OP(KEY, 1, 0, 0)          /* k -> k as it is used as a key */
OP(ARRAY, 3, 0, 1)        /* with room for so many values */
OP(APPEND, 1, 0, -1)       /* a v -> a */
OP(HOLE, 1, 0, 0)
OP(OTHERS, 2, 0, 0)       /* o k* -> o with what o has but not those keys */
OP(THING, 1, 0, 0)        /* an error for null and undefined */

/* --- Sums, in the order of js_op_t --- */
OP(BIT_OR, 1, 0, -1)
OP(XOR, 1, 0, -1)
OP(BIT_AND, 1, 0, -1)
OP(SAME, 1, 0, -1)
OP(DIFFERENT, 1, 0, -1)
OP(EQUAL, 1, 0, -1)
OP(UNEQUAL, 1, 0, -1)
OP(LESS, 1, 0, -1)
OP(MORE, 1, 0, -1)
OP(LESS_EQUAL, 1, 0, -1)
OP(MORE_EQUAL, 1, 0, -1)
OP(IN, 1, 0, -1)
OP(INSTANCEOF, 1, 0, -1)
OP(LEFT, 1, 0, -1)
OP(RIGHT, 1, 0, -1)
OP(RIGHT_ZERO, 1, 0, -1)
OP(ADD, 1, 0, -1)
OP(SUB, 1, 0, -1)
OP(MUL, 1, 0, -1)
OP(DIV, 1, 0, -1)
OP(MOD, 1, 0, -1)
OP(POWER, 1, 0, -1)
OP(NOT, 1, 0, 0)
OP(INVERT, 1, 0, 0)
OP(TYPEOF, 1, 0, 0)
OP(NEGATE, 1, 0, 0)
OP(NUMBER, 1, 0, 0)
OP(STRING, 1, 0, 0)
OP(INCREASE, 1, 0, 0)
OP(DECREASE, 1, 0, 0)

/* --- Jumps --- */
OP(JUMP, 3, 0, 0)
OP(JUMP_TRUE, 3, 0, -1)    /* v -> */
OP(JUMP_FALSE, 3, 0, -1)
OP(LOOP, 3, 0, 0)         /* back, which takes a step of the budget */
OP(LOOP_TRUE, 3, 0, -1)
OP(AND, 3, 0, -1)          /* v -> v and a jump, or v -> */
OP(OR, 3, 0, -1)
OP(NULLISH, 3, 0, -1)
OP(GIVEN, 3, 0, -1)        /* jumps with v unless it is undefined */
OP(CHAIN, 3, 0, 0)        /* v -> undefined and a jump, for null and undefined */
OP(CHAIN_METHOD, 3, 0, 0) /* o v -> undefined and a jump */

/* --- Calls --- */
OP(CALL, 2, 0, -1)         /* o f v* -> v */
OP(NEW, 2, 0, -1)          /* undefined f v* -> v */
OP(CALL_ARRAY, 1, 0, -2)   /* o f a -> v */
OP(NEW_ARRAY, 1, 0, -2)
OP(SUPER, 2, 0, 1)        /* v* -> v, and `this` is there */
OP(SUPER_ARRAY, 1, 0, 0)
OP(FIELDS, 1, 0, 0)       /* the fields of a class for a new object */
OP(RETURN, 1, 0, -1)
OP(END, 1, 0, 0)          /* returns undefined */

/* --- Functions that stand still: async and function* --- */
OP(STATE, 1, 0, 1)        /* -> g, the promise or the generator, below all else on the stack */
OP(TELL, 2, 0, 0)         /* v -> g. The promise waits for v (0), or v is its value (1) or error (2) */
OP(ITEM, 2, 0, 0)         /* v -> {value: v, done} */
OP(SUSPEND, 3, 0, 0)      /* v -> w. v goes to the caller, and w comes with next(), which jumps, or
                           * with return(), which does not */

/* --- Errors --- */
OP(THROW, 1, 0, -1)
OP(TRY, 3, 0, 3)          /* -> three words that say where to go on */
OP(UNTRY, 1, 0, 0)        /* the last one counts no more, but stays on the stack */
OP(FINALLY, 3, 0, 1)      /* v -> v place and a jump to the finally block */
OP(BACK, 1, 0, -2)         /* v place -> v and a jump there */
OP(FAIL, 2, 0, 0)         /* an error about something that is not there */

/* --- Loops over values: three words on the stack --- */
OP(ITERATE, 1, 0, 2)      /* v -> i n d. Ends with the next step. */
OP(ITERATOR, 1, 0, 0)
OP(NEXT, 3, 0, 1)         /* i n d -> i n d v, or a jump when that was all */
OP(RESULT, 3, 0, 0)       /* what a function `next` gave back */
OP(PULL, 1, 0, 1)        /* the same without a jump: undefined when that was all */
OP(PULLED, 1, 0, 0)
OP(GATHER, 1, 0, 1)      /* the rest as an array */
OP(CLOSE, 2, 0, 0)        /* tells the iterator with so many values above that no more is needed */
OP(SPREAD, 3, 0, 0)       /* a v -> a with all of v, and a jump, when that takes no function */
OP(APPEND_BELOW, 1, 0, -1) /* a i n d v -> a i n d */
OP(KEYS, 1, 0, 2)         /* v -> i n d, for the keys of an object */
OP(NEXT_KEY, 3, 0, 1)

/* --- Classes --- */
OP(CLASS, 3, 0, 1)        /* v -> f o, the class. v is what it extends, or V_NONE. */
OP(CLASS_METHOD, 2, 0, -2) /* f o k m -> f o. 128: static */
OP(FIELD, 1, 0, -2)        /* f o k m -> f o */
OP(STATIC_FIELD, 1, 0, -2) /* f o k v -> f o */
