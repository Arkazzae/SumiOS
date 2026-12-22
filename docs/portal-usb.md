# Experimental USB Portal

The [Portal](portal.md) can use the Cardputer ADV's USB data cable as a private Ethernet link to one computer. It uses USB CDC-NCM, so the computer needs an NCM driver. Hardware operation and host compatibility remain unverified. Regular builds keep the Wi-Fi interface and menu unchanged.

## Native build

The [native package build](../targets/s3/net/README.md) has its own USB Ethernet driver and the same desktop. Files, Notes, Paint and the Terminal work there so far. Open System → C → P. It builds without ESP-IDF or TinyUSB. The instructions below apply to the ESP-IDF experiment.

## Build the ESP-IDF experiment

Prepare the optional dependencies with Python 3 alone. The helper
checks the pinned archives and all installed component files, including
existing installations. To use local archives, pass `--archives DIR` with
[`espressif__esp_tinyusb-v2.4.0.zip`](https://components-file.espressif.com/components/espressif/esp_tinyusb/2.4.0/espressif__esp_tinyusb-v2.4.0.zip)
and [`espressif__tinyusb-v0.21.0_6.zip`](https://components-file.espressif.com/components/espressif/tinyusb/0.21.0~6/espressif__tinyusb-v0.21.0_6.zip)
in that directory. Use `--check` to verify an installation offline.

```sh
python3 -BS tools/portal_usb/prepare.py
```

The experimental firmware itself still requires the ESP-IDF environment.

```sh
IDF_COMPONENT_MANAGER=0 idf.py -B build/usb -DSUMIOS_USB_PORTAL=ON build
```

Preparation resolves the pinned TinyUSB dependencies in `build/usb-deps`. The build uses a separate configuration in `build/usb`. Neither command writes to a device.

## Connect

1. On a device running the experimental build, open **Settings › Portal**. If **Wi-Fi Portal** is on, switch it off first. Only one transport can serve the Portal at a time.
2. Connect a USB data cable and turn on **USB Portal**. The serial console disappears while USB Ethernet owns the port. Leave the computer's new network interface on automatic IPv4 configuration. The device waits up to 30 seconds for the USB link.
3. In a browser on the connected computer, open the address shown on screen, usually `http://sumi.local`. When the name is unavailable or points to a different device, use `http://192.168.77.1` instead. Enter the six-digit pairing code shown on this Cardputer. Esc returns to the list and keeps the Portal running. Choose **Pairing** to see the addresses and code again.
4. Use **Screen**, **Files**, **Notes**, **Paint** or **Settings** as in the Wi-Fi Portal. For a first check with Wi-Fi off, verify the live view and open Settings. For Store, leave the computer connected to the internet through its normal network.

DHCP offers the computer `192.168.77.2` on `192.168.77.0/30`, with no gateway or DNS. The USB link needs no Wi-Fi and does not share the computer's internet connection. Pairing still applies. Use a trusted computer because the Portal uses plain HTTP.

## Install apps without Cardputer Wi-Fi

1. Open **Store** in the paired browser. The browser retrieves the public catalogue. When you select **Install…** or **Manage…**, the device looks up the app in its own list of trusted releases, built from `sumios.json` with the firmware by [`usb_store.py`](../tools/apps/usb_store.py).
2. Check the exact USB version and destination. The public catalogue can list a newer version. Only a release known to this firmware can be installed. An unknown app or conflicting metadata for the same version stops the operation. If the trusted version has disappeared from the public repository, refresh the catalogue and check for a system update.
3. Confirm to download the package on the computer and send it to the Cardputer. Keep Store open during the transfer. **Stop** cancels the download or an incomplete transfer, and so does a pause of 30 seconds. A transfer that was cut off starts again from the first byte, and the installed version stays until the new one is complete. The browser checks the expected size and requests SHA-256 integrity verification. The device independently verifies the package against its own trusted digest before publishing it.
4. New installs go to `/apps` on microSD, or internal flash without a card. Updates stay on the original medium. Remove requires confirmation and leaves personal data alone. If a card or cable is removed, check **Mine** after reconnecting before trying again.

This flow uses the browser's internet connection only for the public catalogue and the confirmed package. It does not enable Wi-Fi on the Cardputer. The local Store tile and the Wi-Fi Portal keep their existing download path.

## Return to the console

Press Esc and switch **USB Portal** off. Wait for the computer to detect USB Serial/JTAG again, then reopen the serial monitor on the detected port. Disconnecting the cable also ends the USB session. If the console does not return, reconnect the cable and press Reset without holding G0. After restart the Portal stays off until explicitly enabled.

If the USB connection times out, check the data cable and NCM support before trying again. A charge-only cable cannot carry the link. If the computer already uses this subnet, check its routing before pairing.
