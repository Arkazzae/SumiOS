# Sumi Browser

A small browser for the Cardputer ADV. It shows the text of a page with its headings, lists and links, and its pictures in their places. Install it on microSD, connect Wi-Fi and allow it to read HTTPS sites and to send forms and cookies when SumiOS asks. One question names both. It needs a system build that understands [web access](../../docs/reference/http.md). Older systems will deny requests.

| Start | A page | Results |
| --- | --- | --- |
| ![The address field over tiles of sites](pictures/home-en.png) | ![A page with a picture and its caption](pictures/page-en.png) | ![Search results](pictures/results-en.png) |

| A form | In the colours of a site | Before it goes to another site | Cookies |
| --- | --- | --- | --- |
| ![A form with a name, a list, a ticked box and a button](pictures/form-en.png) | ![A dark form to sign in, with a password as dots](pictures/form-night.png) | ![A question with the host that the form goes to](pictures/ask-en.png) | ![Keep or forget the cookies of a site](pictures/cookies-en.png) |

Type a domain such as `example.org` or an HTTPS URL, then press Enter. Plain HTTP addresses and links get one HTTPS attempt. A phrase or a single word goes to [Mwmbl](https://mwmbl.org). The sign in the field says which of the two it is going to be: a globe opens the address, a magnifying glass searches. The browser sends the query when you press Enter. Choosing a result opens the destination directly.

| Key | Action |
| --- | --- |
| Tab or the arrows on the start screen | Cycle through bookmarks and suggested sites. Shift+Tab goes backwards |
| Enter | Open the address, search, follow the selected link, fill in the selected field, press the selected button, or show the selected picture on the whole screen |
| Up / Down | Go to the link above or below. Scroll by a line when the screen has none that way |
| Left / Right | Move by a screen. Space advances too |
| Tab on a page | Go to the next link or field, also on the next screen. Shift+Tab goes backwards. The bar at the top shows the destination |
| L / N | Select the current URL or start with an empty address bar. Right moves to the end of a selection |
| B | Save or remove a bookmark. A page that is saved has a star at the top, and its title goes on a tile |
| C | Change between the colours of the site and the plain look. The choice is kept. The key shows at the top of a page that has a style |
| K, or Ctrl+K on the start screen | Keep or forget cookies |
| J | Run the scripts of the page, see [Scripts](#scripts). Pressed again while they load, it stops |
| R | Reload the page. After a form it asks before it sends the form again |
| Esc | Cancel loading, return to the last page or leave an empty start screen |

A page may redirect up to five times. Each destination passes through the system's HTTPS checks. The browser requests one resource at a time.

## Colours

A page with a style is shown in the colours of its site: text, background, bold and small words, alignment, lists in one line and what the site hides. The page opens first and its style sheets follow while you read, up to four of them with 192 KB each. They come from the addresses the page names, over HTTPS like the page itself. Then the page changes its look at the place where you are, and pictures that are there stay. Colours that would be hard to read are made darker or lighter.

Rules that depend on the width of a screen, a dark mode or print are left out, and so are fonts, columns and pictures in the background. In the plain look no style sheet is requested.

## Scripts

A page that is empty without its scripts runs them by itself. On any other page press J. The lower edge shows how many of them are there. When all have come, Wi-Fi goes off, because the scripts need its memory. They run for up to half a minute, and then the page is there as they left it. Esc stops them and shows the page as it came. A page that does not fit in that memory, such as a long article, also stays as it came, and the browser says that the scripts do not work here. A script that fails ends only itself, and the others go on.

Scripts run once, when the page opens. After that the page is like any other: links and forms work, and a button that only a script knows does nothing.

- **What they can do.** Change the text and the form of the page. They get the clock, the zone and the address of the page. Timers work, without waiting for them.
- **Data.** A script can load data with `fetch` or `XMLHttpRequest`, up to 768 KB at a time. There is no network while scripts run, so the browser notes what they ask for, fetches it and runs the scripts again from their start. They can do that twice, and what they ask for after that fails. An address counts as one of the 24 scripts. Only the site of the page gets its cookies with such a request. Any other site is asked without them, and the script may read the answer even if that site would forbid it in a browser on a computer.
- **What they cannot do.** Send data, other than in an address. They cannot read or set cookies, save anything, open another page or send a form.
- **What they do not know.** `import`, `with`, `Proxy` and typed arrays. Pages made with React, Preact, jQuery, AngularJS or Backbone can start, and those with Vue 3 or Svelte 5 cannot.
- **What comes.** Up to 24 scripts with 768 KB each and about 2 MB together. They come over HTTPS like the page, and only those from its own site get its cookies. Scripts of the large services for statistics and ads stay away, as they would do nothing here but take time. While the browser is open they are in a temporary file on the card and in flash, as far as it is free. One that finds no room there is left out, and the page runs without it. So with fewer apps on the device larger pages work.

[How the machine works](js_engine.md), with what it knows of the language.

## Forms

Fields are part of the page. Go to one with the keys that find links and press Enter.

| Key in a field | Action |
| --- | --- |
| Enter or Tab | Done, go to the next field. Shift+Tab goes back. In a field of several lines Enter starts a line, and Tab or Ctrl+Enter is done |
| Ctrl+S | Show or hide the password |
| Esc | Leave the field as it was. In a field of several lines what you typed stays |

Text, search, e-mail, number, address, password and hidden fields work, and so do boxes, choices, lists, comments and buttons, with the values that the page gives them. Forms go out as GET or POST in the plain encoding of the web. A form that sends files says so and is not sent. A form that only works together with the scripts of its page does not work here, as they are over when you fill it in. The browser does not check what a page demands of a field: the site answers that.

- **Where it goes.** When the form leads to another host than the page, the browser shows that host and waits for Enter. It asks the same way before it sends a form again, after R or when the site passes it on with status 307 or 308. Esc never sends anything.
- **Passwords.** They are drawn as dots and stay in memory until the site has answered, or until you leave the page. They are never saved, and a password that a page fills in by itself is dropped. After a sign-in R asks you to fill in the form again. A form that would put a password into the address is refused, because addresses stay in the history and in the logs of servers.
- **Everything else you type** stays in memory too, for the last page that you filled in. It is not written to the card. A form sent as GET becomes part of the address, like a search.
- **Colours.** Fields and buttons take those of the site and stay readable on any background. When a style sheet arrives late or you press C, what you typed stays. Fields that the style of a site hides go out as they came. C shows them.

Limits: 96 fields in a form, about 500 bytes in a field, 256 lines in a list, 1,024 bytes of what you typed on a page, and about 3 KB for an encoded form together with its address and cookies. A longer form is not sent at all. Fields that stand outside their form and name it with `form=` are left out of it.

## Cookies

Cookies last until you close the browser. Press K on a page to keep those of its site, for example to stay signed in. Then they last as long as the site says, and at most 30 days when it does not say. The same screen forgets one site or all of them. Ctrl+K on the start screen forgets all.

Kept cookies are in the storage of the device, never on the card, so the card in another computer does not show them. That storage is not encrypted: someone who takes the device apart or reads its flash over USB can find them. Do not keep a site that matters to you more than that.

Pictures and style sheets from the same site as the page get the cookies that fit their address, those from any other site get none, also after a redirect, and only pages can set new ones.

There is room for 1,536 bytes of cookies, 1,024 of them kept. When it is full, the oldest of sites that you do not keep go first. A cookie of more than 1,000 bytes is refused, and so is one for a suffix that strangers share, such as `co.uk` or `github.io`. The browser has no full list of such suffixes. When it cannot tell, a cookie goes only to the host that set it.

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

The browser reads UTF-8 HTML and shows plain text and JSON as they are. It skips embedded frames. To sites it introduces itself as `SumiBrowser`. Some pages are built by their scripts and have almost no text of their own. Until their [scripts](#scripts) have run, and when they do not work here, the browser shows the title, the description or the article that the page gives to search engines, with a note that it needs JavaScript. A site may still return an empty page or refuse this browser. Each response can be up to 2 MiB. Pages and style sheets come compressed when the site offers it. The browser unpacks at most 2 MiB of a page and leaves out the rest. The reader keeps up to 8,192 text lines and 28 KiB of link addresses per page. Long pages may be shortened.

Up to three pages, including the current one, stay in temporary files on microSD. Back works offline, with the pictures that have loaded. Closing the app releases those files. Six bookmarks can persist in device storage, including query strings in saved addresses. Remove a bookmark with B on the page. Revoke HTTPS permission in Settings or in the USB Portal.
