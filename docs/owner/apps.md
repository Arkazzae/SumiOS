# Apps and the card

[Po polsku](../pl/apps.md)

## Prepare the card

SumiOS works without a card. Notes, drawings, books, calendars and new apps need one.

1. Format a microSD card as FAT32 on a computer. This erases the card. Cards over 32 GB usually come as exFAT, which SumiOS does not read.
2. Put it in. Open **Settings → This device**. The row **Memory card** shows the free space.

If the row says **No card** with a card in, the format is the usual reason.

## Install from the store

The store needs [Wi-Fi](wifi-and-portal.md#connect-to-wi-fi). It is the tile **Store** near the end of the launcher.

1. Pick an app and press `Enter`.
2. Choose **Install on microSD**, or **Install to flash** when there is no card. Flash is the memory inside the Cardputer.
3. Choose **Open**.

Apps with a newer version say **New version**. With two or more of them, **Update all** is at the top. An update stays where the app was.

The store has the apps of the SumiOS project only.

## Install from a file

This way needs no Wi-Fi.

1. Make a folder `apps` in the root of the card.
2. Copy the `.app` file straight into it. Subfolders are not read.
3. Put the card in and open the launcher. The app can take a minute to appear.

The first time, the device copies the app to flash and shows **Copying from the card…**. After that it opens at once, also without the card. A newer file on the card replaces the copy the next time you open the app.

An app can read and change everything on the device and the card, including saved passwords. Copy only files from people you trust.

> Next release: only the project's own apps open. Others show **Not from an official source**.

## Remove an app

| Where it came from | How to remove it |
| --- | --- |
| The store | **Store**, the app, **Remove** |
| A file you copied | Delete the file from `apps`. The store cannot do it and shows **File on microSD** |

What the app saved stays in both cases.

A deleted file can leave its copy in flash, and the app still opens. If it is one of the project's apps, **Remove** in the store now works for the copy. The copy of any other app stays until you [install SumiOS again](README.md#install).

## When flash is full

There is room for 2.75 MB of apps. When it runs out, the app opened longest ago makes room, if its file is still on the card. It is copied again when you next open it. Apps that are only in flash are never removed for you.

If nothing can make room, you see **No room for …**. Remove an app in the store.

## Take the card out

Leave an app that is saving to the card first.

- Apps you opened before still open. The others say **… needs the card**.
- Notes, drawings and books come back with the card.
- Settings and Wi-Fi networks are in the device, not on the card.
