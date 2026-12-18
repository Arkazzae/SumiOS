# Experimental USB Portal

The [Portal](portal.md) can use the Cardputer ADV's USB data cable as a private Ethernet link to one computer. It uses USB CDC-NCM, so the computer needs an NCM driver. Hardware operation and host compatibility remain unverified. Regular builds keep the Wi-Fi interface and menu unchanged.

## Build the experiment

From the repository root with the project's ESP-IDF environment active and `IDF_PATH` set, run:

```sh
python tools/portal_usb/prepare.py
IDF_COMPONENT_MANAGER=0 idf.py -B build/usb -DSUMIOS_USB_PORTAL=ON build
```

Preparation resolves the pinned TinyUSB dependencies in `build/usb-deps`. The build uses a separate configuration in `build/usb`. Neither command writes to a device.

## Connect

1. On a device running the experimental build, open **Settings › Portal**. If **Wi-Fi Portal** is on, switch it off first. Only one transport can serve the Portal at a time.
2. Connect a USB data cable and turn on **USB Portal**. The serial console disappears while USB Ethernet owns the port. Leave the computer's new network interface on automatic IPv4 configuration. The device waits up to 30 seconds for the USB link.
3. In a browser on the connected computer, open the address shown on screen, usually `http://sumi.local`. When the name is unavailable or points to a different device, use `http://192.168.77.1` instead. Enter the six-digit pairing code shown on this Cardputer. Esc returns to the list and keeps the Portal running. Choose **Pairing** to see the addresses and code again.
4. Use **Screen**, **Files**, **Notes**, **Paint** or **Settings** as in the Wi-Fi Portal. For a first check with Wi-Fi off, verify the live view and open Settings. The Store needs separate internet access for the browser to read its public catalogue and for the Cardputer to verify offers and download packages.

DHCP offers the computer `192.168.77.2` on `192.168.77.0/30`, with no gateway or DNS. The USB link needs no Wi-Fi and does not share the computer's internet connection. Pairing still applies. Use a trusted computer because the Portal uses plain HTTP.

## Return to the console

Press Esc and switch **USB Portal** off. Wait for the computer to detect USB Serial/JTAG again, then reopen the serial monitor on the detected port. Disconnecting the cable also ends the USB session. If the console does not return, reconnect the cable and press Reset without holding G0. After restart the Portal stays off until explicitly enabled.

If the USB connection times out, check the data cable and NCM support before trying again. A charge-only cable cannot carry the link. If the computer already uses this subnet, check its routing before pairing.
