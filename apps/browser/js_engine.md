# The machine that runs scripts

Runs JavaScript in one block of memory that the caller gives, in [js_run.c](js_run.c), [js_code.c](js_code.c), [js_heap.c](js_heap.c), [js_object.c](js_object.c), [js_lib.c](js_lib.c) and [js_regex.c](js_regex.c), on top of [our own parser](js.md). [running.h](running.h) runs the scripts of a page with it. It has the language and the part of the library that pages use, with async functions, generators, regular expressions, dates, JSON, `Map`, `Set` and promises, and [the document](#the-document) in [js_node.c](js_node.c), [js_dom.c](js_dom.c) and [js_page.c](js_page.c). With the parser it makes the package 129,740 bytes larger.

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

When a script has ended, `js_run` goes on with what its promises left to do. Each of those jobs fails on its own: after `JS_FAILED`, call `js_run` again for the others. `JS_DEAD` is the end: there is not even enough memory to begin with the next one.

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
| A promise | 12 as long as it waits, then 52 |
| A call that waits behind `await` | about 125 with its promise, and 8 for each variable more |
| A generator | 70, in the same way |
| A request that waits, by `fetch` or `XMLHttpRequest` | 360, 240 |
| A `Map` or a `Set` | 88, and 8 or 4 for each entry |
| A machine with nothing in it | 2,716 |

When there is no room, the step that needs it ends without a trace, `js_collect` marks what is still used and moves it together, and the step starts again. So no function in C ever holds on to a cell that moved. That is the rule to keep when you add one: **change nothing before the last thing that can fail.** A build with `JS_STRESS` collects at every step and fills what is free, which finds most mistakes at once.

## Steps

The nodes of the parser do not stay. When a function is called for the first time, `js_compile` makes one byte of code for each thing to do and at most four more, in the free part of the block. We measured first whether the machine could run the nodes themselves. Over 148 scripts of real pages, 5.6 MB with 23,579 functions:

| | bytes | for a byte of source |
| --- | ---: | ---: |
| Nodes | 10,882,296 | 1.95 |
| Steps, with constants and names of variables | 3,758,440 | 0.67 |

When memory gets short, the steps of every function that is not running go as well, and are made again from the source at the next call. That takes 150 to 190 instructions for a byte of source: 9,000 for a function of 57 bytes, 36,000 for one of 194. To keep steps in flash would hardly pay. Writing 4 KB there, with its share of erasing, takes 11 ms, and making as much takes about 7.

`js_steps.h` lists the steps.

## Calls that stand still

An `async` function and a generator can stop in the middle and go on later. Nothing in C waits for that. The step `SUSPEND` copies the part of the value stack that belongs to the call into a cell, with the function and `this`, and the call is over. `next()`, or the job behind an `await`, puts it back where it then is. So a call that stands still is an object like any other: the collector sees it, it takes no stack, `js_write` may come in between, and one that nobody can wake any more goes. Thousands of them end in `out of memory`.

- The cell belongs to an object of the kind `C_STATE`. For a generator that is the iterator, for an `async` function its promise.
- What the call keeps in places that move, such as where its `try` goes on, is counted from the place before it and not from the start of the stack.
- The steps of such a function stand in a `try` of their own, which turns what it throws into a promise that fails.
- `await` takes one job, and returning a promise takes three, as in the standard. Our cases compare the order of the jobs with Node.

## The library

A function that only works with values is in C and has a line in `js_natives.h`. One that calls what a script gave it is JavaScript itself, in [js_library.js](js_library.js), as C cannot wait for a script. `python3 -B tests/js/tables.py` turns that file into `js_library.h` and writes the tables of names. The lists in it say what each object of the library has.

- **In C** a function gets `args`: the function itself, `this` and then what it was given. It returns a value, or `V_NONE` with `vm->step` when it needs more room, threw something or ran out of steps. It can also hand over to a function in JavaScript, with `become`. Call `js_to_string` before you look at the text of a string, as `a + b` keeps long strings in pieces.
- **In JavaScript** use only what begins with `$`, as a page can change everything else. Names like `this.#$list` are private.
- **Regular expressions** become steps when they run for the first time. The matcher keeps the places to go back to in the free part of the block and not on the stack of the chip. It counts its steps, and too many throw `This takes too long`.

## The document

The machine reads HTML, runs the scripts in it and gives HTML back. So whoever shows pages needs to know nothing about scripts: the page goes in, and the same page as the scripts left it comes out.

```c
js_page(vm, address);                       /* an empty document */
while ((n = read(file, text, sizeof text))) /* pieces of any size */
    for (const char *p = text; js_read(vm, &p, text + n) == JS_PAUSED;)
        run(vm);                            /* js_run until nothing is left: a script comes first */
js_read_end(vm);
run(vm);                                    /* deferred scripts, DOMContentLoaded, load */
for (int32_t ms; (ms = js_wait(vm)) >= 0 && (time += ms) < 2000; run(vm))
    js_forward(vm, ms);                     /* to the next timer, without waiting for it */
js_write(vm, false);                        /* through host.write and host.copy */
```

### A node

A node is an object like any other, so a script can keep it, compare it and put its own properties on it, and the collector needs to know nothing about it. Where others have what they inherit from, a node has its tag: what it inherits from follows from that.

| word | an element | a text or a comment |
| --- | --- | --- |
| 0 | the head, with how many properties it has | the same |
| 1 | its tag as a name, and bits such as "this script ran" | `#text`, `#comment` |
| 2 | its properties: attributes, and what scripts put there | its text, until a script puts something there |
| 3 | its parent | the same |
| 4 | the next sibling, and behind the last one the first | the same |
| 5 | its last child | |

That makes 24 bytes for an element and 20 for a text, with 4 and the text itself. Attributes stand in the table of properties under keys that no script can name, 8 bytes each with one word for the table, and the value. The last child leads to the first one, so the reader adds a child at once and every walk works with parent and next alone. Walks use no stack, whatever the depth.

Texts of white space between two tags become one space or one line, which takes no bytes, and values of `class` that come again are there once.

| In 200 KB, with a class on most elements and 250 letters to a paragraph | the page | elements |
| --- | ---: | ---: |
| alone | 133 KB | 2,264 |
| beside a script that listens to every article | 119 KB | 2,022 |
| beside jQuery 3.7.1 at work, its source in flash | 79 KB | 1,339 |

### What does not have to be in the block

Most of a page is not what its scripts work on. The contents of `style`, `svg`, `noscript` and of data for search engines, and values longer than 1 KB, such as pictures in an address, stay where the page is: the node has only their place and size, `host.copy` writes them out again, and a script finds them empty. Without `host.copy` all of it is in the block.

The text of a script is moved to `host.keep`, such as to flash, or becomes a source inside the block. The node then points into that source, so it is there once.

### Reader and collector

The reader takes one byte after the other, so it does not matter where a piece ends. All that it knows is in one cell: the element that is open, whose parents are the others that are open, the name that waits for its value, and the text so far, which is the last cell and grows. When a byte finds no room, the reader stops in front of it, the collector runs, and the reader goes on with the same byte. `innerHTML` has a reader of its own in the same way, and `document.write` gives its text to the reader of the page, which goes on behind it.

Tags that may be left out are added (`html`, `head`, `body`, the end of `p`, `li`, `td` and so on), an end without a start is dropped, and elements that would be more than 256 deep become siblings.

### Scripts, events and time

`js_run` takes what comes next when nothing runs: a script of the page that the reader met, then those with `defer`, `DOMContentLoaded`, those with `async` and those that scripts added, and `load`. It asks `host.script` for the source of each when its turn comes, so the same page asks in the same order every time. Without a source the element gets `error`.

Each script fails on its own, as in any browser, and what it changed until then stays. That also goes for one that runs out of memory: `js_run` says `JS_FAILED`, the next one may run, and **the document is whole at every moment**. So `js_write` may come between any two calls of `js_run`, also while a script is halfway, and behind `JS_DEAD`.

Time only moves with `js_forward`, so a page that waits two seconds for its text does not make anybody wait. `Date.now()` and `performance.now()` move with it. `js_event` sends an event to an element, which it knows by its number in what `js_write` wrote, and `js_prevented` says whether a script wants nothing else to happen.

### Requests

Scripts run without a network, so `fetch` and `XMLHttpRequest` only note what they want. When the page is read, its scripts ran and `load` is over, `js_run` asks `host.get` for each of them, once and in their order:

| the host says | what the script gets |
| --- | --- |
| `JS_GIVEN` | the answer, with any status |
| `JS_BROKEN` | an error, as without a network |
| `JS_LATER` | nothing. The promise stays open, `readyState` stays 1, and `js_wait` does not count it. |

So the host can note an address, say `JS_LATER`, get it when the scripts have ended, and begin the page again from its start. That works because the same page does the same each time: what a script sees depends on nothing but the page, the scripts, the answers, the block, and what `host.random` and `host.now` say. Give it the same of those two in each round, as many addresses have a time or a random number in them.

The address is a whole one with `http` or `https` and without its fragment, but it can have any other letter, also spaces and line ends, so **look at it before it goes into a request**.

**The text of an answer stays where it is**, as that of a script does, and takes one of the 47 sources as long as something uses it. `text()` and `responseText` are strings whose letters lie outside the block. `json()` and `responseType = 'json'` read them from there, so an answer may be larger than the block when it means little. Usual lists take a bit more than their text: 300 entries in 75 KB take 93 KB, and need a block of 140 KB to be read. Broken UTF-8 is not repaired, and a mark at the beginning is left out.

- **`fetch`** takes an address or an object with `url`, such as a `URL`, and `method`, `body` and `signal`. Anything but `GET`, or a body, fails with a `TypeError` before the host hears of it. Headers go nowhere. The answer has `ok`, `status`, `statusText` (always empty), `url`, `redirected` (always `false`), `type` (always `basic`), `bodyUsed` (always `false`, so it can be read twice), `headers.get` and `headers.has`, `text()`, `json()` and `clone()`. Of the headers only `content-type` is known.
- **`XMLHttpRequest`** has `open`, `send`, `abort`, `responseType` with `text` and `json`, and tells `readystatechange`, `load`, `error`, `abort` and `loadend`. `readyState` goes from 1 to 4. A request that is not asynchronous fails in `send()` with a `NetworkError`, and another method than `GET` gets `error`. `timeout` and headers do nothing. The requests of jQuery from 1.9 to 4.0, Zepto, axios from 0.21 to 1.7 and AngularJS 1.8 work with it.
- **`AbortController`** stops a request that the host was not asked for yet. Its signal has listeners, but as an option of `addEventListener` it does nothing.

`on...` attributes and properties run behind the listeners of the same element, and a document tells nobody of `readystatechange`.

### What a page cannot do

`fetch` and `XMLHttpRequest` ask only the host, and only to get something. There is no `WebSocket` or `sendBeacon`, and a picture or a frame that a script makes loads nothing. `document.cookie` is empty and keeps what a script last wrote to it, which has nothing to do with the cookies of the host. `localStorage` and `sessionStorage` are one object, empty when the page begins and gone when it ends. A script that wants to go to another address or send a form only tells the host, through `host.go`. The address is a whole one, but it can be anything, `javascript:` as well, so **whoever follows it has to look at it first**. `history.pushState` changes what `location` says and nothing else.

`navigator.userAgent` is `SumiBrowser`.

### What is missing in the document

- Nothing has a place. `offsetWidth` and its family give the size of the screen, `getBoundingClientRect` gives zeros, `getComputedStyle` only knows what stands in `style`, and no `matchMedia` matches.
- An `IntersectionObserver` hears once that each element is in view, so what a page loads late is there at once. A `MutationObserver` never hears anything.
- Selectors have `:not()`, `:first-child`, `:last-child`, `:empty`, `:checked`, `:disabled`, `:enabled` and `:root`. `:hover` and the like match nothing. Others, such as `:nth-child()`, `:is()`, `:has()` and `:scope`, throw a `SyntaxError`, as every browser does for what it does not know.
- `querySelectorAll`, `children` and the like are arrays made at that moment, so they do not change later.
- Custom elements can be defined but never come to life, and there is no shadow tree.
- A document that `DOMParser` or `createHTMLDocument` makes runs no scripts, and the second one has no title.
- No `Request`, `Headers` and `Response` to make, `blob()` and `arrayBuffer()` of an answer, `MessageChannel`, `requestIdleCallback`, `createRange`, `createTreeWalker`, `getSelection`, `CSS.supports`, `crypto`, `TextEncoder`, `document.forms`, and no names of elements as variables. `FormData` only says that nothing is one. A canvas and sound have no methods.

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
| Reading a page and writing it | +7,904 |
| Elements, attributes, selectors, `innerHTML` | +9,296 |
| Events, timers, `window`, addresses, scripts that scripts add, `new Function` | +10,528 |
| `async` functions and generators | +1,248 |
| `fetch`, `XMLHttpRequest`, `AbortController` and reading JSON with less memory | +2,624 |
| `document.cookie`, `FormData`, `getNamedItem` | +132 |
| Digits for `toFixed` and `toPrecision`, as `snprintf` of the device has no `%f` | +488 |
| **Now** | **130,360** |

[js_small.h](js_small.h) holds the options for every file of the engine. What is behind it in a file is built for size. The steps themselves, further down in `js_run.c`, are not. A file without it works, but takes more bytes. The builder leaves out the padding in front of what gets jumped to, in all files of the engine but `js_run.c`. There it would save another 500 bytes, but the chip may need one more cycle for a jump to where no word begins, and the machine jumps at every step.

## Limits

- **Time.** `js_run` stops after so many calls and turns of loops. Long work in the library and in the document counts for more. The longest that one `js_run(vm, 1000)` took in the emulator, for scripts written to be slow, was 21 million instructions without a document, and 70 million for `innerHTML` with 5,000 elements. A search, a `for...in`, a selector or a regular expression that would take longer throws a `RangeError`. `js_read` of 1 KB took at most 290,000, and `js_write` 12 million for a page of 4,000 texts.
- **Depth.** Calls can take a third of the block, then they throw `Maximum call stack size exceeded`. Of the chip's stack `js_run` takes about 1,650 bytes, and up to 6,624 when it parses statements inside each other up to the limit of the parser.
- **Memory.** Out of memory ends the script that runs, and no `catch` sees it. What it changed until then stays, so whoever wants the old page back keeps a copy.
- **One function at a time has to fit** as nodes, 8 bytes each, with its steps. In 160 KB that is about 13,000 nodes, or some 25 KB of source that is not in functions inside it. 4 of the 23,579 functions are larger.
- **Work left by promises** is a list in the block, so a page that makes more and more of it runs out of memory or is endless like any other.
- 200 timers and requests that were not asked for yet at once, 47 sources and answers that something still uses, 16 MB for one of them, 65,000 different names, 128 bytes for the name of a tag or an attribute, and 24 bits for an index.

## What is missing or different

- `with`, `eval`, `BigInt`, `import` and `super[...]` throw when the script comes to them. `Proxy` is not there.
- `for await` and `async function*` throw when the script comes to them, and so does `await` outside a function.
- `yield*` gives the values of another iterator one after the other, but what `next(v)` and `throw(e)` bring does not get there. `return()` ends it. A generator that is asked while it runs says that it is over.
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
- `Math.tan`, `asin` and `acos` can differ in the last digit.
- Not there, as few of the 148 scripts or none use it: `Reflect`, `Intl`, typed arrays, `SQRT2` and the other roots and logarithms.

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
| `await 0` | 9,500 |
| `g.next()` of a generator | 1,480 |

Everything is built with `-Os` except the loop over the steps, where that would cost 14 to 61%. The rest is up to 28% slower than with `-O2`, for a quarter less of bytes.

There is no assembly in the machine. A step takes about 15 instructions, 4 of them to get to the next one, and the compiler does that as we would. Flash, caches and stalls are not in these numbers.

## Tests

- `make test` runs [test_js_run.c](../../tests/test_js_run.c): the cases in `tests/js/run` against what Node printed for them, in blocks from 8 KB on, and scripts that try to use up time, depth or memory. After a change to a case, write its `.txt` again with `node tests/js/in_node.js tests/js/run/NAME.js > tests/js/run/NAME.txt`. It takes only files from there, as they run with your rights, and a case that throws in Node gets no answer.
- [test_js_page.c](../../tests/test_js_page.c) does the same for the document: HTML of all kinds read in pieces of any size and written twice, the pages in `tests/js/page` against what they have to print and leave, a page written while its scripts are halfway in blocks from 8 KB on, clicks, and answers of the web with all kinds of bytes. Node has no document, so those answers were checked by hand.
- Both are built with the `snprintf` and `strtod` of the device. Those know less than the ones of a computer, where a format that the device lacks would go unnoticed.
- The rest needs a build of [machine.c](../../tests/js/machine.c), which runs files:

```sh
gcc -std=c17 -g -O1 -fsanitize=address,undefined -Iapps/browser -o build/machine \
    tests/js/machine.c apps/browser/js.c apps/browser/js_*.c -lm
node tests/js/compare.js build/machine tests/js/run/*.js
node tests/js/programs.js build/machine --count 300 --seed 1
node tests/js/reduce.js build/machine build/programs/17.js
```

`programs.js` writes programs at random and compares what they print with Node. `reduce.js` makes one that differs short. Add `-DJS_STRESS` for the build that collects at every step. [hostile.c](../../tests/js/hostile.c), built in the same way, damages scripts and pages and runs them in machines of all sizes: `build/hostile 60 1 tests/js/run/*.js tests/js/page/*.html`. [page.c](../../tests/js/page.c) reads one page, runs its scripts and writes what they leave. With `-l LIST` the page and its scripts come from files that the list names, so a stored page of the web runs without the network, and its requests are only printed. Build it with `-m32` to see how much memory a page takes on the chip, where addresses are half as long.
