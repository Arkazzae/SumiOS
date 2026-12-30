# Build errors

What the simulator and the package builder say, why, and what to do. `…` stands for the part that changes. The messages with a list of texts, such as `there is no English text`, say themselves what to do.

## The simulator

### `No file in … defines a const os_app_t`

The app has no table. Add `const os_app_t app_<id> = {…};` in one of its `.c` files.

### `There is no folder …`

The path is wrong. It counts from the folder you are in.

### `… An id has 1 to 15 lower case letters, digits and -. …`

The simulator takes the id from `app.json`, and from the name of the folder while there is no `app.json`. The message says which of the two to change.

### `app.json is not valid JSON: …`

### `app.json has no "id"…`

As in the [package builder](#the-package-builder-appjson-and-its-files).

### `there is no such font`

`os_font` got a number that is not in [its table](system.md#os_font).

### `draw() asked for a time in the past`

`draw` returned a moment before `now`. Return `now` for the next frame. A frequent cause is an old start time: `start + n * step` with an `n` that is too small.

### `a value needs a name of 1 to 15 characters`

See [`os_save`](system.md#os_save).

### `a value has at most 1024 bytes`

Split the value, or write a [file](files.md).

### `a path starts with / and has at most OS_PATH_MAX bytes`

See the rules for [paths](files.md). `a path has no empty parts and no ..`, `a path does not end with /` and `the card cannot store this name` belong to them too.

### `a card needs two lines of text`

Give the [card](system.md#os_card_t) both a `title` and a `line`.

An AddressSanitizer or UndefinedBehaviorSanitizer report names the file and the line of a mistake with memory. Fix it even if the app seems to work: on the device the same mistake damages the system. `SEGV on unknown address 0x000000000000` at the start means that a function in the table is `NULL`.

## The package builder: what you wrote in C

### `… is not on PATH. docs/first-app.md says how to get it, in step 6`

The compiler for the device is missing, or this terminal does not know where it is. [Make the package](../first-app.md#6-make-the-package) says where to get it and what to type.

### `compiling … failed:`

The compiler's own message follows. Every warning is an error, so an unused variable or function stops the build. The first lines matter most.

### `it uses …, which apps do not have`

The app calls something the device does not offer. [C library](c-library.md) has what works and what to use instead. A function you wrote yourself is on the list when its `.c` file is in a subfolder: only files directly in the app's folder are built.

### `… can change. An app keeps everything that changes in its memory and has no global variables except constants`

The name before it is a global variable, or a `static` one inside a function when it ends in `$` and a number. Move it into the app's structure, or make it `const`. A table of texts needs it twice: `static const char *const names[]`.

If the name is that of the app's table, write `const os_app_t`.

### `there is no const os_app_t …. The table is called app_ and the id, …`

The table in the C file and the `id` in `app.json` do not match. With `my-app` in `app.json` the table is `app_my_app`. When the message says `only app_…`, that is the name it found.

### `… has a function outside the code`

One of the four functions in the table is `NULL`. Write one that does nothing.

### `… says interface …, the SDK is …`

Write `SUMIOS_API` in the table, not a number.

### `it asks for … bytes of memory, the most is …`

The app's structure is too large. Look for the largest arrays, keep pictures and tables as `const`, and read long files in pieces. If it still does not fit, a [large app](app.md#os_memory) can ask for a block.

### `it asks for a state of … bytes, the most beside a block is …`

The first number of `OS_LARGE` is for what `open`, `key` and `draw` get as `app`. Move the large arrays into the block.

### `it asks for a block of … bytes, the most is …`

No system has more for one app.

### `the app is larger than its pages`

Code and constants take more than 256 KB together with the icon and the cover. Pictures are usually the reason: [`os_picture_t`](play.md#os_picture_t) shows a format with a quarter of the size.

## The package builder: app.json and its files

### `there is no …. docs/reference/app-json.md shows what goes into it`

The folder has no `app.json`, or the path you gave is wrong.

### `app.json is not valid JSON in line …, column …: …`

Look there and at the end of the line before. Usually a comma is missing between two keys, or there is one after the last.

### `app.json has no "…". …`

`id`, `name` and `version` are required.

### `app.json has to be one object in { }`

### `"names" in app.json has to be an object, such as {"pl": "Zegar"}`

[app.json](app-json.md) has a whole one to copy.

### `"…" in app.json has to be a text in quotes`

Such as `"version": "1.0.0"`, not `1.0`.

### `the id has 1 to 15 lower case letters, digits and -`

### `the version has at most 15 bytes`

### `the group is one of …`

These name the key in [app.json](app-json.md) and its rule.

### `… is not a language code of two lower case letters`

A key in `names` has to be a code such as `pl`.

### `the name … has to have 1 to 31 bytes`

Bytes, not letters: `ą` takes two.

### `the name … has characters the fonts do not have: …`

The fonts have the Latin letters of Europe. Emoji, Cyrillic and Chinese are not in them.

### `the author … has to have 1 to 31 bytes`

### `the author … has characters the fonts do not have: …`

The same rules as for the name.

### `the author … would pass for the project. …`

The Store calls the project's own apps official. Put your name or nickname in `author`.

### `the icon … is neither in the app's folder nor in brand/icons`

`icon` is the name of a file, such as `icon.svg`.

### `the icon … has … paths. Combine all shapes into one …`

The builder reads one `<path d="…">`. Circles, rectangles and further paths have to become part of it.

### `the icon … uses …. Its path can have only M, L, Q and Z, in capitals`

Small letters are relative commands, and `C`, `S`, `A`, `H` and `V` are other kinds of lines. [Icon and cover](../guides/icon-and-cover.md#an-apps-icon) shows how to draw one without them.

### `the icon … has fractions. Round the numbers of its path`

### `the icon … leaves its square: … is not from 0 to 255`

Scale the drawing to a square of 256 units.

### `the icon … is empty. Its path has to draw something with L or Q`

### `the icon … has a path that cannot be read: …`

`M` and `L` need two numbers each and `Q` four, and a path starts with `M`.

### `the names and the icon take … bytes, the most is …`

Simplify the icon. It needs a byte for each number in its path and one for each group of commands.

### `"network" in app.json cannot be used: …`

What follows says which part. The most common ones:

- `… is not a host such as api.example.com or api.example.com:8443`: it has `https://`, a path, a `*`, an upper case letter or is an IP address. Write only the name.
- `the host "{server}" needs a field "server" in "account"`: add the field, or write the host itself.
- `has unknown keys`: a word is misspelt. Here the builder does not ignore it.
- `"value" of "auth" needs fields`: a key or a password does not belong in `app.json`, where anyone can read it. Name a field, such as `Bearer {token}`, and the owner types it.

All rules are at [`network`](app-json.md#network).

### `"opens" in app.json cannot be used: …`

- `… is not an ending such as epub`: write it in lower case and without the dot, 1 to 4 letters and digits.
- `it has … endings, the most is 8` or `it has an ending twice`: name the ones your app is made for.

See [`opens`](app-json.md#opens).

### `the cover … cannot be used: …`

The end says why. The file is missing, it is not a PNG, it is interlaced, has transparency, is not 240 × 135, or has more than 16 colours. [Icon and cover](../guides/icon-and-cover.md#a-games-cover) has a command that makes it right.

### `tools/text/make.py failed:`

The message after it names the file in `text/`, the key and what to do. [Texts in more languages](../guides/languages.md) explains the format.

### `its Portal window: …`

[Write a window](../portal.md#write-a-window) has the rules.
