# Translating

SumiOS speaks English, Polish and Russian. Adding a language is one file, and you can do it in the browser.

## Where the texts are

- The system: [`components/shell/text/`](../components/shell/text)
- The [built-in tools and the small carousel](../targets/s3/text) have their own dictionaries. Keep the carousel's labels (`timer`, `stopwatch`, `qr_codes`, `system`, `pad`) in ASCII, in English where the script is not Latin: the builds that run from memory use a subset of Inter 17.
- An app: `apps/<name>/text/`, when it has texts to translate.

Each folder holds one file per language, named by its two letter ISO 639-1 code: `en.json`, `pl.json`, `cs.json`. English is the reference. It has every text, and a translation follows it.

The format is i18next JSON v4, flat, which translation sites such as Weblate and Crowdin read and write. A file is one object of keys and texts, such as `{"language": "Čeština", "battery": "Baterie"}`.

### Web Portal

The [Portal dictionaries](../components/portal/text) support English, Polish and Russian. They use single braces such as `{name}`, ordered arrays for choices, and objects for plural forms. Keep every file complete. See [Translating the Portal](portal.md#translating-the-portal) for details. The instructions below apply to the system and apps.

## Adding a language in the browser

1. Open `en.json` on GitHub and copy it.
2. In the same folder, choose **Add file**, then **Create new file**, and name it after your language, such as `cs.json`.
3. Paste and translate the text after each colon. Keep the keys before it as they are. Put the name of the language in its own language under `language`.
4. Save it with **Commit changes** or **Propose changes**, and open a pull request.

The tests check the file and say exactly what is wrong. The build finds the new file, and only the greeting below may need one more step. A text that is missing or empty is shown in English, so a translation can be done in parts.

The first start and Settings offer every language that has a file. The first screen shows `hello` in large type. Its letters come from a font of their own, so a new greeting needs [`tools/font/make.py`](../tools/font/make.py) run once. The tests say when.

City names for the time zone are texts too, under keys that start with `city_`. Use the name people know in your language, such as `Warszawa`.

## Placeholders

`{{name}}` is replaced by a word, `{{name, number}}` by a number. Use the same names and kinds as English. Their order may change, and one may appear twice.

## Plural forms

A text that depends on a number has a form for each case, named with `_one`, `_few`, `_many` and so on, as in CLDR:

```json
{
  "songs_one": "{{count}} utwór",
  "songs_few": "{{count}} utwory",
  "songs_many": "{{count}} utworów"
}
```

`{{count}}` is the number. A form may leave it out, as in "One song". The tests say which forms your language needs and give numbers for each.

A number that can be a fraction is written `{{count, fraction}}`. A fraction takes the form `other`, so Polish has four forms there: `"hours_other": "{{count, fraction}} godziny"` is for "1,5 godziny". Languages in Latin script used in Europe are known, and Russian, Ukrainian and Belarusian. For another one the rule goes into `RULES` in [`tools/text/make.py`](../tools/text/make.py).

## What the checks say

[`tools/text/make.py`](../tools/text/make.py) turns the files into C during every build. It stops with the file, the key and what to do when:

- the file is not valid JSON, or a key is there twice,
- a value is not plain text on one line,
- a key is not in `en.json`, which is usually a typo,
- a placeholder is missing, unknown, or a number where English has a word,
- a plural text lacks a form the language needs,
- a character is not in the system's fonts.

## What is not automatic

- The fonts cover Latin script (Western and Central Europe, Turkish, Romanian and the Baltic languages) and the Cyrillic of Russian, Ukrainian, Belarusian, Bulgarian, Serbian and Macedonian. Greek and others need new fonts first.
- Search ignores case, also in Cyrillic, the marks of Polish letters and the dots of `ё`, so `zolty` finds `Żółty`. Marks of other languages have to be typed. The rule is in [`components/shell/src/find.c`](../components/shell/src/find.c).
