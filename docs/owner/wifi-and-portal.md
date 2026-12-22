# Wi-Fi and Portal

[Po polsku](../pl/wifi-and-portal.md)

Wi-Fi, pairing and updates over Wi-Fi have so far run only in tests on a computer, not on a real Cardputer. If one fails for you, [tell us](https://github.com/Arkazzae/SumiOS/issues). Apps and updates can also come [from the card](apps.md#install-from-a-file).

## Connect to Wi-Fi

1. Open **Settings → Wi-Fi → Add a network**.
2. Pick your network. For a hidden one, choose **Other network** and type its name.
3. Type the password and press `Enter`.

It works with 2.4 GHz networks that are open or use WPA2 or WPA3 with a password. It does not work with 5 GHz, WEP, networks that ask for a user name, or hotels and cafés that open a login page.

The device remembers eight networks. A ninth replaces the one used longest ago. To remove one, press `Enter` on it and choose **Forget**.

The radio is on only while something needs it, so the Wi-Fi icon is not always there. Once a day the device sets its clock and looks for an update.

## Open Portal

Portal shows the Cardputer in a browser on a computer or phone in the same network. Use it at home only: the connection is not encrypted.

1. Open **Settings → Portal** and switch **Portal** on.
2. In the browser open `http://sumi.local`, or the address on the Cardputer's screen.
3. Type the six digits from the Cardputer's screen.

<img src="../../tests/screens/portal-code-named-en.png" width="240" alt="Portal with a six-digit code and two addresses below it">

The code changes after each browser you connect. The row **Pairing** shows it again. A browser you have connected stays connected for 90 days since its last visit, and there can be eight. After three wrong codes you have to wait 30 seconds, then longer each time.

Portal stays on until you switch it off, the network goes or the device restarts.

> Next release: Portal works over a USB cable at `http://192.168.77.1`. Wi-Fi is not in that system yet.

## What the browser can do

| Window | What you can do |
| --- | --- |
| **Live screen** | Watch the screen. **Control with keyboard** sends your keys to the Cardputer, and `Esc` twice takes the keyboard back. Two browsers can watch at once |
| **Files** | See the card, make folders, rename, download and delete |
| **Notes** | Write notes that the Notes app opens |
| **Paint** | Draw, or insert a photo |
| **Store** | Install, update and remove apps |
| **Settings** | Change brightness, sound, clock and language |

To send files, open **Files**, go to a folder and drop the files on the window, or use **Send files**. An app goes to the folder `apps`, books to `books`, notes to `notes`.
