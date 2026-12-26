# Apki i karta

[In English](../owner/apps.md)

## Przygotuj kartę

SumiOS działa bez karty. Potrzebują jej notatki, rysunki, książki, kalendarz, muzyka i nowe apki.

1. Sformatuj kartę microSD na komputerze jako FAT32. To kasuje jej zawartość. Karty większe niż 32 GB są zwykle sprzedawane z exFAT, którego SumiOS nie czyta.
2. Włóż kartę i otwórz **Ustawienia → O urządzeniu**. W wierszu **Karta** widać wolne miejsce.

Jeśli karta jest w środku, a wiersz pokazuje **Brak karty**, zwykle winny jest format.

## Apki, które dostajesz

Instalator wgrywa wszystkie apki projektu. Nowe wersje i usunięte apki pobierzesz w Sklepie.

Pogoda, Wiadomości, Nami, Chat, Poczta, FTP, GitHub, Docker, SSH, VPN i stacje radiowe potrzebują [Wi-Fi](wifi.md).

Książki w formacie EPUB i TXT skopiuj do folderu `/books`. Czytnik najpierw sprawdza UTF-8. W starszych plikach TXT próbuje rozpoznać Windows-1250 lub Windows-1251. Przy bardzo krótkim tekście może się pomylić. Jeśli widzisz niewłaściwe litery, zapisz plik w UTF-8 i ponownie skopiuj go na kartę.

## Emulatory

Natywne gry znajdziesz pod kafelkiem **Gry**. Otwórz **Emulatory**, wybierz okładkę konsoli i naciśnij `Enter`.

<img src="../../tests/screens/emulators-gameboy-pl.png" width="240" alt="Game Boy na liście emulatorów">

Każda konsola ma [wbudowaną grę](../../games/README.md), którą uruchomisz bez karty.
Naciśnij `Enter` na pierwszej pozycji listy i ponownie na ekranie tytułowym.

- W Orbit Rush na NES-a sterujesz statkiem za pomocą strzałek. Przytrzymaj `X`, żeby włączyć tarczę. Złote kryształy ją ładują.
- W grze Flux Flip na Game Boya klawiszem `X` zmieniasz kierunek grawitacji. Omijaj kolce i zbieraj diamenty.

| Emulator | Folder na karcie microSD | Plik |
| --- | --- | --- |
| [Game Boy](../../apps/gameboy/README.md) | `/gb` | `.gb` |
| [NES](../../apps/nes/README.md) | `/nes` | `.nes` |

Skopiuj własne rozpakowane pliki do folderu odpowiedniej konsoli. Strzałkami wybierz grę i naciśnij `Enter`, żeby ją uruchomić. Zostaw kartę w urządzeniu do wyjścia z gry.

W grze strzałki działają jak krzyżak. `X` to A, `Z` to B, `Enter` to Start, a `Tab` to Select. `Esc` otwiera pauzę. Jeśli gra obsługuje zapisy, najpierw zapisz postępy w grze, a potem wybierz **Zapisz i wróć**. Plik `.sav` pojawi się obok pliku `.gb` lub `.nes`.

NES obsługuje też gry NES 2.0 i kartridże MMC3 (mapper 4). Przy grach powyżej 160 KiB emulator doczytuje dane z karty w trakcie rozgrywki.

Podczas emulacji muzyka w tle i sieć są wyłączone. Gry wymagające Game Boy Color nie działają.

## Sklep

**Sklep** na liście apek pokazuje apki projektu, na górze te z aktualizacją. Potrzebuje [Wi-Fi](wifi.md).

<img src="../../tests/screens/store-list-pl.png" width="240" alt="Sklep z aktualizacjami na górze">

1. Otwórz **Sklep**, wybierz apkę strzałkami `↑` `↓` i naciśnij `Enter`.
2. Wybierz **Zainstaluj na microSD**, **Zaktualizuj**, **Otwórz** albo **Usuń**. Bez karty pierwszy przycisk to **Zainstaluj w pamięci flash**. Gdy są co najmniej dwie aktualizacje, pierwszy wiersz listy pobiera je wszystkie, po jednej stronie.
3. Poczekaj na tym ekranie. `Esc` przerywa pobieranie, a dotychczasowa wersja zostaje.

Gdy w urządzeniu jest karta, apka trafia na nią i kopiuje się do pamięci flash. Bez karty trafia prosto do pamięci flash. Bez twojej zgody nic się nie aktualizuje.

Gdy działa [Portal USB](usb.md#pliki-z-przeglądarki), użyj Sklepu na jego stronie.

## Apka z karty

Urządzenie otwiera tylko pakiety projektu. Każdy inny widać na liście, ale dostaje komunikat **Nie z oficjalnego źródła**.

1. Weź pakiet z folderu [`store`](../../store) w repozytorium, w wersji z [tabeli](../../apps/README.md#published-versions). Dla systemu, który budujesz samodzielnie, `make s3-apps` kładzie pakiety w `build/s3/boot/apps`.
2. Utwórz folder `apps` w głównym katalogu karty i skopiuj plik `.app` prosto do niego. Podfoldery nie są czytane.
3. Włóż kartę i otwórz listę apek. Apka może się pojawić dopiero po minucie.

Przy pierwszym otwarciu urządzenie kopiuje apkę do pamięci flash. Potem otwiera się od razu, także bez karty.

## Usuń apkę

Otwórz **Sklep**, wybierz apkę, a potem **Usuń**. Zniknie z karty i z pamięci flash, razem z zapisanym kontem. To, co apka zapisała, zostaje. Sklep w [Portalu USB](usb.md#pliki-z-przeglądarki) robi to samo bez Wi-Fi.

Gdy skasujesz tylko plik z folderu `apps` na karcie, kopia w pamięci flash zostaje i nadal się otwiera.

## Gdy w pamięci flash brakuje miejsca

Na apki jest 2,75 MB. Gdy miejsce się skończy, ustępuje apka najdłużej nieotwierana, o ile jej plik nadal leży na karcie. Przy następnym otwarciu skopiuje się znowu. Apek, które są tylko w pamięci flash, system sam nie usuwa.

## Wyjmowanie karty

Najpierw wyjdź z apki, która coś zapisuje na karcie.

- Apki otwierane wcześniej nadal działają. Pozostałe pokazują **Potrzebna karta microSD**.
- Notatki, rysunki i książki wracają razem z kartą.
- Ustawienia są w urządzeniu, nie na karcie.
