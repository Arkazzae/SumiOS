# When something does not work

[Po polsku](../pl/troubleshooting.md)

Find the message or what you see.

## Screen, keys and sound

| You see | What it means | What to do |
| --- | --- | --- |
| A dark screen | It turned itself off | Press any key. Change the time in **Settings → Display → Screen off after** |
| Keys type `;` `.` `,` `/`, not arrows | You are in a text field | Hold `Fn` as well |
| `Fn` + `-` does nothing | You are inside an app | Press `G0` and change the volume there |
| No sound | The volume is 0 | On the home screen press `Fn` + `M` or `Fn` + `=` |
| The clock shows no time | The power was off, and there is no network | [Join one](wifi.md#join-a-network), or open the [USB Portal](usb.md#files-from-a-browser) on a computer, or **Settings → Time → Date and time** |
| The clock changes after you set it | A computer with the Portal open corrected it | Turn off **Settings → Time → Set automatically** |

## Apps

| You see | What it means | What to do |
| --- | --- | --- |
| The device restarts in the middle of an app | The app crashed, or did not answer for 15 seconds | Open it again. The message says which app it was |
| **Stopped. Unsaved work is lost.** | The same, after the restart | Choose **OK** |
| **Restarted after an error.** | The system itself stopped | Open **Settings → This device → Last error** and copy it into a bug report |
| **Needs the microSD card** | The app was never opened on this device | Put the card in and open it once |
| **The microSD card is not FAT32** | The card has another format | [Format it](apps.md#prepare-the-card). This erases it |
| **See Settings, This device, Apps from outside SumiOS.** | The app is not one of the project's, and such apps are off | [Turn them on](apps.md#apps-from-outside-sumios) if you trust it |
| **This version is not on the Store's list. Update it there.** | It is an old version of an app from the Store, or a package from somewhere else under its name | Update the app in the **Store**. If there is no update, choose **Remove** and install it again. If the message stays, remove its file from `apps` on the card. For a build of your own, see [apps from outside](apps.md#apps-from-outside-sumios) |
| **Not from an official source** | The copy in flash is damaged | Open the app again with the card in, or install it from the **Store** |
| An app asks again if you allow it | Its file has changed, 31 newer ones came after it, or it is an old version of an app from the **Store** | Update it in the **Store**, or [allow it](apps.md#apps-from-outside-sumios) again if you trust the new file |
| **Needs a newer system** | The app needs a newer SumiOS | [Install a newer one](updates.md) |
| **Made for an older system** | The app is too old | [Take a newer package](apps.md#add-an-app-from-the-card) |
| **Memory is still in use. Try again.** | Something has not let go of memory yet | Wait a moment and open the app again |
| An app from the card is not in the launcher | The file is in a subfolder, or not read yet | Put it straight into `apps`, wait a minute and open the launcher again |
| **That password does not work** | The network refused the password | Type it again. Capital letters count |
| **The network is out of reach** | It is too far, only on 5 GHz, or [of a kind that SumiOS does not join](wifi.md) | Move closer, or use a 2.4 GHz network |
| **The network gave no address** | The router did not answer | Restart the router |
| An app gets nothing | No saved network is in reach, or **Wi-Fi** is off | Look at **Settings → Wi-Fi**, then try again in the app |

## The card and USB

| You see | What it means | What to do |
| --- | --- | --- |
| **No card** with a card in | The card is not FAT32, or not all the way in | [Format it](apps.md#prepare-the-card) |
| **The card does not respond** | It was pulled out or stopped answering during USB drive | **Take it out and put it back in** |
| **The write was cut short** | The cable or the drive stopped while the computer was writing | **Check the card on the computer** |
| **No SUMIOS.S3U on the card.** | The update is missing or in a folder | [Copy it](updates.md#a-signed-update-on-the-card) straight to the card |
| **SUMIOS.S3U is not a valid update.** | It is damaged, or not signed for this system | Copy it again |
| **The card is in use** | An app or music holds it | Close it and try again |
| **USB does not work** | The port did not start | Try another cable, then restart |
| **First end the Portal: Settings, Portal, Esc** | The Portal is still on behind the screen, and this cannot run with it | **Settings → Portal → USB Portal**, then `Esc` |
| **First turn Wi-Fi Portal off in Settings** | The same, with the Portal over Wi-Fi | **Settings → Portal → Wi-Fi Portal** |
| **Network has no password** | The Portal over Wi-Fi does not run where everyone could read it | Join a network with a password, or use the [cable](usb.md#files-from-a-browser) |
| **USB Portal unavailable** | The computer did not take the network connection within 30 seconds | Use a data cable and a computer with a CDC-NCM driver |

Still stuck? [Open an issue](https://github.com/Arkazzae/SumiOS/issues) with your version, what you did and what the screen says. Leave out passwords.
