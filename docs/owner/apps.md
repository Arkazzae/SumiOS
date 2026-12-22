# Apps and the card

[Po polsku](../pl/apps.md)

## Prepare the card

SumiOS works without a card. Notes, drawings, books, calendars, music and new apps need one.

1. Format a microSD card as FAT32 on a computer. This erases the card. Cards over 32 GB usually come as exFAT, which SumiOS does not read.
2. Put it in. Open **Settings → This device**. The row **Memory card** shows the free space.

If the row says **No card** with a card in, the format is the usual reason.

## The apps you get

The installer brings every app of the project. The Store of the [USB Portal](usb.md#files-from-a-browser) will bring newer ones once there is a signed list of them. None is published yet.

Weather, News, Nami, Chat, Mail, FTP, GitHub, Docker, SSH, VPN and the radio's streams need a network, so they open but get nothing.

## Add an app from the card

The device opens only the project's own packages. Any other one is listed and says **Not from an official source**.

1. Take the package from [`store`](../../store) in the repository, with the version in the [table](../../apps/README.md#published-versions). For a system you built yourself, `make s3-apps` puts them in `build/s3/boot/apps`.
2. Make a folder `apps` in the root of the card and copy the `.app` file straight into it. Subfolders are not read.
3. Put the card in and open the launcher. The app can take a minute to appear.

The first time, the device copies the app to flash. After that it opens at once, also without the card.

## Remove an app

Delete the file from `apps` on the card. A copy in flash stays and still opens: the [USB Portal](usb.md#files-from-a-browser) can remove it under **Store**, and takes the file from the card with it.

What the app saved stays.

## When flash is full

There is room for 2.75 MB of apps. When it runs out, the app opened longest ago makes room, if its file is still on the card. It is copied again when you next open it. Apps that are only in flash are never removed for you.

## Take the card out

Leave an app that is saving to the card first.

- Apps you opened before still open. The others say **Needs the microSD card**.
- Notes, drawings and books come back with the card.
- Settings are in the device, not on the card.
