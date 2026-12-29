# Bluetooth

[Po polsku](../pl/bluetooth.md)

Over Bluetooth the Cardputer is a keyboard and a mouse for a computer, a phone or a tablet, without a cable. It does not play sound over Bluetooth and does not take keyboards or headphones of its own.

The part that drives the radio is made by Espressif, the maker of the chip, and its source is closed. Pairing, the keys and everything above them are open.

## Pair a device

1. Open **Settings → Bluetooth** and turn **Bluetooth** on.
2. Choose **Pair a device**.
3. On the other device open its Bluetooth settings and pick Cardputer.
4. Type the six digits from the Cardputer there.

<img src="../../tests/screens/bluetooth-code-en.png" width="240" alt="The code to type on the other device">

The Cardputer remembers four devices. To remove one, pick it in **Settings → Bluetooth** and choose **Forget**, and remove Cardputer on the other device too.

## Type and point

Open the app Keyboard and Mouse. The paired device connects by itself, also after you [unlock](lock.md) the Cardputer. `Tab` changes between typing, mouse, slides and shortcuts. `Ctrl` + `U` changes to the [USB cable](usb.md#keyboard-and-mouse) and back.

## When it is on

Bluetooth sends only on the pairing page, while Keyboard and Mouse or Sushi uses Bluetooth, and for up to half a minute afterwards. With **Bluetooth** off in Settings it sends nothing.

Bluetooth and Wi-Fi take turns. "Wi-Fi is using the radio" means that an app still needs the network: close it and try again. While Bluetooth runs, apps get nothing over Wi-Fi.
