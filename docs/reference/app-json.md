# app.json

Describes an app to the package builder and the store. It lies next to `app.c`. The simulator uses the `id` and `network`, and the name of the folder while there is no `app.json`.

```json
{
  "id": "fishing",
  "name": "Fishing",
  "names": {"pl": "Wędkowanie"},
  "version": "1.1.0",
  "summary": "Cast by swinging the device, strike at the bite, wind in by leaning",
  "icon": "icon.svg",
  "group": "games",
  "cover": "cover.png"
}
```

| Key | Required | Value |
| --- | --- | --- |
| `id` | yes | 1 to 15 of `a-z`, `0-9` and `-`. The table in `app.c` is `app_` and the id, with `_` for `-`. Saved values belong to the id, so never change it |
| `name` | yes | In English, 1 to 31 bytes, in characters the [fonts](gfx-text.md) have |
| `version` | yes | Three numbers, `1.2.0`, at most 15 bytes. A suffix such as `1.2.0-beta.1` comes before `1.2.0`. The store offers an update only for a higher version |
| `summary` | for the store | One line, at most 127 bytes |
| `author` | no | Who made the app, 1 to 31 bytes in characters the fonts have. The Store shows it on the app's page. An app without it is one of the project's own and shows **Official**, so `Official`, its translations, `SumiOS` and `Arkazzae` are refused |
| `names` | no | The name in other languages by two-letter code, each 1 to 31 bytes. A language without one shows `name` |
| `icon` | no | An SVG in the app's folder or in [`brand/icons`](../../brand/icons). The rules are in [Icon and cover](../guides/icon-and-cover.md) |
| `group` | no | `none`, `games` for native games or `emulators` for console emulators |
| `category` | for the store | The shelf of the Store the app is on: `games`, `emulators`, `sound`, `daily`, `knowledge`, `media`, `servers` or `tools`. A game or an emulator has it from its `group`. It changes without a new `version` |
| `cover` | no | A PNG of 240 × 135 pixels for the Games or Emulators screen, see [Icon and cover](../guides/icon-and-cover.md#a-games-cover) |
| `portal` | no | The app's [window in the Portal](../portal.md#write-a-window) |
| `network` | no | The hosts the app asks with [`os_http`](http.md#os_http), see [below](#network) |
| `opens` | no | The endings of the files the app opens for other apps, see [below](#opens) |

The names, the icon and `opens` together take less than 4 KB. A key the builder does not know is ignored, so check the spelling when one seems to have no effect.

## network

Choose one form of [network access](http.md) for the app.

A browser can declare `"network": {"web": true}`. Even an official app must ask the owner before it can read any HTTPS site. This form allows only GET and HEAD with no account, body or extra headers. See [redirects](http.md#redirects) for how a browser learns the destination.

`"network": {"web": true, "send": true}` also lets it [send forms and cookies](http.md#sending). The owner reads that as a line of its own in the question. Agreeing to `web` never covers `send`: an app that adds the word has to ask again. There are no other keys beside these two, and both can only be `true`. A system that does not know `send` refuses every request of the app.

For a service with known hosts, list each host below. The system checks the name and port on every request. Wildcards are invalid in this list.

```json
{
  "network": {
    "hosts": ["api.example.com", "{server}"],
    "account": "server user? token*",
    "auth": {
      "header": "Authorization",
      "value": "Bearer {token}",
      "hosts": ["{server}"]
    }
  }
}
```

| Key | Required | Value |
| --- | --- | --- |
| `hosts` | yes | 1 to 8 names in lower case, in full, such as `api.example.com`. A port other than 443 goes behind it: `api.example.com:8443`. No `https://`, no path, no `*` and no IP address. `{server}` is the host in the field `server`, which the owner types, with a port if it has one |
| `account` | no | Up to 8 fields the owner fills in, with a space between them. A name has 1 to 15 of `a-z` |
| `auth` | no | One header that the system adds to a request with `OS_HTTP_ACCOUNT` |

A mark behind a field says what it is:

| Field | Meaning |
| --- | --- |
| `server` | Text the owner has to type, at most 256 bytes |
| `user?` | It may stay empty |
| `all!` | Yes or no |
| `token*` | A secret, which the app never gets. `password` and `token` are always secrets |

`name`, `keep` and `stored` cannot be fields. `{server}` in `hosts` cannot be a secret or a yes or no.

| Key of `auth` | Required | Value |
| --- | --- | --- |
| `header` | yes | The name, such as `Authorization` or `X-Api-Key` |
| `value` | yes | The text, with at least one field in it: `Bearer {token}`. For a user and a password as HTTP Basic, `Basic {user,password:basic}`. The header and the value together have at most 192 bytes |
| `hosts` | no | The ones of `hosts` that get the header. Without it all do |

The builder puts this into the package, and the device believes only the package. Unlike elsewhere in `app.json`, a key under `network` that the builder does not know is an error. Changing anything here in an update makes the system ask the owner again. What was typed stays for the fields that are still there.

## opens

```json
{
  "opens": ["epub", "txt"]
}
```

1 to 8 endings of file names, each 1 to 4 of `a-z` and `0-9`, without the dot. When the owner chooses such a file in another app, for example in Files, that app can [hand it over](files.md#os_open_with), and yours asks for it with [`os_opened`](files.md#os_opened). An app that never asks starts as always, so name only what `app.c` really opens. A capital letter in the name of a file makes no difference: `BOOK.EPUB` ends in `epub`.
