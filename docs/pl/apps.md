# Aplikacje i karta

[In English](../owner/apps.md)

## Przygotuj kartę

SumiOS działa bez karty. Potrzebują jej notatki, rysunki, książki, kalendarz i nowe aplikacje.

1. Sformatuj kartę microSD na komputerze jako FAT32. To kasuje jej zawartość. Karty większe niż 32 GB są zwykle sprzedawane z exFAT, którego SumiOS nie czyta.
2. Włóż kartę i otwórz **Ustawienia → O urządzeniu**. W wierszu **Karta** widać wolne miejsce.

Jeśli karta jest w środku, a wiersz pokazuje **Brak karty**, zwykle winny jest format.

## Aplikacja ze sklepu

Sklep potrzebuje [Wi-Fi](wifi-and-portal.md#połącz-z-wi-fi). To kafelek **Sklep** pod koniec listy aplikacji.

1. Wybierz aplikację i naciśnij `Enter`.
2. Wybierz **Zainstaluj na microSD**, a bez karty **Zainstaluj w pamięci flash**. Flash to pamięć wbudowana w Cardputera.
3. Wybierz **Otwórz**.

Przy aplikacjach, które można zaktualizować, widać **Nowa wersja**. Gdy są co najmniej dwie, na górze pojawia się **Zaktualizuj wszystkie**. Zaktualizowana aplikacja zostaje tam, gdzie była.

W sklepie są tylko aplikacje projektu SumiOS.

## Aplikacja z pliku

Tu Wi-Fi nie jest potrzebne.

1. W głównym katalogu karty utwórz folder `apps`.
2. Skopiuj plik `.app` prosto do niego. Do podfolderów system nie zagląda.
3. Włóż kartę i otwórz listę aplikacji. Nowa aplikacja może się pojawić dopiero po minucie.

Za pierwszym razem urządzenie kopiuje aplikację do pamięci flash i pokazuje **Kopiuję z karty…**. Potem aplikacja otwiera się od razu, także bez karty. Gdy wgrasz na kartę nowszy plik, zastąpi on kopię przy następnym otwarciu.

Aplikacja może odczytać i zmienić wszystko na urządzeniu i na karcie, także zapisane hasła. Kopiuj pliki tylko od osób, którym ufasz.

> Następne wydanie: otwierają się tylko aplikacje projektu. Przy innych widać **Nie z oficjalnego źródła**.

## Usuwanie aplikacji

| Skąd jest aplikacja | Jak ją usunąć |
| --- | --- |
| Ze sklepu | **Sklep**, aplikacja, **Usuń** |
| Z pliku skopiowanego na kartę | Skasuj plik z folderu `apps`. Sklep tego nie zrobi i pokaże **Plik na microSD** |

W obu przypadkach dane zapisane przez aplikację zostają.

Po skasowaniu pliku w pamięci flash może zostać kopia, więc aplikacja nadal się otwiera. Jeśli to aplikacja projektu, usuniesz tę kopię w sklepie przez **Usuń**. Kopia każdej innej zostanie, dopóki [nie zainstalujesz SumiOS od nowa](README.md#instalacja).

## Gdy w pamięci flash brakuje miejsca

Na aplikacje jest 2,75 MB. Gdy miejsce się skończy, zwalnia je ta, której najdłużej nikt nie otwierał, o ile jej plik nadal jest na karcie. Przy następnym otwarciu skopiuje się ponownie. Aplikacji, które są tylko w pamięci flash, system sam nie usuwa.

Jeśli nic nie może zwolnić miejsca, zobaczysz **…: brak miejsca**. Usuń wtedy którąś aplikację w sklepie.

## Wyjmowanie karty

Najpierw wyjdź z aplikacji, która coś na niej zapisuje.

- Aplikacje otwierane wcześniej nadal działają. Przy pozostałych zobaczysz **…: włóż kartę**.
- Notatki, rysunki i książki wrócą razem z kartą.
- Ustawienia i sieci Wi-Fi są w urządzeniu, nie na karcie.
