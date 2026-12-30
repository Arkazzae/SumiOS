# Jak używać SumiOS

[In English](../owner/README.md)

SumiOS to system dla M5Stack Cardputer ADV. Nie nadaje się jeszcze do codziennego użytku: na razie działa na jednym Cardputerze.

## Co działa

| Gdzie działało | Co |
| --- | --- |
| Na Cardputerze ADV, zainstalowane w pamięci flash | Instalacja, razem z kopią zapisywaną na początku, start, ekran główny i Ustawienia, klawisze, apki i ich dźwięk, [Portal USB](usb.md#pliki-z-przeglądarki) na Macu, zegar po restarcie, [Wi-Fi](wifi.md) z hasłem WPA2, godzina z internetu, Pogoda, [Sklep](apps.md#sklep) z włożoną kartą, [aktualizacja](updates.md) z karty, karta jako [pendrive](usb.md#pendrive) na Macu, [Bluetooth](bluetooth.md) jako klawiatura Maca, [zrzuty ekranu](apps.md#zrzuty-ekranu), [PIN](lock.md), [powiadomienia](keys.md#powiadomienia), [Portal przez Wi-Fi](wifi.md#pliki-przez-wi-fi) na Macu |
| Na Cardputerze ADV, uruchomione przez USB do pamięci, bez ruszania zainstalowanego systemu | Odczyt baterii i czujnika ruchu, wykrycie karty pamięci |
| Tylko w testach na komputerze lub emulatorze | Przywracanie kopii, mikrofon, dioda podczerwieni, klawiatura i mysz USB, powrót po nieudanej aktualizacji, Wi-Fi w sieciach otwartych i WPA3, pozostałe apki, które z niego korzystają, Bluetooth z innymi urządzeniami i jako mysz, [inny firmware](firmware.md) obok SumiOS |
| Tego jeszcze nie ma | Aktualizacje systemu przez Wi-Fi |

## Instalacja

Potrzebujesz:

- M5Stack Cardputer ADV z 8 MB pamięci flash, nie starszego Cardputera
- kabla USB, który przesyła dane
- komputera z macOS lub Linuksem i Pythonem 3.9 lub nowszym albo z Windows i pyserial
- instalatora, czyli pliku `sumios-…-install.pyz` z najnowszego [wydania](https://github.com/Arkazzae/SumiOS/releases)
- karty microSD [sformatowanej jako FAT32](apps.md#przygotuj-kartę), na apki i pliki

Instalacja zastępuje wszystko w urządzeniu. Udała się na jednym Cardputerze. Przywracanie działało tylko na symulowanym układzie. Zrób to jedynie na Cardputerze, bez którego możesz się jakiś czas obejść. Instalator najpierw zapisuje całą pamięć flash do pliku, a [z tego pliku przywrócisz to, co było na nim wcześniej](updates.md#kopia-i-przywracanie).

Polecenia są w opisie wydania, a [Backup and installation](../../targets/s3/install.md#backup-and-installation) wyjaśnia każde z nich (oba po angielsku). [Strona instalatora](https://arkazzae.github.io/SumiOS/) robi to w Chrome lub Edge, ale bez kopii zapasowej.

## Pierwsze uruchomienie

Pierwsze uruchomienie prowadzi przez te ekrany:

<img src="../../tests/screens/first-hello-pl.png" width="240" alt="Wybór języka przy pierwszym uruchomieniu">

| Ekran | Co zrobić |
| --- | --- |
| **Cześć** | Wybierz język strzałkami `↑` `↓` i naciśnij `Enter` |
| **Wi-Fi** | Wybierz swoją sieć i wpisz hasło albo wybierz **Dalej bez Wi-Fi** |
| **Ustaw czas** | Tylko bez Wi-Fi. `←` `→` wybierają pole, cyfry lub `↑` `↓` je zmieniają |
| **Strefa czasowa** | Wybierz miasto ze swojej strefy albo wpisz jego nazwę |
| **Warto wiedzieć** | Trzy klawisze do zapamiętania. Wybierz **Zaczynamy** |

`Esc` cofa o jeden krok. Wszystko zmienisz później w **Ustawienia**. Potem, i przy każdym następnym starcie, otwiera się ekran główny.

<img src="../../tests/screens/first-keys-pl.png" width="240" alt="Warto wiedzieć: G0 to ekran główny, Esc cofa, litery szukają">

Restart systemu nie zatrzymuje zegara. Po wyłączeniu zasilania zegar nie pokazuje godziny, dopóki nie poda jej [Wi-Fi](wifi.md#czas). Bez Wi-Fi otwórz na komputerze [Portal USB](usb.md#pliki-z-przeglądarki), który przekaże swój czas, albo ustaw go w **Ustawienia → Czas → Data i czas**. Miasto zostaje.

Gdy **Ustawienia → Czas → Ustaw automatycznie** jest włączone, komputer poprawia też zegar, który myli się o ponad dwie sekundy. Wyłącz to, żeby zachować czas ustawiony ręcznie.

## Strony

| Strona | W czym pomaga |
| --- | --- |
| [Klawisze](keys.md) | Wszystkie klawisze w tabelach do wydrukowania |
| [Apki i karta](apps.md) | Przygotowanie karty, dodawanie i usuwanie apek |
| [USB](usb.md) | Karta jako pendrive, pliki z przeglądarki, klawiatura i mysz |
| [Wi-Fi](wifi.md) | Łączenie z siecią, kiedy działa, czas |
| [Bluetooth](bluetooth.md) | Cardputer jako klawiatura i mysz bez kabla |
| [PIN](lock.md) | Blokada ekranu, przed czym chroni PIN, co gdy go zapomnisz |
| [Aktualizacje i powrót](updates.md) | Nowa wersja, wersja, która nie startuje, kopia zapasowa |
| [Inny firmware](firmware.md) | Wgranie z karty, uruchomienie, powrót |
| [Gdy coś nie działa](troubleshooting.md) | Co znaczy komunikat i co zrobić |
