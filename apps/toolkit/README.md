# Toolkit

Use Left, Right or Tab to change between **Wi-Fi** and **Network**. Up and Down move through the tools, Enter opens one, and Esc returns. The menu starts no network requests.

| Wi-Fi | Channels | Signal |
| --- | --- | --- |
| ![Wi-Fi tools](pictures/wifi-pl.png) | ![Strongest signal on each channel](pictures/channels-pl.png) | ![One gap in the connection](pictures/monitor-pl.png) |

- **Connection** shows the network name, signal in dBm, channel, security mode, IPv4 address, subnet mask, gateway and DNS server. Enter refreshes the snapshot.
- **Wi-Fi channels** shows the strongest reported signal on each channel from 1 to 14. Use the arrows to read a bar or Enter to repeat the measurement. A taller bar means a stronger signal. The chart cannot tell how busy a channel is.
- **Signal monitor** takes another reading about a second after each reply. A red gap marks a sampled loss of connection. A continuous outage counts once. Enter resets the chart and the counter. The monitor runs only on this screen. Short interruptions between readings can go unnoticed.

| Network | Ping | DNS |
| --- | --- | --- |
| ![Network tools](pictures/network-pl.png) | ![Four echo attempts](pictures/ping-pl.png) | ![One DNS result](pictures/dns-pl.png) |

- **Ping** with an empty field tests the current gateway. You can also enter your server's host name. Four attempts use the same address. A dash means no reply. Only replies contribute to the average. Esc stops the test.
- **DNS lookup** asks for one IPv4 address. Ping and DNS share the last name until you close the app. Ctrl + Backspace clears the field.
- **Wake-on-LAN** takes the twelve hexadecimal digits of your computer's MAC address. The colons appear automatically. Enter shows the address for review. Enter again sends one wake packet. The result confirms only that it was sent.

## Build and test

On the device the service requires a package recognised as official. The standalone build is for development. DNS needs firmware with the new DNS action. On older firmware the monitor falls back to the full connection snapshot, which may wait for a reconnect.

```sh
make build/host/app_toolkit && build/host/app_toolkit
python3 tools/apps/build.py --out build/toolkit apps/toolkit
```

The screenshots and app tests use local fixtures. The two service tests use simulated peers. No traffic goes to your network.

## Obsługa

Lewo, prawo lub Tab przełącza między **Wi-Fi** i **Siecią**. Góra i dół wybierają narzędzie. Enter otwiera widok, a Esc wraca lub przerywa pomiar.

- W widoku kanałów strzałki wybierają kanał. Słupki pokazują najsilniejszy sygnał w dBm. Enter ponawia pomiar.
- Monitor zaznacza przerwy na czerwono. Enter zeruje historię. Wykres nie określa przyczyny rozłączenia.
- W Ping zostaw pole puste, żeby sprawdzić bramę, albo wpisz nazwę własnego serwera. Cztery próby dają średni czas odpowiedzi i odsetek strat. Zapytanie DNS zwraca adres IPv4 bez wysyłania pingu. Ctrl + Backspace czyści pole.
- W Wake-on-LAN wpisz 12 cyfr szesnastkowych adresu MAC. Enter pokazuje podgląd, kolejny Enter wysyła pakiet. Esc pozwala poprawić adres.
