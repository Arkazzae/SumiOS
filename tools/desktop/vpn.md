# VPN Maca na pulpicie SumiOS

Uruchom zaufany eksport pulpitu w Pythonie 3.9 lub nowszym.

```sh
python3 -B tools/desktop/opencode.py --vpn-only --desktop /tmp/SumiOS-Desktop.html
```

Otwórz [VPN](http://127.0.0.1:49841/SumiOS-Desktop.html#vpn). Ten tryb działa bez konfiguracji OpenCode, bez kluczy i bez czatu. Zatrzymaj most przez Ctrl+C.

Domyślnie dostępny jest podgląd. Parametr `--vpn-control` włącza możliwość zlecenia połączenia i rozłączenia aktywnych profili systemowych macOS przez `scutil --nc` (zobacz też `scutil --nc help`). System może wymagać dodatkowej autoryzacji. Stan po zleceniu sprawdź ponownie. Dla Tailscale dostępne jest otwarcie aplikacji z /Applications, gdzie samodzielnie wybierasz sieć i zmieniasz połączenie. Stan pochodzi z [CLI Tailscale](https://tailscale.com/docs/reference/tailscale-cli?tab=macos) przez `status --json --peers=false` lub awaryjnie z listy usług macOS.

W [trybie czatu](opencode.md) ten sam panel umożliwia na żądanie sprawdzenie TLS dla hosta i portu z zatwierdzonego `--upstream`. Sprawdza certyfikat serwera bez żądania HTTP, rozmowy ani tokena dostawcy. Wynik nie potwierdza trasy przez VPN ani uprawnień do modelu.

Połączenia dotyczą Maca. Cardputer korzystający z własnego Wi-Fi ma oddzielną trasę. Zmiana VPN może przerwać dostęp do sieci lokalnej. Uruchamiaj most tylko na zaufanym komputerze. Lokalne programy mogą pobrać token ochrony przed CSRF i podszyć się pod przeglądarkę. Nazwy profili systemowych są widoczne na pulpicie.

Testy na atrapach uruchamia `python3 -B tools/desktop/test_vpn.py`.
