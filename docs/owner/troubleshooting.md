# When something does not work

[Po polsku](../pl/troubleshooting.md)

Find the message or what you see. `…` stands for a name or a number.

## Installing over USB

| You see | What it means | What to do |
| --- | --- | --- |
| The browser lists no device | The cable only charges, or the device is not listening | Try another cable. Hold `G0` while you plug it in |
| **This browser cannot reach USB devices. …** | Only Chrome and Edge on a computer can | Open the page in one of them |
| **Another program or tab is using the port. Close it and press Install again.** | Something else talks to the device | Close other tabs of the page and programs such as Arduino |
| **Writing stopped partway, …** | The device has half a system | Hold `G0` while you plug it in and install again. Until then it does not start |

## Screen, keys and sound

| You see | What it means | What to do |
| --- | --- | --- |
| A dark screen | It turned itself off | Press any key. Change the time in **Settings → Display → Screen off after** |
| `G0` does nothing | A short press shows only what is running | Hold it for half a second |
| Keys type `;` `.` `,` `/`, not arrows | You are in a text field | Hold `Fn` as well |
| No sound | The volume is 0 | Press `Fn` + `M` or `Fn` + `=` |
| **Set the time in Settings** | The battery ran out and the clock stopped | Connect to Wi-Fi, or open **Settings → Time** |
| **Battery low, …%** | The battery is nearly empty | Connect the charger |

## Apps

| You see | What it means | What to do |
| --- | --- | --- |
| **… is stuck** | The app has not answered for three seconds | Choose **Wait**, or **Close** and lose what it has not saved |
| **… has stopped** | The app crashed and the device restarted | Choose **Reopen**. Timers have to be started again |
| **… does not fit** | Too little free RAM | Stop the radio, turn Portal off and try again |
| **Update SumiOS** | The app needs a newer system | [Update](updates.md) |
| **Update the app** | The app was made for an older system | Update the app in the store |

## The card and the store

| You see | What it means | What to do |
| --- | --- | --- |
| **No card** with a card in | The card is not FAT32, or not all the way in | [Format it](apps.md#prepare-the-card). This erases it |
| An app from the card is not in the launcher | The file is in a subfolder, or not read yet | Put it straight into `apps`, wait a minute and open the launcher again |
| **… needs the card** | The app was never opened on this device | Put the card in and open it once |
| **… is gone** | Its file was deleted or is damaged | Copy the file again |
| **No room for …** | Flash is full of apps that are only there | Remove one in the store |
| **The store needs Wi-Fi** | No network in reach | Choose **Wi-Fi settings** |
| **GitHub is not answering** | The network works, but the store does not answer | Try later |
| **File on microSD** | You copied this app yourself | [Replace or delete the file](apps.md#remove-an-app) |
| **The file does not match** | The download was damaged | Nothing changed. Try later |

## Wi-Fi and Portal

| You see | What it means | What to do |
| --- | --- | --- |
| Your network is not in the list | It is 5 GHz, hidden or too far | Turn on 2.4 GHz in the router, or choose **Other network** |
| **That password does not work** | A typing mistake | Correct it and press `Enter`. Capitals count |
| **The network is out of reach** | The signal is lost | Move closer and press `Enter` |
| **The network gave no address** | The router let the device in, but gave it no address | Restart the router |
| **No known network nearby** | Portal found none of your networks, or you have not added one | Add it in **Settings → Wi-Fi** |
| **Not enough memory** | Portal needs more RAM than is free | Stop the radio, then switch Portal on again |
| `sumi.local` does not open | Your computer or router does not pass the name on | Type the address with numbers from the Cardputer's screen. Check that both are in the same network |
| **This code does not match. Check the Cardputer's screen.** | The code has changed or is mistyped | Type the one on the screen now |
| **Too many tries. Try again in ….** | Three wrong codes | Wait |
| **Two other windows are already watching the screen. Trying again shortly.** | The limit is two | Close one of them |

## Updates

| You see | What it means | What to do |
| --- | --- | --- |
| **This is the newest version.** or **No network to look online.** with an update on the card | The file is in a folder, was renamed or is not newer | Put `sumios-<version>.update` in the root of the card under its own name |
| **No network to look online.** without a card | There is no Wi-Fi | [Update from the card](updates.md#update-from-the-card) |
| **Charge the battery to 20% first.** | It could run out halfway | Charge it |
| **The update is damaged.** | The file did not copy whole | Download and copy it again |
| **The update is not signed by SumiOS.** | The file is not from this project | Do not use it. Take it from the [releases page](https://github.com/Arkazzae/SumiOS/releases) |
| **The update list is out of date.** | The clock is wrong, or the list has expired | Set the time. If it stays, update from the card |
| **Restart first, then try again.** | The device cannot start an update now | Press the reset button |
| **Back on …** | The new version did not start | Keep using the old one. [What happened](updates.md#while-it-installs) |

Still stuck? [Open an issue](https://github.com/Arkazzae/SumiOS/issues) with your version, what you did and what the screen says. Leave out passwords and network names.
