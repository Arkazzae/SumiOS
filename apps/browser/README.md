# Sumi Browser

A small browser for the Cardputer ADV. It shows the text of a page with its headings, lists and links, and its pictures in their places. Install it on microSD, connect Wi-Fi and allow access to HTTPS sites when SumiOS asks. It needs a system build that understands [web access](../../docs/reference/http.md). Older systems will deny requests.

| Start | A page | Results |
| --- | --- | --- |
| ![The address field over tiles of sites](pictures/home-en.png) | ![A page with a picture and its caption](pictures/page-en.png) | ![Search results](pictures/results-en.png) |

Type a domain such as `example.org` or an HTTPS URL, then press Enter. Plain HTTP addresses and links get one HTTPS attempt. A phrase or a single word goes to [Mwmbl](https://mwmbl.org). The sign in the field says which of the two it is going to be: a globe opens the address, a magnifying glass searches. The browser sends the query when you press Enter. Choosing a result opens the destination directly.

| Key | Action |
| --- | --- |
| Tab or the arrows on the start screen | Cycle through bookmarks and suggested sites. Shift+Tab goes backwards |
| Enter | Open the address, search, follow the selected link, or show the selected picture on the whole screen |
| Up / Down | Go to the link above or below. Scroll by a line when the screen has none that way |
| Left / Right | Move by a screen. Space advances too |
| Tab on a page | Go to the next link, also on the next screen. Shift+Tab goes backwards. The bar at the top shows the destination |
| L / N | Select the current URL or start with an empty address bar. Right moves to the end of a selection |
| B | Save or remove a bookmark. A page that is saved has a star at the top, and its title goes on a tile |
| C | Change between the colours of the site and the plain look. The choice is kept. The key shows at the top of a page that has a style |
| R | Reload the page |
| Esc | Cancel loading, return to the last page or leave an empty start screen |

A page may redirect up to five times. Each destination passes through the system's HTTPS checks. The browser requests one resource at a time.

## Colours

A page with a style is shown in the colours of its site: text, background, bold and small words, alignment, lists in one line and what the site hides. The page opens first and its style sheets follow while you read, up to four of them with 192 KB each. They come from the addresses the page names, over HTTPS like the page itself. Then the page changes its look at the place where you are, and pictures that are there stay. Colours that would be hard to read are made darker or lighter.

Rules that depend on the width of a screen, a dark mode or print are left out, and so are fonts, columns and pictures in the background. A page that is built by its scripts stays plain. In the plain look no style sheet is requested.

## Pictures

The text comes first. Then the pictures load one after the other, those on the screen before the ones up to four screens below. Each has its room from the start, so the text does not move. Keys work the whole time, and leaving the page stops the loading. A grey box with a grey sign is a picture on its way. With a blue sign it did not load, and Enter tries to open it alone.

- JPEG, also progressive, and PNG without interlacing. When a page offers several versions, the browser takes the smallest one that is at least 240 pixels wide in a format it can read. A WebP, AVIF, GIF or SVG picture shows as a line with its description.
- A page gets room for 24 pictures, 12 of them in front of its main text. The others are links. One picture may have 400 KB and all pictures of a page 1 MB. Opened alone, a picture may have 2 MB.
- Of most progressive photos only the first part is fetched, because the screen shows no more.
- Pictures with an empty description, smaller than 32 pixels or hidden from screen readers only decorate, so they are left out. In menus the description stands for the picture.
- The caption goes beside a narrow picture and below a wide one. A picture that is a link follows it on Enter.

On long pages such as those of Wikipedia the title and the first picture stand right above the text, where the page opens. What was between them comes before the title.

A bookmark shows the icon of its site when the page names one in PNG. The browser takes it while the page is open, never from the start screen, and keeps it in `/browser` on the card.

## Limits

The browser reads UTF-8 HTML and plain text. It skips scripting and embedded frames. It has no forms, cookies or sign-in. To sites it introduces itself as `SumiBrowser`. Some pages are built by their scripts and have almost no text of their own. For these the browser shows the title, the description or the article that the page gives to search engines, with a note that it needs JavaScript. A site may still return an empty page or refuse this browser. Each response can be up to 2 MiB. Pages and style sheets come compressed when the site offers it. The browser unpacks at most 2 MiB of a page and leaves out the rest. The reader keeps up to 8,192 text lines and 28 KiB of link addresses per page. Long pages may be shortened.

Up to three pages, including the current one, stay in temporary files on microSD. Back works offline, with the pictures that have loaded. Closing the app releases those files. Six bookmarks can persist in device storage, including query strings in saved addresses. Remove a bookmark with B on the page. Revoke HTTPS permission in Settings or in the USB Portal.
