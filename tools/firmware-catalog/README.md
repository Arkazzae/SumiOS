# Wybór systemu i katalog firmware SumiOS

To projekt kolejnego kroku po alpha.11. Otwórz [index.html](index.html) z paczki w przeglądarce. Po pobraniu samych źródeł zbuduj stronę poleceniem `make` w tym katalogu. Makieta działa bez serwera i ma wbudowane polskie ekrany SumiOS. Zewnętrzne odnośniki w wynikach otwierają strony autorów po kliknięciu.

## Jak sprawdzić projekt

1. Wybierz **Symuluj rozruch**. Pod logo SumiOS naciśnij `Esc`. Otworzy się **Rozruch**. Brak wyboru uruchamia SumiOS.
2. **Katalog i pliki → Katalog online** otwiera listę sieci, jeśli brakuje połączenia. Wybierz sieć, a wrócisz do katalogu. Pozycje „Orbita”, „Fala” i „Piksel” to fikcyjne przykłady.
3. Wybierz **Pobierz → Później**, rozłącz Wi-Fi i otwórz **Wgraj z karty**. Wybierz zapisany plik. Przed wgraniem zobaczysz zajęte miejsce, wpływ na apki i ostrzeżenie o dostępie do danych. Do rozpoczęcia zapisu potrzebna jest osobna zgoda.
4. Po **Uruchom** możesz jeszcze nacisnąć `Esc`, gdy widać „Start za chwilę”. Po przekazaniu sterowania obsługę klawiatury przejmuje drugi system. Do SumiOS wrócisz przez reset.
5. W **Własnych apkach** wybierz `stoper.app`. Włączanie apek spoza Sklepu i zgoda na daną kompilację to dwa osobne kroki.
6. Wybierz **Wyniki testów → Pokaż w symulatorze**, aby zobaczyć zawartość rzeczywistego szkicu listy. Pozycje oczekujące na testy nie pojawią się w katalogu.

Symulowane są połączenia, pobrania, zmiany na karcie, wgranie, start gościa i zgody. Kontrola lokalnego pliku przez **Sprawdź własny plik** korzysta z kodu C SumiOS skompilowanego do WebAssembly. Dla `.bin` odtwarza pierwszy odczyt i plan miejsca, dla `.app` sprawdza nagłówek, rozmiar i CRC. Przeglądarka zachowuje w symulacji nazwę, rozmiar, wynik i SHA-256. Nigdy nie uruchamia zawartości. Zgodność z API, polityka apek z kontami, uprawnienia sieciowe oraz autentyczność wydań wymagają weryfikacji na urządzeniu.

## Dwie drogi do pliku

| Co wybieram | Skąd pochodzi plik | Co jest potrzebne |
| --- | --- | --- |
| Katalog online | Własna podpisana lista SumiOS i własny serwer plików | Wi-Fi do listy, karta do zapisania pliku |
| Wgraj z karty | Samodzielnie skopiowany `/firmware/*.bin` lub wcześniejsze pobranie | Karta, bez internetu i bez wpisu w katalogu |
| Własne apki | Pakiet SumiOS `/apps/*.app` | Karta, dotychczasowe zasady zgód |
| Uruchom drugi system | Obraz już zainstalowany w pamięci flash | Bez karty i bez Wi-Fi |

Wybór **Wgraj z karty** czyta tylko lokalne pliki. Nigdy nie dopisuje pozycji do naszej listy. Samo pobranie nie zmienia systemu startowego. Start zainstalowanego systemu nie kopiuje pliku po raz kolejny. Traktuj nazwy i rozszerzenia jako wskazówki. Liczy się zweryfikowana zawartość.

## Kto decyduje o katalogu

- [candidates.json](candidates.json) jest kolejką redakcji. Zawiera wskazanie wersji, pliku, rozmiaru i skrótu z wydania autora. Nie jest listą pokazywaną na urządzeniu.
- [report.json](report.json) zawiera wyniki pierwszego odczytu, wgrania i usunięcia na modelu 8 MiB flash. Używa kodu SumiOS z commitu `3a670813`. Podczas testu nie wykonano kodu żadnego z kandydatów.
- [catalog.json](catalog.json) to **niepodpisany szkic** dla urządzenia. Obecnie jest pusty. [Zasady przyjmowania wersji](KATALOG.md) opisują wymagany protokół z urządzenia i plan dystrybucji.

| Kandydat | Plik | Flash po wgraniu | Strony apek | Kolejny krok |
| --- | ---: | ---: | ---: | --- |
| [M5Stack User Demo ADV V0.4](https://github.com/m5stack/M5Cardputer-UserDemo/releases/tag/ADV-V0.4) | 2 701 024 B | 2 662 400 B | 2 | Pierwsza próba na osobnym ADV |
| [MicroHydra v2.6-preview](https://github.com/echo-lalia/MicroHydra/releases/tag/v2.6-preview) | 2 433 920 B | 4 915 200 B | 36 | Autor podaje częściową obsługę ADV. Sprawdzić również zapis danych |
| [Launcher 3.1.0](https://github.com/bmorcelli/Launcher/releases/tag/3.1.0) | 1 386 928 B | 1 343 488 B | 0 | Tylko porównanie. Drugi instalator może zmieniać układ flash |

Jedna strona to 64 KiB. Liczba stron nie określa liczby usuwanych aplikacji. Zależy ona od rozmieszczenia apek i tego, które mają kopie. Pliki źródłowe kandydatów pozostają poza paczką.

## Rozruch

[Opis lekkiego menu, pomiary na ADV i porównanie z Launcherem](ROZRUCH.md) wyjaśniają co działa w RAM i jak podłączyć menu do zweryfikowanego SumiOS. Pliki tego prototypu nie wchodzą do alpha.11. [Założenia wyglądu](ui/projekt.md) opisują warstwę wizualną.

## Powtarzanie prób

Umieść katalog w `tools/firmware-catalog` lub `build/katalog-firmware` w repozytorium SumiOS. Przy innej lokalizacji ustaw `SUMIOS_ROOT` na bezwzględną ścieżkę do źródeł SumiOS. Jako punkt odniesienia wykorzystano tag `v0.1.0-alpha.11`. Potrzebne są Python 3, kompilator C, Node.js, Clang z wasm-ld i Make. Test przeglądarkowy dodatkowo używa Playwright z Chromium, testy RAM wymagają narzędzi Xtensa i pyserial.

| Polecenie w tym katalogu | Wynik |
| --- | --- |
| `make` | Samodzielny `index.html` z zapisanych wyników i kodu urządzenia |
| `make test` | Testy reguł katalogu, rozruchu, rysowania i nawigacji. Testy z oryginalnymi plikami są opcjonalne |
| `make inspect` | Powtórzenie analizy wszystkich kandydatów umieszczonych lokalnie w `private/` i odnowienie obu wynikowych JSON-ów |
| `make browser` | Testy kliknięć, błędnych plików i siedmiu szerokości ekranu w trybie offline |
| `make ram` | Budowa prób RAM, bez łączenia z urządzeniem |
| `python3 -B board/drive.py` | Próba przebiegu menu na komputerze |
| `make bundle` | Paczka ze stroną i źródłami bez oryginalnych obrazów i danych z urządzenia |

Źródła i materiały SumiOS obejmuje [MIT](LICENSE). Ekrany używają Inter na zasadach [SIL Open Font License](Inter-OFL.txt). Prawa do oprogramowania wskazanego w kolejce należą do jego twórców.
