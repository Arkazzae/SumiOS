# A PIN

[Po polsku](../pl/lock.md)

A PIN stops somebody who picks the Cardputer up. It does not encrypt anything: see [what it does not stop](#what-it-does-not-stop).

## Set one

1. Open **Settings → Screen lock → Set a PIN**.
2. Type 4 to 8 digits and press `Enter`, then the same ones again.

From then on the device locks at every start. **Lock** says when it does besides: **When it goes dark**, **1 min later**, **5 min later** or **Only at start**. `Fn` + `L` locks it at once.

It never locks in the middle of a recording, a transfer or an update, but as soon as that ends. `Fn` + `L` first ends a recording, as `G0` does.

**Change the PIN** and **Turn off the PIN** ask for the present one.

## Unlock

<img src="../../tests/screens/lock-clock-en.png" width="480" alt="The clock with a small lock beside the battery"> <img src="../../tests/screens/lock-typed-en.png" width="480" alt="Four white dots, one for each digit of the PIN">

Type the PIN, the first digit opens its screen, and press `Enter`. The app that was open is as it was. If it was typing on a computer, all keys went up there and the connection closed: Keyboard and Mouse connects again, and Sushi does not go on with its text by itself. Over Bluetooth, up to four characters can still reach the computer just after the screen locks, because the radio already has them.

| While it is locked | |
| --- | --- |
| Works | Music that plays, its volume with `Fn`, Wi-Fi, a USB drive the computer already has, browsers that are already paired |
| Does not | Every other key, pairing a new browser, the code of the Portal |

A timer that ends still rings. The screen then says the name of its app, and `Enter` turns it off. Other [notifications](keys.md#notifications) come without a sound, and the lock says only how many there are. Once it is open they are in the list.

## A wrong or forgotten PIN

After five wrong ones in a row you wait 30 seconds, and after each one more 1, 2, 5 and then 15 minutes. Turning the device off does not shorten the wait: it begins anew.

Nobody can read a forgotten PIN back. From the first wait on, `Tab` opens **Forgot it? Erase the device**. It asks twice and then does the same as **Settings → This device → Erase everything**:

| Goes | Stays |
| --- | --- |
| Settings, the PIN, Wi-Fi networks, paired Bluetooth devices, what apps saved in the device, the time played in games | The memory card with all its files, also the accounts of apps, which are kept there. The installed apps and the system |

If the screen says **The PIN record cannot be read**, what was saved is damaged or comes from a newer version. Then only erasing helps, or installing that version again.

## What it does not stop

- The memory card is read in any computer. Take it out if it holds something private.
- With a cable and some time, anybody can copy the flash and read what is in it. The PIN is not kept there as it is, but so few digits can be tried one after another on a computer.
- Over a cable a system without the lock can be installed.
- A [firmware you installed](firmware.md) can read everything on the device and does not ask for the PIN. Starting it from the boot menu needs the PIN.
- A browser you paired before keeps its access to your files while the device is locked.
