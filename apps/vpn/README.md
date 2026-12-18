# Tailscale on Cardputer

Open Tailscale and press **Enter** to connect over Wi-Fi. Opening the app alone never starts a
session. If asked to sign in, scan the QR code with your phone and approve the device. Keep this
screen private. The app only encodes links under `https://login.tailscale.com/` and keeps the
temporary code in RAM. The connected view shows this device's VPN IP and the peer count.

**Enter** cancels a connection attempt or disconnects. **G0** leaves the app and lets the system
continue the session. Reopen to check progress. While disconnected, **F** opens a prompt and
**Enter** erases the local node keys from NVS. **Esc** cancels. Remove the device separately in
Tailscale if needed. Forgetting the local keys does not revoke the remote entry.

Close Portal first. If Wi-Fi is down, check Settings. For low memory, stop audio before retrying.
The firmware reports a timeout and a general failure with the same status. If the build lacks VPN
support, the app cannot start a session.

## Obsługa

Naciśnij **Enter**, aby połączyć się przez Wi-Fi. Jeśli pojawi się kod QR, zeskanuj go telefonem
i zatwierdź urządzenie. Nie udostępniaj kodu. Po połączeniu zobaczysz własny adres IP w VPN
i liczbę pozostałych urządzeń. **Enter** anuluje próbę lub rozłącza, a **G0** zamyka ekran
i pozwala usłudze działać w tle. Po rozłączeniu **F**, a następnie **Enter**, usuwa lokalne
klucze. **Esc** anuluje operację. Wpis urządzenia w Tailscale pozostaje.

## Display memory

Firmware built with `SUMIOS_VPN=ON` selects a 16-level greyscale surface only for the native
`vpn` package version `1.0.1` on the current SDK API. The layer uses 16,320 bytes instead of
65,280. The panel and Portal receive RGB565 strips, with pure black and white QR modules.
The simulator, standard firmware, older packages (including `1.0.0`) and unrecognised versions
use RGB565 throughout. When releasing a new version, verify both formats and update the exact
version check in `components/system/src/app_ram.c` and its test together.

## Offline tests

Run `make build/host/app_vpn && build/host/app_vpn`. The stage uses a fictitious login path
and IP, then simulates approval after 12 seconds. The login pictures contain only that fixture.
The QR encoder is compiled from ../qr/qr.c for both the simulator and the device.
