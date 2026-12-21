# app.json

Describes an app to the package builder and the store. It lies next to `app.c`. The simulator uses only the `id`, and the name of the folder while there is no `app.json`.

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
| `names` | no | The name in other languages by two-letter code, each 1 to 31 bytes. A language without one shows `name` |
| `icon` | no | An SVG in the app's folder or in [`brand/icons`](../../brand/icons). The rules are in [Icon and cover](../guides/icon-and-cover.md) |
| `group` | no | `none`, or `games` to put the app with the games |
| `cover` | no | A PNG of 240 × 135 pixels for the Games screen, see [Icon and cover](../guides/icon-and-cover.md#a-games-cover) |
| `portal` | no | The app's [window in the Portal](../portal.md#write-a-window) |

The names and the icon together take less than 4 KB. A key the builder does not know is ignored, so check the spelling when one seems to have no effect.
