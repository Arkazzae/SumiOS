# Keys

[Po polsku](../pl/keys.md)

## Everywhere

| Key | What it does |
| --- | --- |
| `G0` | Goes home from anywhere and closes the app. Press it once, there is no need to hold |
| `Esc` | One step back. At startup, opens the [boot menu](firmware.md#at-every-start) while the shortcut appears below the bar |
| `Fn` + `-`, `Fn` + `=` | Quieter, louder. On the home screen, the launcher and Settings, not inside an app |
| `Fn` + `M` | Sound off and on, in the same places |
| `Fn` + `A` | The account of the app that is open, if it uses one |
| `Fn` + `P` | A picture of the screen, see [Screenshots](apps.md#screenshots) |
| `Fn` + `L` | Locks the device now, once it has a [PIN](lock.md) |
| `Fn` + `N` | Opens [Notifications](#notifications). Closes the app first |

The first key on a dark screen only lights it.

### If an emulator freezes

Press `G0` once. If the emulator still does not respond, **hold `G0` for
3 seconds and release it**. The second core can then restart SumiOS.
Unsaved progress can be lost. In a responsive game, save in the game first
and exit through the pause menu.

The monitor runs while the second core handles the emulator's display. If
the system is still accessing the card, let the transfer finish and retry.

## Home

| Key | What it does |
| --- | --- |
| `Enter` or `→` | Opens the launcher. With two or more things running, use `Enter` |
| a letter or digit | Searches apps and settings |
| `-` `=` | Quieter, louder |
| `←` `→` | Switches between the things that are running |
| `↓` | Moves to the controls of what is running, or opens its app |
| `Space` | Pauses and resumes. Turns off a timer that rings |
| `↑` | Opens [Notifications](#notifications) |

In the controls:

| Key | What it does |
| --- | --- |
| `←` `→` | Previous and next track |
| `Enter` or `Space` | Pauses and resumes, or turns off the ringing |
| `↓` | Opens the app |
| `↑` or `Esc` | Leaves the controls |

With the **Agenda** clock face and nothing running, `↓` opens Calendar.

## Launcher and Games

When you close an app with `Esc`, you return to its tile in the launcher, Games or Emulators. Press `G0` to go straight home.

| Key | What it does |
| --- | --- |
| `←` `→` | Moves along the apps |
| `Enter` | Opens |
| a letter or digit | Searches, in the launcher only |
| `Esc` | Back |

## Search

| Key | What it does |
| --- | --- |
| `↑` `↓` | Picks a result |
| `Enter` | Opens it |
| `Backspace` | Deletes a letter. With none left, goes back |
| `Esc` | Back |

## Notifications

Reminders of Calendar, messages from other apps, timers that have rung and a low battery all come here. A new one shows at the top of the screen for four seconds with a short sound. Until you have seen it, a small bell stands next to the battery.

<img src="../../tests/screens/notices-list-en.png" width="240" alt="The list of notifications">

| Key | What it does |
| --- | --- |
| `↑` `↓` | Moves in the list |
| `Enter` | Opens the app it came from. On **Clear all** below the last one, clears the list |
| `Backspace` | Takes one away |
| `M` | Mutes the app, or lets it notify you again. Its timers still ring |
| `Esc` | Goes home |

The list keeps the newest twelve, at most eight from one app, until the Cardputer restarts. Reminders for later survive a restart. One that was due while the device was off comes when it starts.

A game, an emulator and a recording are not disturbed: the notification only goes to the list. A timer rings all the same. **Settings → Notifications** has **Do not disturb**, the sound and the muted apps.

## Lists and questions

| Key | What it does |
| --- | --- |
| `↑` `↓` | Moves in a list |
| `←` `→` | Changes a value, such as the brightness. In a question, picks the answer |
| `Enter` | Opens, switches or confirms |
| `Esc` | Back. In a question, closes it |

## Memory

In **Settings → Memory**, select a row with the arrows and press `Enter`.

- **Flash** shows the space taken by apps, the room left for apps and the rest of the 8 MB layout. Another system can take slot B, the crash log and part of the app space.
- **RAM** shows the limits for data, the app page, the shared area and the main stack. Some areas overlap. A large game can use memory that the player and Wi-Fi use at other times.
- **microSD** shows used, free and total usable space and the file system. A little space on the card goes to the partition and file system structures. Choose **Refresh** after changing cards.

<img src="../../tests/screens/settings-memory-en.png" width="240" alt="Memory in Settings">

Formatting removes all files and partitions from the card. Back it up first.
Stop playback, transfers and card sharing. Choose **microSD → Format card**.
The row shows the new format, FAT16 or FAT32. The dialog starts on **Cancel**.
Press `→` and then press `Enter` twice within three seconds. You can cancel with `Esc` until the second press.
Keep the card in and leave the device on until you see **Card formatted**.
This is a quick format. Old data may still be recoverable.

## Typing

The arrows share their keys with `;` `.` `,` `/`. In a text field those keys type the characters.

| Key | What it types |
| --- | --- |
| `Fn` + `;` `.` `,` `/` | Up, down, left, right |
| `Fn` + `Backspace` | Deletes the character after the cursor |
| `Fn` + `` ` `` | The character `` ` `` |
| `Fn` + `Shift` together, then let go | Capitals on and off |
| `Alt` + `a` `c` `e` `l` `n` `o` `s` `x` `z` | ą ć ę ł ń ó ś ź ż |

In Russian, `Alt` + `Shift` together, then let go, switches between Latin and Cyrillic, and `РУС` or `LAT` shows for a second. The letters lie as on a Russian keyboard, with `ё` on `Fn` + `` ` ``. `Fn` + `;` `.` `,` `/` stay arrows. Each app remembers its layout until the Cardputer restarts. Passwords and addresses in the system's own fields start in Latin, and so does the app Passwords and 2FA.

Hold a key to repeat it. Apps have their own keys as well.
