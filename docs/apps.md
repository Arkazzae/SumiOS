# Apps and sources

This is the plan. The package format is not final.

## Sources

A source is a GitHub repository with a file called `cardos.json` in its root. The official source is this repository, with the apps in [`apps/`](../apps/).

To add another one, open Store, choose Add source and type `owner/repository`. There is no server in between: the device reads the file straight from GitHub and downloads packages from the addresses in it.

```json
{
  "format": 1,
  "name": "Example apps",
  "apps": [
    {
      "id": "snake",
      "name": "Snake",
      "summary": "Eat, grow, do not bite yourself",
      "version": "1.2.0",
      "api": 1,
      "size": 48212,
      "sha256": "…",
      "url": "https://github.com/owner/repository/releases/download/snake-1.2.0/snake.app"
    }
  ]
}
```

- It is a plain file, not the GitHub API, whose limits are low for devices without an account.
- `api` is the number of the app interface it was built for, explained in [versioning.md](versioning.md).
- An app is identified by source and `id` together. Two sources can both have a `snake`, and an app is only ever updated from the source it came from.
- A repository template with a ready build makes the packages and this file, so an author only writes the app.

## Packages

A package is one `.app` file with the code, the launcher icon and the name. The code is ready to run from flash as it is, see [architecture.md](architecture.md#running-installed-apps). The store installs it over Wi-Fi. Copying it to the microSD card and opening it in Files does the same, so the store is never required.

The system checks the size and the checksum before it installs anything, and an interrupted download leaves the installed version alone.

## Trust

**An app has full access to the device.** It runs as native code and the chip has no practical way to fence it in, so it can read saved Wi-Fi passwords and everything on the card.

- Adding a source shows this warning once, with the name of the repository.
- The store always shows which source an app comes from.
- No source except the official one is added by default or suggested.
- The checksum proves that the file is the one the source published. It does not prove that the app is safe.
