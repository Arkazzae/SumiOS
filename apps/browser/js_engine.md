# The machine that runs scripts

Runs JavaScript in one block of memory that the caller gives, in [js_run.c](js_run.c), [js_code.c](js_code.c), [js_heap.c](js_heap.c), [js_object.c](js_object.c), [js_lib.c](js_lib.c) and [js_regex.c](js_regex.c), on top of [our own parser](js.md). **The app does not call it yet.** It has the language and the part of the library that pages use, with regular expressions, dates, JSON, `Map`, `Set` and promises. There is no `document` yet. With the parser it makes the package 98,140 bytes larger.

```c
static const js_host_t host = {print, random, now, zone}; /* each can be NULL */
js_vm_t *vm = js_start(block, size, &host, mine);
js_load(vm, src, src_size, false); /* true for a module */
js_state_t went;
while ((went = js_run(vm, 1000)) == JS_PAUSED)
    ; /* time to draw a picture */
if (went == JS_FAILED)
    js_why(vm, text, sizeof text);
```

When a script has ended, `js_run` goes on with what its promises left to do. Each of those jobs fails on its own: after `JS_FAILED`, call `js_run` again for the others.

Load the next script of the page into the same machine, and it finds what the one before left. The **source is only read**. It has to start at a multiple of 16, with `JS_PAD` zero bytes behind it, and to stay as long as the machine does, because names and functions point into it. So it can lie in flash and takes none of the block. Nothing else is allocated, there are no globals, and nothing in C calls itself, whatever a script does.

## The block

```
js_vm_t | cells, one after the other | free | values of the calls
```

A value has 32 bits: a whole number of 31 bits, a cell, or a name. A cell is an object, a string, the variables that a closure shares and so on, with one word in front of it:

| | bytes |
| --- | ---: |
| A whole number up to 2^30 | 0 |
| Any other number | 12 |
| A string | 4 and its text, rounded up |
| `{a: 1, b: 2}` | 32 |
| `[1, 2, 3]` | 36 |
| A closure | 24 |
| An object of a class | 12, and 4 and 8 for each property |
| `new Date` | 16 |
| `/ab+c/g`, once it ran | 20, and its steps |
| A promise | 60 |
| A `Map` or a `Set` | 88, and 8 or 4 for each entry |
| A machine with nothing in it | 2,280 |

When there is no room, the step that needs it ends without a trace, `js_collect` marks what is still used and moves it together, and the step starts again. So no function in C ever holds on to a cell that moved. That is the rule to keep when you add one: **change nothing before the last thing that can fail.** A build with `JS_STRESS` collects at every step and fills what is free, which finds most mistakes at once.

## Steps

The nodes of the parser do not stay. When a function is called for the first time, `js_compile` makes one byte of code for each thing to do and at most four more, in the free part of the block. We measured first whether the machine could run the nodes themselves. Over 148 scripts of real pages, 5.6 MB with 23,579 functions:

| | bytes | for a byte of source |
| --- | ---: | ---: |
| Nodes | 10,882,296 | 1.95 |
| Steps, with constants and names of variables | 3,758,440 | 0.67 |

When memory gets short, the steps of every function that is not running go as well, and are made again from the source at the next call. That takes 150 to 190 instructions for a byte of source: 9,000 for a function of 57 bytes, 36,000 for one of 194. To keep steps in flash would hardly pay. Writing 4 KB there, with its share of erasing, takes 11 ms, and making as much takes about 7.

`js_steps.h` lists the steps.

## The library

A function that only works with values is in C and has a line in `js_natives.h`. One that calls what a script gave it is JavaScript itself, in [js_library.js](js_library.js), as C cannot wait for a script. `python3 -B tests/js/tables.py` turns that file into `js_library.h` and writes the tables of names. The lists in it say what each object of the library has.

- **In C** a function gets `args`: the function itself, `this` and then what it was given. It returns a value, or `V_NONE` with `vm->step` when it needs more room, threw something or ran out of steps. It can also hand over to a function in JavaScript, with `become`. Call `js_to_string` before you look at the text of a string, as `a + b` keeps long strings in pieces.
- **In JavaScript** use only what begins with `$`, as a page can change everything else. Names like `this.#$list` are private.
- **Regular expressions** become steps when they run for the first time. The matcher keeps the places to go back to in the free part of the block and not on the stack of the chip. It counts its steps, and too many throw `This takes too long`.

## Size

A package has at most 256 KB, so the engine is built for size. Bytes that it adds to the package of the browser:

| | |
| --- | ---: |
| The language with `-O2` | 124,996 |
| with `-Os`, but the loop over the steps with `-O2` | 93,984 |
| with shorter tables and texts | 87,352 |
| Regular expressions | +7,168 |
| Small functions of strings, numbers and arrays | +3,884 |
| JSON | +2,096 |
| `Map`, `Set`, `WeakMap`, `WeakSet` | +1,640 |
| Promises, jobs, `queueMicrotask` | +1,624 |
| `Date` | +4,452 |
| `encodeURIComponent` and its family | +1,036 |
| Short calls of the builder, more options of the compiler and shorter texts | -9,524 |
| No padding in front of what gets jumped to | -1,588 |
| **Now** | **98,140** |

[js_small.h](js_small.h) holds the options for every file of the engine. What is behind it in a file is built for size. The steps themselves, further down in `js_run.c`, are not. A file without it works, but takes more bytes. The builder leaves out the padding in front of what gets jumped to, in all files of the engine but `js_run.c`. There it would save another 500 bytes, but the chip may need one more cycle for a jump to where no word begins, and the machine jumps at every step.

## Limits

- **Time.** `js_run` stops after so many calls and turns of loops. Long work in the library counts for more. The longest that one `js_run(vm, 1000)` took in the emulator was 21 million instructions, for scripts written to be slow. A search, a `for...in` or a regular expression that would take longer throws a `RangeError`.
- **Depth.** Calls can take a third of the block, then they throw `Maximum call stack size exceeded`. Of the chip's stack `js_run` takes about 1,600 bytes, and up to 6,624 when it parses statements inside each other up to the limit of the parser.
- **Memory.** Out of memory ends the script, and no `catch` sees it. What it changed until then stays, so whoever wants the old page back keeps a copy.
- **One function at a time has to fit** as nodes, 8 bytes each, with its steps. In 160 KB that is about 13,000 nodes, or some 25 KB of source that is not in functions inside it. 4 of the 23,579 functions are larger.
- **Work left by promises** is a list in the block, so a page that makes more and more of it runs out of memory or is endless like any other.
- 16 MB for one source, 63 sources, 65,000 different names and 24 bits for an index.

## What is missing or different

- `with`, `eval`, `new Function`, `BigInt`, `import` and `super[...]` throw when the script comes to them.
- An `async` function or a generator throws at the call, also when there is no `await` or `yield` in it, as it could only return something else than the page expects.
- A mistake in the syntax of a function appears when it is called.
- A function declared in a block of sloppy code is there for the whole function around it from the start of the block on. Browsers put it there when they come to it.
- An arrow made before `super()` does not see `this` later, and `super()` cannot stand in one.
- `for...of` does not tell the iterator when the loop ends with an error.
- Single values in an array cannot be made read only, and the methods of arrays need a real array.
- An arrow with a value instead of a body prints as `[native code]`.

In the library:

- **Regular expressions** have no `(?<=`, `\k<name>`, `groups` or `$<name>`, and the replacement text no `` $` `` and `$'` and no groups past 9. `\p{...}` and `\cX` are not understood but do not throw. Upper and lower case count as the same only for Latin, Greek and Cyrillic letters. A letter outside the first 65,536 is one letter without the flag `u` as well. `source` does not escape `/`, and `includes` and the like take a pattern as its text.
- **Dates** know the zone that the host gives and no names of zones. `toLocaleString` and the like write American English. What is read: the ISO form, and the forms that `toString`, `toUTCString` and American dates have. There is no `setUTC...`.
- **Promises** have no `allSettled` and `any`, and nobody hears of one that fails without a `catch`.
- **`WeakMap` and `WeakSet`** keep what they hold, and take any key. `Map` and `Set` search from the start.
- **JSON.parse** takes no second argument.
- `seal` and `preventExtensions` do nothing. `localeCompare` compares the codes of letters, and `normalize` returns what it got. `Math.hypot` takes two numbers. `toString(2)` of a fraction can differ in its last digits. `repeat` makes at most 100,000 bytes. `URIError` is a `TypeError`.
- Not there, as few of the 148 scripts or none use it: `Reflect`, `Intl`, `Object.is`, `btoa`, `atob`, typed arrays, `Math.tan`, `asin`, `acos`, `SQRT2` and the other roots and logarithms.

## Speed

Instructions counted in the emulator, for one turn of a loop less an empty one:

| | |
| --- | ---: |
| An empty turn, `i < n` and `i++` | 92 |
| `c = a + b`, whole numbers | 70 |
| `d = a * b + c`, other numbers | 862 |
| `v = o.x` | 78 |
| `v = a[i]` | 94 |
| `f(a, b)` | 330 |
| `o.m(1)` from a class | 409 |
| `new A()` | 1,287 |
| `{a: 1, b: 2}` | 399 |
| `s + 'x'` | 419 |
| `a.push(i)` | 393 |
| `a.map(f)` for 3 values | 4,007 |
| `/b/.test(s)` | 2,140 |
| `/^\d+$/.test(s)`, 5 digits | 3,128 |
| `s.replace(/^\s+\|\s+$/g, '')`, 24 letters | 34,630 |
| `s.split(' ')`, 5 parts | 1,589 |

Everything is built with `-Os` except the loop over the steps, where that would cost 14 to 61%. The rest is up to 28% slower than with `-O2`, for a quarter less of bytes.

There is no assembly in the machine. A step takes about 15 instructions, 4 of them to get to the next one, and the compiler does that as we would. Flash, caches and stalls are not in these numbers.

## Tests

- `make test` runs [test_js_run.c](../../tests/test_js_run.c): the cases in `tests/js/run` against what Node printed for them, in blocks from 8 KB on, and scripts that try to use up time, depth or memory. After a change to a case, write its `.txt` again with `node tests/js/in_node.js tests/js/run/NAME.js`. It takes only files from there, as they run with your rights, and a case that throws in Node gets no answer.
- The rest needs a build of [machine.c](../../tests/js/machine.c), which runs files:

```sh
gcc -std=c17 -g -O1 -fsanitize=address,undefined -Iapps/browser -o build/machine \
    tests/js/machine.c apps/browser/js.c apps/browser/js_*.c -lm
node tests/js/compare.js build/machine tests/js/run/*.js
node tests/js/programs.js build/machine --count 300 --seed 1
node tests/js/reduce.js build/machine build/programs/17.js
```

`programs.js` writes programs at random and compares what they print with Node. `reduce.js` makes one that differs short. Add `-DJS_STRESS` for the build that collects at every step. [hostile.c](../../tests/js/hostile.c), built in the same way, damages scripts and runs them in machines of all sizes: `build/hostile 60 1 tests/js/run/*.js`.
