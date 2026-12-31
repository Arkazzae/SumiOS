# Sumi Browser

A small text browser for the Cardputer ADV. Install it on microSD, connect Wi-Fi and allow access to HTTPS sites when SumiOS asks. It needs a system build that understands [web access](../../docs/reference/http.md). Older systems will deny requests.

![Address bar](pictures/home.png) ![Reading a page](pictures/article.png)

Type a domain such as `example.org` or an HTTPS URL, then press Enter. Plain HTTP addresses and links get one HTTPS attempt. A phrase or a single word goes to [Mwmbl](https://mwmbl.org). The browser sends the query when you press Enter. Choosing a result opens the destination directly.

| Key | Action |
| --- | --- |
| Tab on the start screen | Cycle through bookmarks and suggested sites. Shift+Tab goes backwards |
| Enter | Open the address, search, or follow the selected link |
| Up / Down | Move by a line |
| Left / Right | Move by a screen. Space advances too |
| Tab on a page | Move to a link or the next screen. Check the destination in the bottom bar |
| L / N | Select the current URL or start with an empty address bar. Right moves to the end of a selection |
| B | Save or remove a bookmark. A gold marker appears at the top |
| R | Reload the page |
| Esc | Cancel loading, return to the last page or leave an empty start screen |

A page may redirect up to five times. Each destination passes through the system's HTTPS checks. The browser requests one resource at a time. Select an image link and press Enter to try a small JPEG or PNG preview. This uses the [Reader](../reader) decoders and their limits on size and encoding.

The browser reads UTF-8 HTML and plain text. It skips scripting, styles and embedded frames. It has no forms, cookies or sign-in. A site may return an empty page or refuse this browser. Each response can be up to 2 MiB. The reader keeps up to 8,192 text lines and 28 KiB of link addresses per page. Long pages may be shortened.

Up to three pages, including the current one, stay in temporary files on microSD. Back works offline. Closing the app releases those files. Six bookmarks can persist in device storage, including query strings in saved addresses. Remove a bookmark with B on the page. Revoke HTTPS permission in Settings or in the USB Portal.
