# Build errors

What the simulator and the package builder say, why, and what to do. `…` stands for the part that changes. The messages with a list of texts, such as `there is no English text`, say themselves what to do.

## The simulator

### `No file in … defines a const os_app_t`

The app has no table. Add `const os_app_t app_<id> = {…};` in one of its `.c` files.

### `usage: node tools/sim/sim.mjs <folder of the app> [port]`

The folder does not exist, or its name does not fit. The simulator wants a small letter first, then small letters, digits and `_`. An `id` may have a `-`, so the folder of `my-app` is called `my_app`.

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

### `compiling … failed:`

The compiler's own message follows. Every warning is an error, so an unused variable or function stops the build. The first lines matter most.

### `it uses …, which apps do not have`

The app calls something the device does not offer. [C library](c-library.md) has what works and what to use instead. A function you wrote yourself is on the list when its `.c` file is in a subfolder: only files directly in the app's folder are built.

### `… can change. An app keeps everything that changes in its memory and has no global variables except constants`

The name before it is a global variable, or a `static` one inside a function when it ends in `$` and a number. Move it into the app's structure, or make it `const`. A table of texts needs it twice: `static const char *const names[]`.

If the name is that of the app's table, write `const os_app_t`.

### `an app needs exactly one constants section and one code section`

The builder did not find the table, so nothing was left to build. The table's name has to be `app_` and the `id` from `app.json`, with `_` for `-`.

### `… has a function outside the code`

One of the four functions in the table is `NULL`. Write one that does nothing.

### `… says interface …, the SDK is …`

Write `SUMIOS_API` in the table, not a number.

### `it asks for … bytes of memory, the most is …`

The app's structure is too large. Look for the largest arrays, keep pictures and tables as `const`, and read long files in pieces.

### `the app is larger than its pages`

Code and constants take more than 256 KB together with the icon and the cover. Pictures are usually the reason: [`os_picture_t`](play.md#os_picture_t) shows a format with a quarter of the size.

## The package builder: app.json and its files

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

### `the names and the icon take … bytes, the most is …`

Simplify the icon. It needs a byte for each number in its path and one for each group of commands.

### `the cover … cannot be used: …`

The end says why. The file is missing, it is not a PNG, it is interlaced, has transparency, is not 240 × 135, or has more than 16 colours. [Icon and cover](../guides/icon-and-cover.md#a-games-cover) has a command that makes it right.

### `tools/text/make.py failed:`

The message after it names the file in `text/`, the key and what to do. [Texts in more languages](../guides/languages.md) explains the format.

### `its Portal window: …`

See [the Portal](../portal.md).

### Python errors

Some mistakes end in a Python traceback. The last line tells which:

| Last line | Cause |
| --- | --- |
| `FileNotFoundError: … 'xtensa-esp32s3-elf-gcc'` | The compiler is not on `PATH`: [how to get it](../first-app.md#6-make-the-package) |
| `FileNotFoundError: … app.json` | The folder has no `app.json`, or the path is wrong |
| `KeyError: 'version'` | `app.json` lacks this key |
| `json.decoder.JSONDecodeError: … line 4 column 3` | `app.json` is not valid JSON there. Look for a comma too many or too few |
| `FileNotFoundError: … brand/icons/icon.svg` | The icon is neither in the app's folder nor in `brand/icons` |
| `ValueError: invalid literal for int() …` | The icon's path has fractions, or commands other than `M`, `L`, `Q` and `Z` |
| `AssertionError: coordinates are 0 to 255` | The icon is larger than its square of 256 units |
| `IndexError: list index out of range` | The icon has no `<path d="…">` |

An icon whose path is written only in small letters (`m`, `l`, `q`) builds without a message and comes out empty: the table then says 1 under `icon`.
