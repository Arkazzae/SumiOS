# The JavaScript parser

Our own parser for the scripts of a page, ES2022, in [js.c](js.c) and [js_scan.c](js_scan.c). It is the first half of an engine. [js_engine.md](js_engine.md) describes the other, which runs what this one reads. **The app calls neither yet.** No code comes from elsewhere.

```c
js_t j;
if (!js_parse(&j, src, size, nodes, room, false)) /* true for a module */
    print(j.error, j.error_at);
/* nodes[j.count - 1] is N_SCRIPT. Later, for an N_BODY at nodes[i]: */
js_body(&j, src, size, &nodes[i], nodes[i + 1].op, nodes + j.count, room - j.count, false);
```

`src` starts at a multiple of 16 and has `JS_PAD` zero bytes behind it. It has to stay, because the nodes point into it. The parser allocates nothing and has no globals. `js_t` takes 132 bytes and is of no use once the nodes are there.

## Nodes

A node has 8 bytes: what it is, `op`, how many kids it has and its place in the source. Kids come before their parent, which is the order a stack machine runs them in. `a = b + 1` gives

| | kind | op | kids | at |
| --- | --- | --- | ---: | --- |
| 0 | `N_NAME` | | 0 | `a` |
| 1 | `N_NAME` | | 0 | `b` |
| 2 | `N_NUMBER` | | 0 | `1` |
| 3 | `N_BINARY` | `JS_ADD` | 2 | `+` |
| 4 | `N_ASSIGN` | 0 | 2 | `=` |
| 5 | `N_EXPR` | | 1 | |
| 6 | `N_SCRIPT` | | 1 | |

The last kid of a node is right before it. Names, numbers and strings are not copied or decoded: read them in the source at `at`. [js.h](js.h) lists the kids and the `op` of each kind. `N_BODY` has no kids. Those bits hold its size.

A pattern such as `[a, b] = c` comes as the array it looked like. What could not be a pattern was refused.

## Functions wait

The body of a function is not parsed until somebody asks for it. `js_parse` leaves an `N_BODY` with its place and size, and `js_body` makes its nodes when the function is called for the first time, with the functions inside it waiting again. Most functions of a page never run.

To find where a body ends, `js_skip` needs only the brackets, quotes, comments and slashes. Vector instructions mark these, 16 bytes at a time, and a short loop in assembly walks from mark to mark. The hard part is whether a slash divides or begins a regular expression. What stands before it decides. That is right for all of the real scripts below, but it can be fooled: a regular expression right behind a labelled function, as in `a: function b() {} /}/`, is taken for a division. Then the end is missed and the parser gives an error, at once or when `js_body` finds that the body does not end where it should.

`js_function` makes the nodes of a whole function again, its parameters as well, from nothing but its place in the source. The machine that runs scripts uses that and keeps no nodes.

So a mistake inside a function is an error when the function is called, not when the page loads. Browsers refuse the whole script.

## Limits

- **16 MB** of source and **65,534 kids** of one node. Past these it says `the script is too large`.
- **Nodes.** When they run out, `j.full` is set and more of them help. In 146 scripts of real pages, half of the 19,398 functions take up to 27 nodes, 99% up to 499, and the largest takes 22,639, which is 177 KB. The code outside all functions takes up to 9,924.
- **64 statements** inside each other, where an `if` and its block are two. Past that it says `too deep`. The real scripts reach 17. Only statements take stack, 96 bytes each. Values of any depth take nodes instead. The worst case measured is 6,624 bytes, with the engine around it, out of the 12 KB that an app shares with the system.

It reads sloppy code and does not look for everything that the standard calls an early error. Names declared twice, `break` without a loop, `super` outside a method, private names nobody declared, rules of strict mode, bad escapes in strings and bad regular expressions pass. `tests/js/fuzz.js` prints the whole list. What `import` and `export` name is not in the nodes: whoever loads modules has to read it in the source. `debugger` is an empty statement. A `let`, `const` or `class` that is the whole body of an `if`, a loop or a label is refused, as nobody could reach what it declares.

## Speed

Instructions for a byte of source, counted in QEMU over the same 146 scripts, 5.6 MB:

| | with assembly | C only |
| --- | ---: | ---: |
| A script, its functions waiting | 5.7 | 19.1 |
| And then every function, each level skipped again | 39.2 | 75.2 |

The loops alone, on [page.js](../../tests/data/js/page.js): marks 1.8 and 12.3, the search for the end of a string or comment 0.6 and 9.0, the walk over brackets 3.0 and 5.0. In names both take the same number of instructions. There the assembly is ordered so that nothing waits for a load.

These are instructions and not time. QEMU knows nothing of flash, caches or stalls. `tests/device/js_ram` counts cycles on the chip, and nobody has run it there yet.

## Tests

- `make test` runs [test_js.c](../../tests/test_js.c): what small pieces and the samples in `tests/data/js` turn into, what is refused and where, every limit, and cut and damaged sources under the address sanitizer.
- `node tests/js/fuzz.js FOLDER` compares with Node. What Node accepts has to be accepted here, and Node has to make the same bytecode of a source and of what [print.h](../../tests/js/print.h) writes from the nodes, with brackets around every step. It takes hand-written cases, programs made at random and the scripts in a folder, whole and damaged.
- [tests/device/js_ram](../../tests/device/js_ram) compares each loop in assembly with its twin in C, for every byte at every place of a block, and measures both.
