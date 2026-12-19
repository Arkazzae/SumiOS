# VPN 1.1.0 on Cardputer

Search for **VPN** in the launcher. Use the experimental firmware with the VPN mode SDK
(`os_vpn_start`, `os_vpn_mode`). Close Portal before starting a session. The app opens on
Tailscale by default. **Tab** or **Left/Right** switches tabs while idle. Opening a tab does
not connect or read credentials.

| Tab | Enter |
| --- | --- |
| Tailscale | Connect over Wi-Fi. Scan the private QR code with your phone if prompted. |
| WireGuard | Ask the system to connect using `/vpn/wg0.conf` on microSD. |
| OpenVPN | Check `/vpn/client.ovpn` on microSD. This firmware has no OpenVPN tunnel engine. |

Keep the card private. Only the system reads the profiles. The app receives status, mode,
VPN IP, peer count and a temporary Tailscale login link. Only links under
`https://login.tailscale.com/` are encoded. Keep the screen private during sign-in.

**Enter** cancels a connection attempt or disconnects. **G0** leaves the session running in
the background. Reopening VPN shows the active session. A WireGuard connection indicates a
handshake. Test any required service separately. If memory is low, stop audio before retrying.

In the disconnected Tailscale tab, **F**, then **Enter**, erases local node keys from NVS.
**Esc** cancels the prompt. Revoke the device separately in the Tailscale admin console.
For WireGuard or OpenVPN, manage the files directly on the card.

## Obsługa

Wyszukaj **VPN**. Wymagana jest eksperymentalna wersja SumiOS z obsługą trzech trybów.
Wyłącz Portal. Domyślna karta to **Tailscale**. Gdy połączenie jest wyłączone, zmieniaj
karty klawiszem **Tab** lub strzałkami w lewo i w prawo. Naciśnij **Enter** na wybranej karcie.

- **Tailscale**  Zeskanuj kod telefonem, jeśli pojawi się prośba o logowanie. Zachowaj kod
  dla siebie. Po rozłączeniu **F**, a następnie **Enter**, usuwa lokalne klucze z pamięci NVS.
  **Esc** anuluje. Osobno odwołaj dostęp w konsoli administracyjnej Tailscale.
- **WireGuard**  System odczyta profil `/vpn/wg0.conf` z karty microSD i spróbuje się połączyć.
  Po uzgodnieniu sesji zobaczysz własny adres IPv4. Dostęp do wybranej usługi sprawdź osobno.
- **OpenVPN**  System sprawdzi plik `/vpn/client.ovpn` na karcie microSD. Ta wersja nie
  zestawia tunelu OpenVPN. Wykrycie pliku nie oznacza poprawności wszystkich ustawień.

Chroń kartę z profilami. **Enter** anuluje próbę lub rozłącza, a **G0** zamyka ekran
i pozwala usłudze działać w tle. Otwórz VPN ponownie, aby sprawdzić aktywne połączenie.

## Display memory and testing

With `SUMIOS_VPN=ON`, the system selects a 16-level greyscale surface for native package
`vpn` versions `1.0.1` and `1.1.0` on the current SDK API. The layer uses 16,320 bytes
instead of 65,280. Other versions keep RGB565. Verify both formats and update the exact
version check in `components/system/src/app_ram.c` and its test together with each release.

Run `make build/host/app_vpn && build/host/app_vpn`. The stage uses fictitious IPs and
a fictitious login path. It simulates approval after 12 seconds. The QR encoder is compiled
from ../qr/qr.c for the simulator and device. Tests cover English and Polish, RGB565 and
GFX_WHITE4, including a pixel comparison of the QR area after compositing.
