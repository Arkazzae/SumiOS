# Apki i karta

[In English](../owner/apps.md)

## Przygotuj kartę

SumiOS działa bez karty. Potrzebują jej notatki, rysunki, książki, kalendarz, muzyka i nowe apki.

1. Sformatuj kartę microSD na komputerze jako FAT32. To kasuje jej zawartość. Karty większe niż 32 GB są zwykle sprzedawane z exFAT, którego SumiOS nie czyta.
2. Włóż kartę i otwórz **Ustawienia → O urządzeniu**. W wierszu **Karta** widać wolne miejsce.

Jeśli karta jest w środku, a wiersz pokazuje **Brak karty**, zwykle winny jest format.

## Apki, które dostajesz

Instalator wgrywa wszystkie apki projektu. Nowsze wersje przyniesie Sklep w [Portalu USB](usb.md#pliki-z-przeglądarki), gdy powstanie ich podpisana lista. Jeszcze jej nie opublikowano.

Pogoda, Wiadomości, Nami, Chat, Poczta, FTP, GitHub, Docker, SSH, VPN i stacje radiowe potrzebują sieci, więc się otwierają, ale nic nie pobierają.

## Apka z karty

Urządzenie otwiera tylko pakiety projektu. Każdy inny widać na liście, ale dostaje komunikat **Nie z oficjalnego źródła**.

1. Weź pakiet z folderu [`store`](../../store) w repozytorium, w wersji z [tabeli](../../apps/README.md#published-versions). Dla systemu, który budujesz samodzielnie, `make s3-apps` kładzie pakiety w `build/s3/boot/apps`.
2. Utwórz folder `apps` w głównym katalogu karty i skopiuj plik `.app` prosto do niego. Podfoldery nie są czytane.
3. Włóż kartę i otwórz listę apek. Apka może się pojawić dopiero po minucie.

Przy pierwszym otwarciu urządzenie kopiuje apkę do pamięci flash. Potem otwiera się od razu, także bez karty.

## Usuń apkę

Skasuj plik z folderu `apps` na karcie. Kopia w pamięci flash zostaje i nadal się otwiera: [Portal USB](usb.md#pliki-z-przeglądarki) usuwa ją w oknie **Sklep**, razem z plikiem na karcie.

To, co apka zapisała, zostaje.

## Gdy w pamięci flash brakuje miejsca

Na apki jest 2,75 MB. Gdy miejsce się skończy, ustępuje apka najdłużej nieotwierana, o ile jej plik nadal leży na karcie. Przy następnym otwarciu skopiuje się znowu. Apek, które są tylko w pamięci flash, system sam nie usuwa.

## Wyjmowanie karty

Najpierw wyjdź z apki, która coś zapisuje na karcie.

- Apki otwierane wcześniej nadal działają. Pozostałe pokazują **Potrzebna karta microSD**.
- Notatki, rysunki i książki wracają razem z kartą.
- Ustawienia są w urządzeniu, nie na karcie.
