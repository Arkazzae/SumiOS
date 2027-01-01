# Sumi Browser

A small browser for the Cardputer ADV. It shows the text of a page with its headings, lists and links, and opens pictures one at a time. Install it on microSD, connect Wi-Fi and allow access to HTTPS sites when SumiOS asks. It needs a system build that understands [web access](../../docs/reference/http.md). Older systems will deny requests.

| Start | A page | Results |
| --- | --- | --- |
| ![The address field over tiles of sites](pictures/home-en.png) | ![A page with a selected link](pictures/page-en.png) | ![Search results](pictures/results-en.png) |

Type a domain such as `example.org` or an HTTPS URL, then press Enter. Plain HTTP addresses and links get one HTTPS attempt. A phrase or a single word goes to [Mwmbl](https://mwmbl.org). The sign in the field says which of the two it is going to be: a globe opens the address, a magnifying glass searches. The browser sends the query when you press Enter. Choosing a result opens the destination directly.

| Key | Action |
| --- | --- |
| Tab or the arrows on the start screen | Cycle through bookmarks and suggested sites. Shift+Tab goes backwards |
| Enter | Open the address, search, or follow the selected link |
| Up / Down | Go to the link above or below. Scroll by a line when the screen has none that way |
| Left / Right | Move by a screen. Space advances too |
| Tab on a page | Go to the next link, also on the next screen. Shift+Tab goes backwards. The bar at the top shows the destination |
| L / N | Select the current URL or start with an empty address bar. Right moves to the end of a selection |
| B | Save or remove a bookmark. A page that is saved has a star at the top, and its title goes on a tile |
| R | Reload the page |
| Esc | Cancel loading, return to the last page or leave an empty start screen |

A page may redirect up to five times. Each destination passes through the system's HTTPS checks. The browser requests one resource at a time. Select an image link and press Enter to open a JPEG or PNG, up to 120 by 112 pixels on the screen. An image marked as decoration is left out. This uses the [Reader](../reader) decoders and their limits on size and encoding.

The browser reads UTF-8 HTML and plain text. It skips scripting, styles and embedded frames. It has no forms, cookies or sign-in. To sites it introduces itself as `SumiBrowser`. A site may return an empty page or refuse this browser. Each response can be up to 2 MiB. The reader keeps up to 8,192 text lines and 28 KiB of link addresses per page. Long pages may be shortened.

Up to three pages, including the current one, stay in temporary files on microSD. Back works offline. Closing the app releases those files. Six bookmarks can persist in device storage, including query strings in saved addresses. Remove a bookmark with B on the page. Revoke HTTPS permission in Settings or in the USB Portal.
