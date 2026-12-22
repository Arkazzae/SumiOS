# Jak używać SumiOS

[In English](../owner/README.md)

SumiOS powstaje na nowo, tak żeby działał bez narzędzi programistycznych Espressif, i ten przewodnik dotyczy właśnie tego systemu. Nie nadaje się jeszcze do codziennego użytku: nikt nie zainstalował go dotąd na Cardputerze.

Opublikowane [wydania](https://github.com/Arkazzae/SumiOS/releases) i strona instalatora zawierają starszy system, do 0.1.0-alpha.6. Ten przewodnik go nie opisuje.

## Co działa

| Gdzie działało | Co |
| --- | --- |
| Na Cardputerze ADV, zainstalowane w pamięci flash | Instalacja, razem z kopią zapisywaną na początku, i start |
| Na Cardputerze ADV, uruchomione przez USB do pamięci, bez ruszania zainstalowanego systemu | Obraz na ekranie z małym ekranem startowym, odczyt baterii i czujnika ruchu, wykrycie karty pamięci, karta jako [pendrive](usb.md#pendrive) na Macu |
| Tylko w testach na komputerze lub emulatorze | Przywracanie kopii, apki, ekran główny i Ustawienia, klawisze naciskane ręcznie, słyszalny dźwięk, mikrofon, dioda podczerwieni, Portal USB, klawiatura i mysz USB, aktualizacje, zegar po restarcie |
| Tego jeszcze nie ma | Wi-Fi, więc żadna apka nie pobierze niczego z internetu, a zegar ustawiasz ręcznie albo z komputera. Bluetooth. Gotowy system do pobrania |

## Instalacja

Potrzebujesz:

- M5Stack Cardputer ADV z 8 MB pamięci flash, nie starszego Cardputera
- kabla USB, który przesyła dane
- komputera z macOS lub Linuksem i Pythonem 3.9 lub nowszym albo z Windows i pyserial
- instalatora, który budujesz samodzielnie: zobacz [Build and check offline](../../targets/s3/install.md#build-and-check-offline) (po angielsku)
- karty microSD [sformatowanej jako FAT32](apps.md#przygotuj-kartę), na apki i pliki

Instalacja zastępuje wszystko w urządzeniu. Udała się na jednym Cardputerze. Przywracanie działało tylko na symulowanym układzie. Zrób to jedynie na Cardputerze, bez którego możesz się jakiś czas obejść. Instalator najpierw zapisuje całą pamięć flash do pliku, a [ten plik przywraca stary system](updates.md#kopia-i-przywracanie).

Postępuj według [Backup and installation](../../targets/s3/install.md#backup-and-installation) (po angielsku).

## Pierwsze uruchomienie

Urządzenie startuje z małym rzędem narzędzi. Naciśnij `H`, żeby ustawić ekran główny:

<img src="../../tests/screens/first-hello-pl.png" width="240" alt="Wybór języka przy pierwszym uruchomieniu">

| Ekran | Co zrobić |
| --- | --- |
| **Cześć** | Wybierz język strzałkami `↑` `↓` i naciśnij `Enter` |
| **Ustaw czas** | `←` `→` wybierają pole, cyfry lub `↑` `↓` je zmieniają |
| **Strefa czasowa** | Wybierz miasto ze swojej strefy albo wpisz jego nazwę |
| **Warto wiedzieć** | Trzy klawisze do zapamiętania. Wybierz **Zaczynamy** |

`Esc` cofa o jeden krok. Wszystko zmienisz później w **Ustawienia**. Następny start otwiera ekran główny.

<img src="../../tests/screens/first-keys-pl.png" width="240" alt="Warto wiedzieć: G0 to ekran główny, Esc cofa, litery szukają">

Restart systemu nie zatrzymuje zegara. Po wyłączeniu zasilania zegar nie pokazuje godziny. Otwórz wtedy na komputerze [Portal USB](usb.md#pliki-z-przeglądarki), który przekaże swój czas, albo ustaw go w **Ustawienia → Czas → Data i czas**. Miasto zostaje.

Gdy **Ustawienia → Czas → Ustaw automatycznie** jest włączone, komputer poprawia też zegar, który myli się o ponad dwie sekundy. Wyłącz to, żeby zachować czas ustawiony ręcznie.

## Strony

| Strona | W czym pomaga |
| --- | --- |
| [Klawisze](keys.md) | Wszystkie klawisze w tabelach do wydrukowania |
| [Apki i karta](apps.md) | Przygotowanie karty, dodawanie i usuwanie apek |
| [USB](usb.md) | Karta jako pendrive, pliki z przeglądarki, klawiatura i mysz |
| [Aktualizacje i powrót](updates.md) | Nowa wersja, wersja, która nie startuje, kopia zapasowa |
| [Gdy coś nie działa](troubleshooting.md) | Co znaczy komunikat i co zrobić |
