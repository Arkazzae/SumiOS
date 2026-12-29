# Wikipedia

Search Wikipedia over Wi-Fi, read, and keep what you have read on the card.

<img src="pictures/start.png" width="240" alt="The search field above a shelf of encyclopedia volumes"> <img src="pictures/results.png" width="240" alt="Articles that begin with the typed letters"> <img src="pictures/page.png" width="240" alt="A page of an article with a heading">

| Key | Search | Article | Contents |
| --- | --- | --- | --- |
| Letters | Type a topic | | |
| Up, down (with `Fn` in Search) | Choose an article | Turn the page | Choose a section |
| Enter | Open it. In an empty field a random article | Contents | Go there |
| Tab | The next language | | Back to the page |
| Space | | The next page | |
| Esc | Clear the field, then close | Back to the results | Back to the page |

The languages are English, Polish, German, French, Spanish, Italian, Ukrainian and Russian. The first time it is the one of the device, or English.

Case, accents and small typing errors do not matter: `lodz` finds Łódź. When no title fits, the app searches the text of the articles.

The blue line under a page shows how far you are, and its gaps are where the main sections begin.

## On the card

An article that has arrived whole stays in `/wiki/en/Its title.txt`, with a folder for each language. These are plain UTF-8 files, so you can read them on a computer too, and delete them in Files. The search field lists the 24 newest while it is empty, and finds them as you type, also without Wi-Fi.

Opening an article from the results downloads it again and replaces the copy. When that fails, the copy opens.

Without a card, or when it is full, a long article ends after about 24 KB. The torn page there says why, and Enter loads the article again once there is a card with room. It is the same when the connection breaks off.

## Your own articles

`python3 tools/wiki.py articles local.swk` makes one file of a folder with UTF-8 `Title.txt` files, or of a WikiExtractor JSONL file with `title`, `text` and optionally `url`. Long articles are split into parts. Copy the result to `/wiki`. The app searches the first four `.swk` files there by the beginning of the title.

## What is sent, and when

The app asks `en.wikipedia.org`, or the same address with another language, and no one else.

- About half a second after you stop typing, what is in the field.
- When you open an article, its number.

Articles come as text, without pictures, tables and links. Characters that the fonts of the device do not have are written in another way or left out as `…`. The text is by the authors of Wikipedia under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/). The last page of each article gives its address.
