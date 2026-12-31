# Prowadzenie własnego katalogu

## Przyjęcie konkretnej wersji

1. Opiekun dodaje kandydata z wersją, identyfikatorem, źródłem, nazwą pliku, rozmiarem i SHA-256 wydania autora. Rejestr wskazuje model ADV, wersję i commit SumiOS. Źródła służą wyłącznie do pracy redakcji. Zmiana binarki wymaga nowej próby.
2. Zapisuje oryginalny plik w `private/` pod dokładną nazwą. `make inspect` sprawdza zgodność rozmiaru i SHA-256, przepuszcza te same bajty przez czytnik i instalator SumiOS na wirtualnej pamięci flash, porównuje zawartość i sprawdza przywrócenie tablicy partycji po usunięciu. Błąd kończy sprawdzanie lub wyklucza pozycję. Wynik techniczny nie dowodzi, że program działa.
3. Zespół ocenia źródło, ewentualne zapisy poza przydzielonym obszarem, obsługę partycji i prawo do dalszej dystrybucji. Obcy firmware ma dostęp do całej pamięci, także do zapisanych haseł. Do testów nadaje się wydzielony ADV bez prywatnych danych i z kopią umożliwiającą przywrócenie.
4. Tester uzupełnia [wzór protokołu](reports/template.json) jako `reports/<sha256>.json`. Potwierdza wgranie, dwa starty, ekran, klawiaturę, główną funkcję programu, kartę, reset do SumiOS, zachowanie danych, usunięcie gościa i odzyskanie miejsca na aktualizację. Wpisuje datę, wynik, identyfikator testera i podstawę redystrybucji. Częściowy sukces pozostaje w kolejce.
5. Po akceptacji przez opiekuna `approved` ma wartość `true`. Ponowny `make inspect` buduje listę dla odbiorcy. Wycofany SHA-256 oraz wpis `reference` nie pojawią się nawet przy wypełnionym protokole. Do ponownego rozpowszechniania trzeba podnieść `sequence`. Materiały testowe i źródła zewnętrzne nie trafiają do danych urządzenia.

Skrypt sprawdza kompletność oświadczeń. Odpowiedzialność za prawdziwość raportu i warunki licencji pozostaje po stronie opiekuna. Publikacja wymagałaby zatwierdzenia zmian oraz osobnego podpisania. W prototypie nie ma produkcyjnego serwera, kluczy ani operacji publikacji.

## Interfejs planowany dla urządzenia

Urządzenie zna jeden host SumiOS. Ścieżki są względne wobec tego hosta. Żadna pozycja nie zawiera adresu katalogu zewnętrznego ani dowolnego adresu do pobrania.

| Żądanie | Znaczenie |
| --- | --- |
| `GET /firmware/v1/cardputer-adv/catalog.json` | Mała lista do 64 KiB. Po stronie urządzenia możliwe jest czytanie strumieniowe |
| `GET /firmware/v1/cardputer-adv/catalog.json.sig` | Oddzielny podpis dokładnych bajtów listy z rozróżnieniem jej przeznaczenia |
| `GET /firmware/v1/images/<sha256>.bin` | Zatwierdzony obraz. Nazwa na serwerze wynika ze skrótu |
| `/firmware/<id>-<wersja>.bin` | Lokalny plik na karcie. W przypadku kolizji z innym plikiem zapytaj o zmianę nazwy |

### Przed udostępnieniem

- Wykorzystać istniejące mechanizmy zaufania i sprawdzania podpisów SumiOS z osobnym zakresem podpisu katalogu firmware. Zdefiniować numerację, termin ważności i wersję schematu. Zbudować kontrolę po stronie CI, która odrzuca ten sam numer z inną zawartością lub numer niższy od opublikowanego. Na urządzeniu odrzucać podmianę, starszy numer, zły podpis, zły model i niezgodną wersję. Przetestować zachowanie przy braku wiarygodnego czasu. Nie uznawać pliku za zatwierdzony przez samą obecność na SD.
- Akceptować jedynie połączenie z ustalonym hostem przez HTTPS, bez przekierowań do obcych źródeł. Listę i podpis pobierać samodzielnie. Nie wysyłać identyfikatora sprzętu ani nazw lokalnych plików. Przy błędzie pokazać ponowną próbę i opcję **Wgraj z karty**.
- Przed zapisem sprawdzić miejsce i wyłączność dostępu do karty. Użyć tymczasowej nazwy bez końcówki `.bin`. Sprawdzić rozmiar, SHA-256 i wynik czytnika `guest_file_*`, domknąć zapis i ponownie zweryfikować zapisany plik przed nadaniem nazwy końcowej. Przerwanie nie może zastąpić istniejącego pliku. Zmiana karty unieważnia odczyt i zgodę.
- Przy każdym wejściu do instalacji ponownie odczytać wybrany plik z karty. Zweryfikować status wycofania, jeśli dostępne są wcześniejsze podpisane dane. Używać obecnej ścieżki `guest_place`, `s3_apps_yield`, `guest_install_*` oraz sprawdzenia tożsamości drugiego odczytu. Do powiązania z katalogiem potrzebny jest również skrót całego pliku. Odłączona karta i brak internetu nie mogą prowadzić do automatycznego wgrania.
- Nie rozciągać zgód z pakietów `.app` na `.bin`. Własne apki zachowują aktualne ograniczenia kont, identyfikacji kompilacji i dostępu do serwerów. Kolejna kompilacja pyta ponownie. Zgoda na nową apkę nie powinna automatycznie wyłączać pytań dla następnych.
