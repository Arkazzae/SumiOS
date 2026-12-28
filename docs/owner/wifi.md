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

## The time

With **Settings → Time → Set automatically** on, the time comes from the internet after a join, once a day, for the city in **Time zone**. The clock goes on when Wi-Fi is off. **Sync now** asks for the time at once.

## Not there yet

System updates and the Portal over Wi-Fi. The [USB Portal](usb.md#files-from-a-browser) works without Wi-Fi.
