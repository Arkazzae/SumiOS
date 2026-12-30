# Sushi

Type or paste something unreadable, and Sushi says what it probably is and takes it apart one bite at a time: Base64, gzip, JSON, a token, a shifted alphabet. Each step becomes a piece on the board, and the result goes to a phone, a file or another computer.

<img src="pictures/type.png" width="240" alt="A line of Base64 on the plate, and below it what is inside"> <img src="pictures/json.png" width="240" alt="Three pieces on the board above the unpacked JSON"> <img src="pictures/belt.png" width="240" alt="Operations on a conveyor belt, each with its result">

| Key | Does |
| --- | --- |
| Letters | Type the data. On the belt they search the operations |
| Enter | Take the suggested bite, or what the chopsticks hold |
| Tab | The belt with every operation |
| Left, right | Move the chopsticks. On the belt, go to the next kind |
| Up, down | Scroll, by a whole screen with `Fn`. Up from the first line goes to the steps |
| Space | On a result, text or bytes. On a step, leave it out |
| Backspace | Take back the last step, or remove the chosen one |
| Esc | Back, and from the data to an empty field |

On the first screen and on a result, `;` `.` `,` and `/` are the arrows printed on them, so a text cannot begin with one of them there. In Russian the arrows need `Fn`.

An operation that does not fit is pale. Take it anyway and Sushi shows the character that is in the way. There are at most seven steps, and at most 8 KB of data. Opening a token shows what is in it, but does not check its signature.

## Where data comes from

- **The keys.**
- **Make something:** a UUID, a password, a PIN, keys, a random number, filler text or the time in seconds. Left and right change the size, Space makes another. The random numbers are the system's own for keys, so this needs a system that gives them to Sushi.
- **A file from the card.** Of a file larger than 8 KB you can take the beginning, or the CRC-32, MD5, SHA-1, SHA-256 or SHA-512 of all of it.
- **A computer.** Send text from the Portal, or with `sumi put notes.txt /sushi/inbox.txt`. While the screen is open, a file with this name goes to the plate and to the history, and is then removed. One larger than 8 KB stays there.

## Where it goes

- **A QR code**, for up to about 270 bytes of text. Enter saves it as a PNG.
- **Another computer**, typed by Sushi as a Bluetooth or USB keyboard. Nothing is typed before you press Enter on the screen that shows the computer, and Esc stops it. If the connection goes or the device locks, Sushi says how far it got and never goes on by itself. The computer needs a US layout, or the Polish one for Polish letters. A character that has no key there is named first, and nothing is typed.
- **The card**, as `/sushi/result-20261217-140500.txt`, or `.bin` when it is no text. A file that is there is never replaced.
- **My recipes**, which keeps the steps without the data. The next time, choose the recipe first and the data second.

<img src="pictures/serve.png" width="240" alt="Four ways to serve a result"> <img src="pictures/typing.png" width="240" alt="A text is being typed into a laptop"> <img src="pictures/history.png" width="240" alt="Earlier data with the steps that belong to it">

## What stays on the card

The history, the recipes with their keys and the saved results are plain text on the card, passwords and tokens too, and whoever has the card can read them.

| File | What it is |
| --- | --- |
| `/sushi/history/000123.txt` | One session: a line such as `sushi 1 from-base64 gunzip`, then the data as it came. The newest 200 stay |
| `/sushi/recipes.txt` | A recipe on each line: its name, a tab, the steps |
| `.new` beside one of them | Only after the power went while it was written. Sushi puts it in order the next time |

Data is kept once it has a step, was made by Sushi, came from a computer or was served. What you only type and clear is not. Backspace removes an entry of the history, and the last row removes all of it.

Without a card the history has only the last session, when it is shorter than 1,000 bytes. It moves to the card when there is one.

## Files

| File | What is in it |
| --- | --- |
| `ops.h` | What the operations are and give. They know nothing of screens |
| `app.c` | The screens for typing, the result and its steps, and the keys |
| `state.h`, `session.h` | What is remembered, and the history |
| `belt.h`, `files.h`, `lists.h` | The operations to choose from, the card, the history and the recipes |
| `serve.h`, `typing.h` | The code, the files, and the keyboard |
| `look.h`, `words.h` | Everything that is drawn more than once, and names in the owner's language |

`make build/host/app_sushi && build/host/app_sushi` runs the tests.
