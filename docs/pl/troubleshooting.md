# Gdy coś nie działa

[In English](../owner/troubleshooting.md)

Znajdź komunikat albo to, co widzisz.

## Ekran, klawisze i dźwięk

| Widzisz | Co to znaczy | Co zrobić |
| --- | --- | --- |
| Ciemny ekran | Sam się wygasił | Naciśnij dowolny klawisz. Czas zmienisz w **Ustawienia → Ekran → Wygaszanie** |
| Klawisze piszą `;` `.` `,` `/`, a nie strzałki | Jesteś w polu tekstowym | Przytrzymaj też `Fn` |
| `Fn` + `-` nic nie robi | Jesteś w apce | Naciśnij `G0` i tam zmień głośność |
| Brak dźwięku | Głośność jest na zero | Na ekranie głównym naciśnij `Fn` + `M` albo `Fn` + `=` |
| Zegar nie pokazuje godziny | Zasilanie było wyłączone i nie ma sieci | [Połącz się z siecią](wifi.md#połącz-się-z-siecią) albo otwórz [Portal USB](usb.md#pliki-z-przeglądarki) na komputerze albo **Ustawienia → Czas → Data i czas** |
| Zegar zmienia się po ustawieniu | Poprawił go komputer z otwartym Portalem | Wyłącz **Ustawienia → Czas → Ustaw automatycznie** |

## Apki

| Widzisz | Co to znaczy | Co zrobić |
| --- | --- | --- |
| Urządzenie restartuje się w trakcie apki | Apka się wysypała albo nie odpowiadała przez 15 sekund | Otwórz ją ponownie. Komunikat mówi, która to była |
| **Przerwano. Utracono niezapisane dane.** | To samo, po restarcie | Wybierz **OK** |
| **Uruchomiono ponownie po błędzie.** | Zatrzymał się sam system | Otwórz **Ustawienia → O urządzeniu → Ostatni błąd** i przepisz go do zgłoszenia |
| **Potrzebna karta microSD** | Apka nie była jeszcze otwierana na tym urządzeniu | Włóż kartę i otwórz ją raz |
| **Karta microSD nie jest w FAT32** | Karta ma inny format | [Sformatuj ją](apps.md#przygotuj-kartę). To ją wyczyści |
| **Zobacz Ustawienia, O urządzeniu, Aplikacje spoza SumiOS.** | Apka nie jest z projektu, a takie apki są wyłączone | [Włącz je](apps.md#apki-spoza-sumios), jeśli jej ufasz |
| **Tej wersji nie ma na liście Sklepu. Zaktualizuj ją tam.** | To stara wersja apki ze Sklepu albo pakiet z innego miejsca pod jej nazwą | Zaktualizuj apkę w Sklepie. Jeśli nie ma aktualizacji, wybierz **Usuń** i zainstaluj ją ponownie. Jeśli komunikat zostanie, usuń jej plik z folderu `apps` na karcie. O własnych kompilacjach przeczytasz w [apkach spoza SumiOS](apps.md#apki-spoza-sumios) |
| **Nie z oficjalnego źródła** | Kopia w pamięci flash jest uszkodzona | Otwórz apkę ponownie z włożoną kartą albo zainstaluj ją ze Sklepu |
| Apka ponownie pyta o zgodę | Jej plik się zmienił, doszło po niej 31 nowszych albo to stara wersja apki ze Sklepu | Zaktualizuj ją w Sklepie albo [zezwól](apps.md#apki-spoza-sumios) jeszcze raz, jeśli ufasz nowemu plikowi |
| **Wymaga nowszego systemu** | Apka potrzebuje nowszego SumiOS | [Zainstaluj nowszy](updates.md) |
| **Zrobiona dla starszego systemu** | Apka jest za stara | [Weź nowszy pakiet](apps.md#apka-z-karty) |
| **Pamięć zajęta. Spróbuj ponownie.** | Coś jeszcze nie zwolniło pamięci | Poczekaj chwilę i otwórz apkę ponownie |
| Apki z karty nie ma na liście | Plik jest w podfolderze albo jeszcze niewczytany | Włóż go prosto do `apps`, poczekaj minutę i otwórz listę ponownie |
| **To hasło nie pasuje** | Sieć odrzuciła hasło | Wpisz je jeszcze raz. Wielkość liter ma znaczenie |
| **Sieć jest poza zasięgiem** | Jest za daleko, działa tylko na 5 GHz albo [SumiOS takiej nie obsługuje](wifi.md) | Podejdź bliżej albo użyj sieci 2,4 GHz |
| **Sieć nie przydzieliła adresu** | Router nie odpowiedział | Uruchom router ponownie |
| Apka niczego nie pobiera | W zasięgu nie ma zapisanej sieci albo **Wi-Fi** jest wyłączone | Zajrzyj do **Ustawienia → Wi-Fi**, potem spróbuj ponownie w apce |

## Karta i USB

| Widzisz | Co to znaczy | Co zrobić |
| --- | --- | --- |
| **Brak karty**, choć karta jest w środku | Karta nie jest w FAT32 albo nie jest dopchnięta | [Sformatuj ją](apps.md#przygotuj-kartę) |
| **Karta przestała odpowiadać** | Wyjęto ją albo przestała odpowiadać w trybie pendrive | **Wyjmij ją i włóż jeszcze raz** |
| **Zapis został przerwany** | Kabel lub dysk przestały działać, gdy komputer zapisywał | **Sprawdź kartę w komputerze** |
| **Na karcie nie ma SUMIOS.S3U.** | Brakuje aktualizacji albo jest w folderze | [Skopiuj ją](updates.md#podpisana-aktualizacja-z-karty) prosto na kartę |
| **SUMIOS.S3U nie jest poprawną aktualizacją.** | Plik jest uszkodzony albo nie podpisano go dla tego systemu | Skopiuj go jeszcze raz |
| **Karta jest zajęta** | Trzyma ją apka albo muzyka | Zamknij ją i spróbuj ponownie |
| **USB nie działa** | Port się nie uruchomił | Spróbuj innego kabla, potem uruchom ponownie |
| **Zakończ Portal: Ustawienia, Portal, Esc** | Portal wciąż działa w tle, a to nie może działać razem z nim | **Ustawienia → Portal → Portal USB**, potem `Esc` |
| **Najpierw wyłącz Portal Wi-Fi w Ustawieniach** | To samo, gdy Portal działa przez Wi-Fi | **Ustawienia → Portal → Portal Wi-Fi** |
| **Ta sieć nie ma hasła** | Portal Wi-Fi nie działa tam, gdzie każdy mógłby go podejrzeć | Połącz się z siecią z hasłem albo użyj [kabla](usb.md#pliki-z-przeglądarki) |
| **Portal USB niedostępny** | Komputer nie przyjął połączenia sieciowego w 30 sekund | Użyj kabla z danymi i komputera ze sterownikiem CDC-NCM |

Nadal nie działa? [Zgłoś problem](https://github.com/Arkazzae/SumiOS/issues): podaj wersję, co robiłeś i co widać na ekranie. Haseł nie wklejaj.
