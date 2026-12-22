# VPN 1.1.0 on Cardputer

Search for **VPN** in the launcher. The device [has no network yet](../../docs/owner/README.md#what-works),
so the app cannot connect. WireGuard runs in tests, on the [service layer](../../targets/s3/svc/README.md#vpn).
Tailscale is not ported. Close Portal before starting a session. The app opens on
Tailscale by default. **Tab** or **Left/Right** switches tabs while idle. Opening a tab does
not connect or read credentials.

| Tab | Enter |
| --- | --- |
| Tailscale | Not ported. |
| WireGuard | Ask the system to connect using `/vpn/wg0.conf` on microSD. |
| OpenVPN | Check `/vpn/client.ovpn` on microSD. There is no OpenVPN tunnel. |

Keep the card private. Only the system reads the profiles. The app receives status, mode,
VPN IP and peer count.

**Enter** cancels a connection attempt or disconnects. **G0** leaves the session running in
the background. Reopening VPN shows the active session. A WireGuard connection indicates a
handshake. Test any required service separately. If memory is low, stop audio before retrying.

For WireGuard or OpenVPN, manage the files directly on the card.

## Obsługa

Wyszukaj **VPN**. Urządzenie [nie ma jeszcze sieci](../../docs/pl/README.md#co-działa), więc
aplikacja się nie połączy. Wyłącz Portal. Domyślna karta to **Tailscale**. Gdy połączenie jest
wyłączone, zmieniaj karty klawiszem **Tab** lub strzałkami w lewo i w prawo. Naciśnij **Enter**
na wybranej karcie.

- **Tailscale**  Nie został przeniesiony.
- **WireGuard**  System odczyta profil `/vpn/wg0.conf` z karty microSD i spróbuje się połączyć.
  Po uzgodnieniu sesji zobaczysz własny adres IPv4. Dostęp do wybranej usługi sprawdź osobno.
- **OpenVPN**  System sprawdzi plik `/vpn/client.ovpn` na karcie microSD. Ta wersja nie
  zestawia tunelu OpenVPN. Wykrycie pliku nie oznacza poprawności wszystkich ustawień.

Chroń kartę z profilami. **Enter** anuluje próbę lub rozłącza, a **G0** zamyka ekran
i pozwala usłudze działać w tle. Otwórz VPN ponownie, aby sprawdzić aktywne połączenie.

## Testing

Run `make build/host/app_vpn && build/host/app_vpn`. The stage uses fictitious IPs and
a fictitious login path. It simulates approval after 12 seconds. The QR encoder is compiled
from ../qr/qr.c for the simulator and device. Tests cover English and Polish, RGB565 and
GFX_WHITE4, including a pixel comparison of the QR area after compositing.
