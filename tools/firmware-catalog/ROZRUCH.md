# Rozruch przed uruchomieniem pulpitu

## Zachowanie proponowane dla ADV

`Esc` pod logo otwiera krótkie menu **Rozruch**. Widać **SumiOS**, opcjonalny **Drugi system**, **Katalog i pliki** oraz **Ustawienia**. Strzałki wybierają pozycję. `Enter` ją otwiera, a `Esc` wraca. Z urządzenia z PIN-em użytkownik przechodzi najpierw przez obecne odblokowanie.

- **SumiOS** uruchamia się bez naciskania klawiszy, a także po 10 sekundach bezczynności w menu. Skrót pod logo jest aktywny przez 1,5 s lub 2 s, jeśli są dostępne inne systemy lub pliki. Do ponownego rozważenia po pomiarach pozostaje nakładanie tego czasu na sprawdzanie obrazu, aby nie dodawać oczekiwania do zwykłego startu.
- **Drugi system** jest widoczny, gdy można uruchomić już zainstalowany obraz z flash. Przez 950 ms przed przekazaniem sterowania `Esc` pozwala wrócić do wyboru. Po przekazaniu sterowania SumiOS przestaje odbierać klawisze. Reset lub ponowne włączenie wraca do SumiOS.
- **Katalog i pliki** otwiera w SumiOS wybór źródła i obsługę własnych apek. Wi-Fi jest potrzebne dopiero po wejściu w **Katalog online**. Własne pliki z karty i start z pamięci wewnętrznej są niezależne od dostępu do serwera.
- **Ustawienia** przechodzą do właściwej strony SumiOS. Z niej `Esc` wraca do wyboru, jeżeli użytkownik wszedł tędy przy starcie.

## Co robimy podobnie do Launchera

W [konfiguracji ADV](https://github.com/bmorcelli/Launcher/blob/3.1.0/boards/m5stack-cardputer/platformio.ini#L12-L31) Launcher używa [układu z aplikacją typu test](https://github.com/bmorcelli/Launcher/blob/3.1.0/support_files/custom_8Mb.csv). [Kod początkowy](https://github.com/bmorcelli/Launcher/blob/3.1.0/src/main.cpp#L226-L371) najpierw przygotowuje ekran, wejścia i listę partycji. [Enter na Cardputerze](https://github.com/bmorcelli/Launcher/blob/3.1.0/boards/m5stack-cardputer/interface.cpp#L221-L243) oznacza wybór. W [pętli startowej](https://github.com/bmorcelli/Launcher/blob/3.1.0/src/main.cpp#L365-L454) wybór otwiera menu, cyfry skracają drogę do systemów, a po czasie może wystartować wcześniej wybrany program.

[Przy wyborze konkretnego obrazu](https://github.com/bmorcelli/Launcher/blob/3.1.0/src/app_registry.cpp#L455-L481) Launcher wskazuje już istniejącą partycję OTA. [Zmienia rekord rozruchowy](https://github.com/bmorcelli/Launcher/blob/3.1.0/src/partition_table_model.cpp#L944-L1004), [zwalnia zasoby i restartuje urządzenie](https://github.com/bmorcelli/Launcher/blob/3.1.0/src/utils.cpp#L107-L145). [Pobranie na SD](https://github.com/bmorcelli/Launcher/blob/3.1.0/src/onlineLauncher.cpp#L1411-L1506) jest osobną operacją. Przejmujemy pomysł osobnych etapów pobrania, wgrania i uruchomienia. Zostawiamy własny katalog, klawisz `Esc` i domyślny start SumiOS.

## Jak działa SumiOS alpha.11

W aktualnym kodzie [loader](https://github.com/Arkazzae/SumiOS/tree/v0.1.0-alpha.11/targets/s3/boot/loader) sprawdza system. Wybranie gościa zapisuje żądanie w RTC i powoduje restart. [Wczesna decyzja](https://github.com/Arkazzae/SumiOS/blob/v0.1.0-alpha.11/targets/s3/guest/enter.c) przekazuje sterowanie do osobnego etapu gościa, zanim uruchomi się pulpit. [Obecny wybór przy zwykłym starcie](https://github.com/Arkazzae/SumiOS/blob/v0.1.0-alpha.11/targets/s3/runtime.c#L1394-L1417) odbywa się po przygotowaniu powłoki. Te ścieżki są różne. W alpha.11 dodatkowy system w pamięci nie oznacza automatycznego uruchomienia go przy włączeniu.

Do wykorzystania jest jeden dodatkowy slot. Dodatkowy system może zająć obszar B, miejsce dziennika awarii i do 36 stron apek. Będzie trzeba usunąć go przed aktualizacją SumiOS. Jeśli SumiOS działa z B, jego bezpieczne przeniesienie do A jest częścią procedury instalacyjnej. Zmiana pozycji w menu nie przenosi ani nie przepisuje binarki. Nośnik z firmware na SD służy do wgrywania. Samo wykonanie odbywa się z flash.

## Dwa programy próbne

1. `board/drive.py` steruje scenariuszami demonstracyjnymi z komputera. ADV rysuje ekrany funkcjami SumiOS, odczytuje własny wyświetlacz i wylicza wynik każdej decyzji startowej. PC sprawdza zgodność z WebAssembly. Opcjonalny tryb `--live 60` pozwala użyć klawiatury urządzenia po scenariuszu, a `--only-live --live 60` uruchamia samą część interaktywną. Podgląd nie korzysta z karty ani radia.
2. `board/standalone.py` uruchamia samodzielny program z logo, klawiaturą i menu. Przez USB wraca wyłącznie cel wyboru. Komputer nie przesyła ekranów, etykiet ani zdarzeń do tego programu. `--test` wybiera oddzielny obraz zawierający cztery sekwencje klawiszy. Bez tej opcji można nacisnąć `Esc` pod logo i użyć fizycznej klawiatury. Obecność drugiego systemu jest zasymulowana. Żadna ścieżka próbna nie otwiera ani nie uruchamia obcego programu.

Po `make ram` do skryptu dopisz `--port /dev/ttyACM0`, jeżeli to rzeczywiście port ADV. Opcja `--serial` pozwala wskazać konkretne urządzenie. Próby wymagają restartu i przerywają otwarte aplikacje. Po zakończeniu program przywraca start z dotychczasowego flash i sprawdza potwierdzenie pulpitu. Nigdy nie używaj obrazów z `private/board` jako aktualizacji lub obrazu do zapisania na flash.

## Pomiary 31 grudnia 2026

| Próba | Wynik |
| --- | --- |
| Wspólna funkcja `quick_step` skompilowana dla ESP32-S3 | 234 bajty kodu funkcji |
| Etykiety PL w postaci masek o głębi 2 bitów | 2976 bajtów |
| Bufor dla czterech linii menu w RGB565 | 1920 bajtów |
| Cały samodzielny program `selector.bin` do RAM | 18 768 bajtów obrazu, 93 408 bajtów sekcji BSS wraz z buforem planszy startowej i stosem |
| Początek programu próbnego w RAM do wyświetlenia logo | 299 121 µs, a w trzech kolejnych przebiegach po 296 587 µs |
| Próba autonomiczna na ADV | 9 wyświetleń menu, 2 okna anulowania i poprawne 4 ścieżki wyjścia |
| Pełna demonstracja na ADV | 72 klatki ze sprawdzeniem wybranych pikseli LCD, 14 zgodnych decyzji rozruchu, powrót do pulpitu |
| Test funkcji wyboru na komputerze | 9216 kombinacji flag, stanów i klawiszy |

Pomiary obejmują program w RAM. Nie obejmują uruchamiania ROM-u po podaniu zasilania, kontroli podpisu całego systemu ani startu obcego firmware. Wyniki dotyczą zaprogramowanych sekwencji testowych. W czasie prób żaden z kandydatów nie został wgrany na Cardputera.

## Granica wdrożenia

Kod `src/quick.c` zwraca zamiar. W wersji docelowej decyzja musi trafić do zweryfikowanego SumiOS. Należy zachować obecną kontrolę obrazu, wymaganie PIN-u, pierwszą konfigurację, pierwszeństwo odzyskiwania po awariach, nadzór startu i ochronę przy aktualizacji próbnej. Pełny loader alpha.11 zajmuje również miejsce na sprawdzanie podpisów, wybór A/B i ratowanie systemu. Rozmiar programu próbnego nie mówi ile zajmie całość po połączeniu. Osobno trzeba zmierzyć granice kodu i danych, czas od podania zasilania, dostępność klawiatury oraz zachowanie po zaniku zasilania. Menu nie powinno dodawać drugiego okna `Esc` w powłoce, gdy pierwsze zostało już obsłużone.
