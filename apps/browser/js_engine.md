# The machine that runs scripts

Runs JavaScript in one block of memory that the caller gives, in [js_run.c](js_run.c), [js_code.c](js_code.c), [js_heap.c](js_heap.c), [js_object.c](js_object.c) and [js_lib.c](js_lib.c), on top of [our own parser](js.md). **The app does not call it yet.** It has the language and a small library. There is no `document` and there are no promises, dates or regular expressions yet. With the parser it makes the package about 125 KB larger.

```c
static const js_host_t host = {print, random};
js_vm_t *vm = js_start(block, size, &host, mine);
js_load(vm, src, src_size, false); /* true for a module */
js_state_t went;
while ((went = js_run(vm, 1000)) == JS_PAUSED)
    ; /* time to draw a picture */
if (went == JS_FAILED)
    js_why(vm, text, sizeof text);
```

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
| A machine with nothing in it | 2,344 |

When there is no room, the step that needs it ends without a trace, `js_collect` marks what is still used and moves it together, and the step starts again. So no function in C ever holds on to a cell that moved. That is the rule to keep when you add one: **change nothing before the last thing that can fail.** A build with `JS_STRESS` collects at every step and fills what is free, which finds most mistakes at once.

## Steps

The nodes of the parser do not stay. When a function is called for the first time, `js_compile` makes one byte of code for each thing to do and at most four more, in the free part of the block. We measured first whether the machine could run the nodes themselves. Over 148 scripts of real pages, 5.6 MB with 23,579 functions:

| | bytes | for a byte of source |
| --- | ---: | ---: |
| Nodes | 10,882,296 | 1.95 |
| Steps, with constants and names of variables | 3,758,440 | 0.67 |

When memory gets short, the steps of every function that is not running go as well, and are made again from the source at the next call. That takes 150 to 190 instructions for a byte of source: 9,000 for a function of 57 bytes, 36,000 for one of 194. To keep steps in flash would hardly pay. Writing 4 KB there, with its share of erasing, takes 11 ms, and making as much takes about 7.

`js_steps.h` lists the steps. A new name or a new function of the library goes into `tests/js/tables.py` and `js_natives.h`, or into `js_library.h` when it calls what a script gave it: those functions are JavaScript themselves, as C cannot wait for a script.

## Limits

- **Time.** `js_run` stops after so many calls and turns of loops. Long work in the library counts for more. The longest that one `js_run(vm, 1000)` took in the emulator was 19 million instructions, for scripts written to be slow. A search or a `for...in` that would take longer throws a `RangeError`.
- **Depth.** Calls can take a third of the block, then they throw `Maximum call stack size exceeded`. Of the chip's stack `js_run` takes 2,096 bytes, and up to 7,072 when it parses statements inside each other up to the limit of the parser.
- **Memory.** Out of memory ends the script, and no `catch` sees it. What it changed until then stays, so whoever wants the old page back keeps a copy.
- **One function at a time has to fit** as nodes, 8 bytes each, with its steps. In 160 KB that is about 13,000 nodes, or some 25 KB of source that is not in functions inside it. 4 of the 23,579 functions are larger.
- 16 MB for one source, 63 sources, 65,000 different names and 24 bits for an index.

## What is missing or different

- `with`, `eval`, `new Function`, `BigInt`, `import`, regular expressions, `async`, generators and `super[...]` throw when the script comes to them.
- A mistake in the syntax of a function appears when it is called.
- A function declared in a block of sloppy code is there for the whole function around it from the start of the block on. Browsers put it there when they come to it.
- An arrow made before `super()` does not see `this` later, and `super()` cannot stand in one.
- `for...of` does not tell the iterator when the loop ends with an error.
- Single values in an array cannot be made read only, and the methods of arrays need a real array.
- An arrow with a value instead of a body prints as `[native code]`.

## Speed

Instructions counted in the emulator, for one turn of a loop less an empty one:

| | |
| --- | ---: |
| An empty turn, `i < n` and `i++` | 87 |
| `c = a + b`, whole numbers | 66 |
| `d = a * b + c`, other numbers | 694 |
| `v = o.x` | 74 |
| `v = a[i]` | 93 |
| `f(a, b)` | 285 |
| `o.m(1)` from a class | 349 |
| `new A()` | 1,056 |
| `{a: 1, b: 2}` | 383 |
| `s + 'x'` | 359 |
| `a.push(i)` | 304 |
| `a.map(f)` for 3 values | 3,703 |

There is no assembly in the machine. A step takes about 15 instructions, 4 of them to get to the next one, and the compiler does that as we would. Flash, caches and stalls are not in these numbers.

## Tests

- `make test` runs [test_js_run.c](../../tests/test_js_run.c): the cases in `tests/js/run` against what Node printed for them, in blocks from 8 KB on, and scripts that try to use up time, depth or memory. After a change to a case, write its `.txt` again with `node tests/js/in_node.js tests/js/run/NAME.js`.
- The rest needs a build of [machine.c](../../tests/js/machine.c), which runs files:

```sh
gcc -std=c17 -g -O1 -fsanitize=address,undefined -Iapps/browser -o build/machine \
    tests/js/machine.c apps/browser/js.c apps/browser/js_*.c -lm
node tests/js/compare.js build/machine tests/js/run/*.js
node tests/js/programs.js build/machine --count 300 --seed 1
node tests/js/reduce.js build/machine build/programs/17.js
```

`programs.js` writes programs at random and compares what they print with Node. `reduce.js` makes one that differs short. Add `-DJS_STRESS` for the build that collects at every step. [hostile.c](../../tests/js/hostile.c), built in the same way, damages scripts and runs them in machines of all sizes: `build/hostile 60 1 tests/js/run/*.js`.
