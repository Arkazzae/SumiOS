# Web Search

Search the web over Wi-Fi and open a result on your phone.

<img src="pictures/recent-en.png" width="240" alt="A lighthouse whose light falls on the search field, with the last questions below"> <img src="pictures/results-en.png" width="240" alt="Results, with a summary from Wikipedia on top"> <img src="pictures/result-en.png" width="240" alt="One result with a code of its address">

| Key | Question | Results | One result |
| --- | --- | --- | --- |
| Letters | Type a question | Change the question | |
| Up, down (with `Fn` in Question) | The last questions | Choose a result | Scroll the text |
| Enter | Search | Open it | The code on the whole screen |
| Backspace | Delete a letter, or the chosen question | Change the question | |
| Esc | Clear the field, then close | Back to the question | Back to the results |

Esc or a letter also stops a search.

The device does not open web pages. A result has its title, its site, a description and a QR code of its address, so you can read the page on a phone. An address over 367 bytes does not fit in a code, and the app shows it as text. The code of an address over 192 bytes is too large to stand beside the text, so it is only on the whole screen, after `Enter`.

## Where the results come from

The list has up to ten results of [Mwmbl](https://mwmbl.org), an open search engine. It finds names and topics better than whole sentences. A result is left out when the app cannot show exactly which site its code opens. Of a long site name you see the end. Pages that only say the site did not let Mwmbl in, such as "Access denied", are left out too.

Above it is the beginning of the Wikipedia article with the question as its title, when there is one. It is in Polish or Russian when the device is, and in English otherwise. The text is by the authors of Wikipedia under [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).

Characters that the fonts of the device do not have are written in another way or left out as `…`.

## What is sent, and when

Nothing while you type. After `Enter` the question goes to `api.mwmbl.org`, and then to `es.wikipedia.org`, `fr.wikipedia.org`, `pl.wikipedia.org`, `ru.wikipedia.org` or `en.wikipedia.org`. No one else is asked, and nothing is asked again until you press `Enter`.

The last eight questions stay on the device. To remove one, choose it in the empty field with `Fn` and the arrows and press `Backspace`.
