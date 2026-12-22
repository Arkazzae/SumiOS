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
| Zegar nie pokazuje godziny | Zasilanie było wyłączone | Otwórz [Portal USB](usb.md#pliki-z-przeglądarki) na komputerze albo **Ustawienia → Czas → Data i czas** |
| Zegar zmienia się po ustawieniu | Poprawił go komputer z otwartym Portalem | Wyłącz **Ustawienia → Czas → Ustaw automatycznie** |

## Apki

| Widzisz | Co to znaczy | Co zrobić |
| --- | --- | --- |
| Urządzenie restartuje się w trakcie apki | Apka się wysypała albo nie odpowiadała przez 15 sekund | Otwórz ją ponownie. Komunikat mówi, która to była |
| **Przerwano. Utracono niezapisane dane.** | To samo, po restarcie | Wybierz **OK** |
| **Uruchomiono ponownie po błędzie.** | Zatrzymał się sam system | Otwórz **Ustawienia → O urządzeniu → Ostatni błąd** i przepisz go do zgłoszenia |
| **Potrzebna karta microSD** | Apka nie była jeszcze otwierana na tym urządzeniu | Włóż kartę i otwórz ją raz |
| **Karta microSD nie jest w FAT32** | Karta ma inny format | [Sformatuj ją](apps.md#przygotuj-kartę). To ją wyczyści |
| **Nie z oficjalnego źródła** | Pakiet nie jest z projektu albo pochodzi z innej kompilacji | [Weź pakiet](apps.md#apka-z-karty) dla swojej wersji |
| **Wymaga nowszego systemu** | Apka potrzebuje nowszego SumiOS | [Zainstaluj nowszy](updates.md) |
| **Zrobiona dla starszego systemu** | Apka jest za stara | [Weź nowszy pakiet](apps.md#apka-z-karty) |
| **Pamięć zajęta. Spróbuj ponownie.** | Coś jeszcze nie zwolniło pamięci | Poczekaj chwilę i otwórz apkę ponownie |
| Apki z karty nie ma na liście | Plik jest w podfolderze albo jeszcze niewczytany | Włóż go prosto do `apps`, poczekaj minutę i otwórz listę ponownie |
| Apka sieciowa niczego nie pobiera | Nie ma jeszcze Wi-Fi | Nic się nie da zrobić |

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
| **Portal USB niedostępny** | Komputer nie przyjął połączenia sieciowego w 30 sekund | Użyj kabla z danymi i komputera ze sterownikiem CDC-NCM |

Nadal nie działa? [Zgłoś problem](https://github.com/Arkazzae/SumiOS/issues): podaj wersję, co robiłeś i co widać na ekranie. Haseł nie wklejaj.
