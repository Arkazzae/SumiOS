# Wi-Fi

[Po polsku](../pl/wifi.md)

SumiOS joins 2.4 GHz networks that are open or use WPA2 or WPA3 with a password. It does not join 5 GHz networks, networks that ask for a user name, or the old WEP and WPA. A page that asks you to sign in, as in hotels, cannot be opened.

The Wi-Fi driver is made by Espressif, the maker of the chip, and its source is closed. That and the driver for [Bluetooth](bluetooth.md) are the only closed parts of SumiOS.

## Join a network

The first start asks for a network after the language. **Continue without Wi-Fi** skips it. Later:

1. Open **Settings → Wi-Fi → Add a network**.
2. Pick your network and press `Enter`. A lock marks one with a password. If it hides its name, choose **Other network** and type the name.
3. Type the password and press `Enter`.

<img src="../../tests/screens/wifi-add-en.png" width="240" alt="The networks nearby, with a lock and the strength of each">

The device remembers eight networks. A ninth takes the place of the one used longest ago. To remove one, pick it in **Settings → Wi-Fi** and choose **Forget**.

## When it is on

Wi-Fi turns on when an app needs it, and off about half a minute after the last one is done. So the first request takes a few seconds longer, and no icon at the top does not mean that something is wrong. An app that says there is no network tries again when you press its key.

To keep Wi-Fi off, open **Settings → Wi-Fi** and turn **Wi-Fi** off. The networks stay saved.

## From a computer

The [USB Portal](usb.md#files-from-a-browser) lists the saved networks under **Settings → Connections**. Add or forget one there without typing the password on the small keyboard.

## Files over Wi-Fi

The Portal shows the memory card in the browser of a computer or phone in the same network. It has not been tried from a phone yet.

1. Open **Settings → Portal → Wi-Fi Portal** and press `Enter`.
2. In the browser open the address on the screen, or read the QR code with a phone.
3. Type the six digits from the Cardputer.

<img src="../../tests/screens/device-portal-code-en.png" width="240" alt="The pairing code, the address and its QR code">

Others in the network could read what goes through it. They could also take over your session, watch the screen and change or delete files and settings until the Portal ends. So passwords, keys and the files in `/passwords` need the [cable](usb.md#files-from-a-browser), the [live screen](../portal.md#live-screen) takes no keys, and the Portal does not start in a network without a password. Use it only in a network whose users you trust.

`Esc` leaves the page and the Portal stays on: a small window beside the Wi-Fi icon shows it. Turn it off with the same switch. It also ends after ten minutes without use, after ten wrong codes, and when Wi-Fi goes. After a restart it is off. The [PIN](lock.md) does not end it: while the device is locked nobody new can pair, but a browser that is already paired keeps its access to the files. Turn the Portal off to sign every browser out. Large apps, music and the USB drive have to wait until it ends.

## The time

With **Settings → Time → Set automatically** on, the time comes from the internet after a join, once a day, for the city in **Time zone**. The clock goes on when Wi-Fi is off. **Sync now** asks for the time at once.

## Not there yet

System updates over Wi-Fi. They come [from the card](updates.md).
