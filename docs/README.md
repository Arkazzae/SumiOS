# Documentation

## Write an app

You need a computer, no device. Knowing C is enough.

| Page | After it you can |
| --- | --- |
| [Your first app](first-app.md) | Write an app, run it in the simulator and make a package for the device |

One task at a time:

| Guide | After it you can |
| --- | --- |
| [Draw and animate](guides/draw-and-animate.md) | Move things smoothly and draw only what changed |
| [Keys and typing](guides/keys-and-typing.md) | Handle held keys and Esc, and edit a line of text |
| [Save data](guides/save-data.md) | Keep settings and scores, also across updates of your app, and use more memory in a [large game](guides/save-data.md#a-large-game) |
| [Files on the card](guides/files.md) | Read, list and safely save files |
| [Sound](guides/sound.md) | Beep, and play music that goes on after the app closes |
| [Get something from the internet](guides/internet.md) | Ask a web service over HTTPS, with an account if it needs one |
| [Cards and reminders](guides/cards-and-reminders.md) | Show a timer on the home screen and ring at the end |
| [Texts in more languages](guides/languages.md) | Translate the app, with plural forms |
| [Icon and cover](guides/icon-and-cover.md) | Give the app its icon and a game its cover |
| [Test an app](guides/test-an-app.md) | Find mistakes in a debugger and compare screens in a test |
| [A window in the Portal](portal.md#write-a-window) | Show the app's data in a browser |

Look something up:

- [Reference](reference/README.md): every function, type and constant
- [app.json](reference/app-json.md), [limits](reference/limits.md), [C library](reference/c-library.md)
- [Build errors](reference/build-errors.md): what a message means and what to do

[Design](design.md) says how the system looks, if you want your app to match. [Apps and sources](apps.md) explains packages, the store and what an app is trusted with.

## Use a Cardputer

The [guide for owners](owner/README.md), also [in Polish](pl/README.md): install, keys, apps, Wi-Fi, updates, and what the messages mean.

More about one thing:

- [Portal](portal.md): see the screen and files of the device in a browser. [Over USB](portal-usb.md) it needs an experimental build
- [Apps on the card](apps.md#apps-on-the-card): install an app without the store
- [Chat](apps.md#chat): set up a provider for the Chat app
- [Development bundle](aplikacje.md), in Polish: 13 newer apps, their accounts and keys

## Change SumiOS

Start with [Contributing](../CONTRIBUTING.md).

| Page | What it explains |
| --- | --- |
| [Architecture](architecture.md) | Boot, memory, how apps run from flash, what happens after a crash |
| [Rendering](rendering.md) | How frames reach the panel without tearing, and what each step costs |
| [Audio](audio.md) | The MP3 decoder and the player |
| [Hardware](hardware.md) | Pins, registers and measurements of the Cardputer ADV |
| [Native build](../targets/s3/README.md) | The port without ESP-IDF |
| [Versions and updates](versioning.md) | The interface number, update files and signatures |
| [Translating](translating.md) | The format of the text files and how to add a language |
| [Making a release](releasing.md) | The steps for maintainers |
| [Development plan](roadmap.md) | What is open, and what has to be checked on a device |
