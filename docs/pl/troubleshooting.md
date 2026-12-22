# Gdy coś nie działa

[In English](../owner/troubleshooting.md)

Znajdź komunikat albo objaw. `…` zastępuje nazwę lub liczbę.

## Instalacja przez USB

| Co widać | Co to znaczy | Co zrobić |
| --- | --- | --- |
| Przeglądarka nie pokazuje urządzenia | Kabel tylko ładuje albo urządzenie nie czeka na instalację | Weź inny kabel. Przytrzymaj `G0`, gdy podłączasz |
| **Ta przeglądarka nie ma dostępu do urządzeń USB. …** | Potrafią to tylko Chrome i Edge na komputerze | Otwórz stronę w jednej z nich |
| **Port zajmuje inny program albo karta. Zamknij go i naciśnij Zainstaluj jeszcze raz.** | Coś innego łączy się z urządzeniem | Zamknij inne karty z tą stroną i programy takie jak Arduino |
| **Zapis przerwał się w połowie, …** | W urządzeniu jest pół systemu | Przytrzymaj `G0`, gdy podłączasz, i zainstaluj ponownie. Do tego czasu się nie uruchomi |

## Ekran, klawisze i dźwięk

| Co widać | Co to znaczy | Co zrobić |
| --- | --- | --- |
| Ciemny ekran | Wygasił się sam | Naciśnij dowolny klawisz. Czas zmienisz w **Ustawienia → Ekran → Wygaszanie** |
| `G0` nic nie robi | Krótkie naciśnięcie pokazuje tylko to, co działa w tle | Przytrzymaj pół sekundy |
| Zamiast strzałek wpisują się `;` `.` `,` `/` | Jesteś w polu tekstowym | Trzymaj też `Fn` |
| Nie ma dźwięku | Głośność wynosi 0 | Naciśnij `Fn` + `M` albo `Fn` + `=` |
| **Ustaw czas w Ustawieniach** | Bateria się wyczerpała i zegar stanął | Połącz się z Wi-Fi albo otwórz **Ustawienia → Czas** |
| **Bateria słaba, …%** | Bateria jest prawie pusta | Podłącz ładowarkę |

## Aplikacje

| Co widać | Co to znaczy | Co zrobić |
| --- | --- | --- |
| **… nie odpowiada** | Aplikacja milczy od trzech sekund | Wybierz **Czekaj** albo **Zamknij**, ale wtedy niezapisane zmiany przepadną |
| **…: wystąpił błąd** | Aplikacja się wysypała, a urządzenie uruchomiło się ponownie | Wybierz **Otwórz**. Minutniki trzeba włączyć od nowa |
| **… się nie mieści** | Jest za mało wolnej pamięci RAM | Zatrzymaj radio, wyłącz Portal i spróbuj ponownie |
| **Zaktualizuj SumiOS** | Aplikacja wymaga nowszego systemu | [Zaktualizuj system](updates.md) |
| **Zaktualizuj apkę** | Aplikacja jest dla starszego systemu | Zaktualizuj ją w sklepie |

## Karta i sklep

| Co widać | Co to znaczy | Co zrobić |
| --- | --- | --- |
| **Brak karty**, choć karta jest włożona | Karta nie ma formatu FAT32 albo nie weszła do końca | [Sformatuj ją](apps.md#przygotuj-kartę). To kasuje jej zawartość |
| Na liście nie ma aplikacji z karty | Plik leży w podfolderze albo system go jeszcze nie odczytał | Przenieś go prosto do `apps`, odczekaj minutę i otwórz listę ponownie |
| **…: włóż kartę** | Tej aplikacji nikt jeszcze nie otwierał na tym urządzeniu | Włóż kartę i otwórz ją raz |
| **…: brak pliku** | Plik został usunięty albo jest uszkodzony | Skopiuj go jeszcze raz |
| **…: brak miejsca** | Pamięć flash zajmują aplikacje, które są tylko w niej | Usuń którąś w sklepie |
| **Sklep potrzebuje Wi-Fi** | W pobliżu nie ma znanej sieci | Wybierz **Ustawienia Wi-Fi** |
| **GitHub nie odpowiada** | Sieć działa, ale sklep nie odpowiada | Spróbuj później |
| **Plik na microSD** | To aplikacja z pliku, który ktoś skopiował ręcznie | [Podmień albo skasuj plik](apps.md#usuwanie-aplikacji) |
| **Plik się nie zgadza** | Pobrany plik jest uszkodzony | Nic się nie zmieniło. Spróbuj później |

## Wi-Fi i Portal

| Co widać | Co to znaczy | Co zrobić |
| --- | --- | --- |
| Na liście nie ma Twojej sieci | Działa na 5 GHz, jest ukryta albo za daleko | Włącz w routerze 2,4 GHz albo wybierz **Inna sieć** |
| **To hasło nie pasuje** | W haśle jest literówka | Popraw je i naciśnij `Enter`. Wielkość liter ma znaczenie |
| **Sieć jest poza zasięgiem** | Zniknął sygnał | Podejdź bliżej i naciśnij `Enter` |
| **Sieć nie przydzieliła adresu** | Router wpuścił urządzenie, ale nie nadał mu adresu | Uruchom router ponownie |
| **Brak znanej sieci** | Portal nie znalazł żadnej z Twoich sieci albo żadnej jeszcze nie ma | Dodaj ją w **Ustawienia → Wi-Fi** |
| **Za mało pamięci na portal** | Portal potrzebuje więcej RAM, niż jest wolne | Zatrzymaj radio i włącz Portal ponownie |
| `sumi.local` się nie otwiera | Komputer albo router nie rozpoznaje tej nazwy | Wpisz adres z cyframi z ekranu Cardputera. Sprawdź, czy oba są w tej samej sieci |
| **Ten kod nie pasuje. Sprawdź ekran Cardputera.** | Kod się zmienił albo jest w nim pomyłka | Wpisz ten, który widać teraz |
| **Za dużo prób. Spróbuj ponownie za ….** | Trzy błędne kody | Odczekaj |
| **Ekran oglądają już dwa inne okna. Spróbuję ponownie za chwilę.** | Naraz mogą patrzeć dwa | Zamknij jedno z nich |

## Aktualizacje

| Co widać | Co to znaczy | Co zrobić |
| --- | --- | --- |
| **To najnowsza wersja.** albo **Brak sieci, by szukać w internecie.**, choć aktualizacja jest na karcie | Plik leży w folderze, ma zmienioną nazwę albo nie jest nowszy | Umieść `sumios-<wersja>.update` w głównym katalogu karty pod jego własną nazwą |
| **Brak sieci, by szukać w internecie.**, gdy nie ma karty | Nie ma Wi-Fi | [Zaktualizuj z karty](updates.md#aktualizacja-z-karty) |
| **Najpierw naładuj baterię do 20%.** | Mogłaby się wyczerpać w połowie | Naładuj ją |
| **Aktualizacja jest uszkodzona.** | Plik nie skopiował się w całości | Pobierz i skopiuj go jeszcze raz |
| **Aktualizacja nie jest podpisana przez SumiOS.** | Plik nie pochodzi z tego projektu | Nie używaj go. Weź plik ze [strony wydań](https://github.com/Arkazzae/SumiOS/releases) |
| **Lista aktualizacji jest nieaktualna.** | Zegar źle chodzi albo lista straciła ważność | Ustaw czas. Jeśli to nie pomoże, zaktualizuj z karty |
| **Najpierw uruchom ponownie, potem spróbuj.** | Urządzenie nie może teraz zacząć aktualizacji | Naciśnij przycisk reset |
| **Znowu …** | Nowa wersja nie ruszyła | Używaj poprzedniej. [Co się stało](updates.md#w-trakcie-instalacji) |

Nadal nie działa? [Zgłoś to](https://github.com/Arkazzae/SumiOS/issues), najlepiej po angielsku: podaj wersję, co robisz i co widać na ekranie. Pomiń hasła i nazwy sieci.
