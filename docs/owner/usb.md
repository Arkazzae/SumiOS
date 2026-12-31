# USB

[Po polsku](../pl/usb.md)

Three things go over the USB cable. They replace the serial port while they run.

## USB drive

The computer gets the memory card as a disk. This has run on a real Cardputer with a Mac. Windows and Linux have not been tried.

<img src="../../tests/screens/drive-off-en.png" width="240" alt="The card as a USB drive, before Enter">

1. Open **Settings → USB drive** and press `Enter`.
2. Connect a USB data cable. A Mac can take half a minute to show the disk.
3. When you are done, eject the disk on the computer. The card comes back to the Cardputer.

The computer sees every file on the card, also accounts and keys. Pulling the cable while something is being written can damage files.

## Files from a browser

The USB Portal shows the card in a browser on the connected computer. It has run on a Mac and on Debian Linux, not on Windows yet. The connection is not encrypted: use your own computer.

1. Open **Settings → Portal → USB Portal**.
2. On the computer open `http://192.168.77.1`.
3. Type the six digits under **Pairing code** on the Cardputer.

<img src="../../tests/screens/device-portal-en.png" width="240" alt="The rows of the Portal in Settings">

You can use **Files**, **Notes**, **Paint**, **Terminal** and **Settings**, and install, update and remove apps under **Store**, through the computer's internet. Opening the page also sets the clock of the Cardputer, if it has no time or a wrong one. After three wrong codes you have to wait 30 seconds, then longer each time.

`G0` leaves the Portal running while you use the Cardputer. The same row shows its page and the code again, and `Esc` there ends every session. While it runs, large apps, music, the USB drive, the USB keyboard and updates from the card do not start. While an app is open on the Cardputer, the page cannot install or remove apps or change accounts.

The black tile in the dock opens the [live screen](../portal.md#live-screen): you see the Cardputer in the browser and can control it from the computer's keyboard. Codes and passwords do not show there.

The same pages also work [over Wi-Fi](wifi.md#files-over-wi-fi), without a cable.

## Keyboard and mouse

Open the app Keyboard and Mouse and press `Ctrl` + `U`: the computer sees a keyboard and a mouse. `Tab` changes between typing, mouse, slides and shortcuts. It has run only against a simulated computer.

## One file over the serial port

**Settings → Portal → One file from a script** waits for one, without a network driver: [file transfer](../../targets/s3/transfer.md).
