# Apki i karta

[In English](../owner/apps.md)

## Przygotuj kartę

SumiOS działa bez karty. Potrzebują jej notatki, rysunki, książki, kalendarz, muzyka i pliki niektórych apek.

1. Sformatuj kartę microSD na komputerze jako FAT32. To kasuje jej zawartość. Karty większe niż 32 GB są zwykle sprzedawane z exFAT, którego SumiOS nie czyta.
2. Włóż kartę i otwórz **Ustawienia → O urządzeniu**. W wierszu **Karta** widać wolne miejsce.

Jeśli karta jest w środku, a wiersz pokazuje **Brak karty**, zwykle winny jest format.

## Apki, które dostajesz

Po świeżej instalacji masz Zegar, Kalkulator, Kody QR, Poziomicę, Klawiaturę i mysz oraz Węża. Resztę pobierzesz w Sklepie na microSD albo, bez karty, do pamięci flash. Aktualizacja systemu zachowuje zainstalowane apki.

- [Nocne niebo](../../apps/nightsky) działa offline. Sprawdź zegar i wybierz miejsce klawiszem `P`. Naciśnij `C` i odłóż Cardputera na dwie sekundy. Skieruj górną krawędź w stronę Księżyca lub wybierz strzałkami inny widoczny obiekt i wyceluj w niego. Gdy znaczniki się pokryją, naciśnij `Enter`. Teraz obracaj urządzenie, a mapa będzie podążała za ruchem. `F` wyszuka obiekt i pokaże kierunek. Jeśli mapa się przesunie, wciśnij ponownie `C` i popraw ustawienie. Strzałki wracają do ręcznego przeglądania mapy.
- Krokomierz działa bez karty. Klawisz `B` włącza lub wyłącza liczenie w tle, również po wygaszeniu ekranu. Początkowo jest wyłączone. Aktywny czujnik zużywa więcej energii. Spacja zatrzymuje lub wznawia liczenie w obu trybach. `R` i `Enter` zerują wynik. Przy ustawionej dacie kroki liczą się od początku dnia. Dystans zakłada 75 cm na krok. Wyłączenie zasilania może kosztować ostatnią minutę kroków.
- [Latarka](../../apps/torch) zaczyna od białego światła o pełnej jasności. Klawiszami `←` i `→` wybierasz światło białe, ciepłe lub czerwone, a `↑` i `↓` zmieniają jasność w dziesięciu krokach. Podpowiedzi znikają po dwóch sekundach. `Enter` gasi lub zapala światło. Po wyjściu przez `Esc` wraca zwykła jasność. Jeśli masz ustawiony PIN, ekran nadal wygasza się po wybranym czasie.
- W Plikach naciśnij `Enter` na książce EPUB, by otworzyć ją w Czytniku. Plik TXT otworzy się w edytorze. Aby przeczytać go w Czytniku, naciśnij `Tab` i wybierz **Otwórz w: Czytnik**. Z książki wrócisz do tego samego pliku klawiszem `Esc`. Jeśli brakuje Czytnika lub wymaga on aktualizacji, `Enter` otworzy jego stronę w Sklepie.
- W Plikach naciśnij `Enter` na pliku MP3, filmie SVI lub grze, by otworzyć Muzykę, Wideo lub odpowiedni emulator. Pliki mogą leżeć w dowolnym folderze na karcie. Naciśnij `Esc`, by wstrzymać grę, a potem wybierz powrót. Zapisy zostają obok gry.
- Na obrazie BMP lub talii TSV naciśnij `Tab` i wybierz aplikację do rysowania lub fiszki. `Enter` nadal otwiera podgląd obrazu lub tekst w Plikach. Jeśli obraz jest poza folderem `/drawings`, zmiany trafią do kopii w tym folderze. Oryginał pozostanie bez zmian.
- Pliki otwierają JPEG, PNG, BMP i pierwszy obraz z GIF-a. `←` i `→` przechodzą do następnego w folderze, `+` i `-` zmieniają powiększenie, a strzałki przesuwają powiększony obraz. `Enter` pokazuje jego rozmiar, `Esc` wraca do listy. PNG może mieć do około 2200 pikseli szerokości z przezroczystością i 2900 bez niej. WebP i HEIC się nie otworzą.
- Fiszki mają przykładową talię. Własne pliki UTF-8 umieść w `/flashcards/*.tsv`. W każdym wierszu oddziel pytanie od odpowiedzi tabulatorem. Limit to 256 kart i 30 KiB na talię. `Enter` odsłania odpowiedź, `←` dodaje pytanie do powtórki, a `→` oznacza je jako opanowane.
- Włóż kartę microSD, połącz się z Wi-Fi i w Mapie 1.5 wciśnij `D`. Wpisz nazwę miejscowości i naciśnij `Enter`. Strzałkami wybierz wynik, naciśnij `Enter` i wybierz centrum lub całe miasto. Naciśnij `Enter`. Dla całego miasta apka najpierw sprawdzi granice. Strzałkami wybierz mapę poglądową, dokładną (domyślną) lub maksymalną. Przy każdej widać szacowany rozmiar pliku na microSD. Sprawdź zasięg i wolne miejsce. Naciśnij `Enter`, żeby pobrać mapę, lub `Esc`, żeby wrócić. W trakcie pobierania widać ilość danych przesłanych przez Wi-Fi, a po zapisie rozmiar pliku. Przy dużych mapach apka poprosi o wciśnięcie `Enter` przed pobraniem kolejnej części. Jeśli brakuje granic, `Esc` pozwala wrócić do wyboru centrum. Zapisane pliki `.smap` z `/maps/` działają offline. Na mapie całego miasta klawisze `WASD` przesuwają widok o cały fragment. Pobieranie wymaga firmware z obsługą odbierania danych HTTPS porcjami. Nadal możesz otwierać [mapy BMP](../../apps/map/README.md). Strzałki przesuwają mapę, `+` i `-` zmieniają skalę. `Enter` zapisuje pinezkę, `P` do niej wraca, `C` centruje mapę. `I` pokazuje współrzędne kursora na mapach z danymi geograficznymi. Mapa nie korzysta z GPS.
- Wideo 2.0 czyta `/video/*.svi`. Na komputerze z FFmpeg i ffprobe uruchom `python3 tools/video.py film.mp4 film.svi`. Skopiuj wynik do `/video` na karcie. Domyślne ustawienia to 240×135 i 24 kl./s. Możesz dodać `--fps 30` i napisy `--srt film.srt` w UTF-8. Działają też starsze pliki SVI1. `Enter` wznawia ostatni film, `0` wraca na początek. Spacja zatrzymuje lub wznawia, strzałki przewijają o pięć sekund, `M` wycisza, `S` przełącza napisy, a `F` pokazuje liczbę klatek na sekundę. Na liście filmów naciśnij `B`, aby odtworzyć wybrany plik bez dźwięku z maksymalną prędkością. Naciśnij `B` ponownie albo poczekaj do końca filmu, aby zobaczyć średni wynik.
- Wikipedia otwiera się od razu na wyszukiwarce i do szukania potrzebuje [Wi-Fi](wifi.md). Wpisz temat, wybierz artykuł klawiszem `Fn` ze strzałkami i naciśnij `Enter`. `Enter` w pustym polu otwiera losowy artykuł, a `Tab` zmienia język Wikipedii. W artykule strzałki przewracają strony, a `Enter` pokazuje spis treści. Gdy w urządzeniu jest karta, każdy artykuł zostaje w folderze `/wiki` i możesz go czytać bez sieci. Bez karty z długiego artykułu zobaczysz początek, około 24 KB. Apka przeszukuje też Twoje pliki `.swk` z folderu `/wiki`. Jak je zrobić, mówi [strona apki](../../apps/wikipedia/README.md) (po angielsku).
- [Sumi Browser](../../apps/browser/README.md) potrzebuje karty microSD i zgody na dostęp do dowolnych stron HTTPS oraz wysyłanie formularzy i cookies. Wpisz domenę lub frazę i naciśnij `Enter`. Frazy trafiają do wyszukiwarki Mwmbl. `↑` i `↓` przechodzą między linkami i przewijają tekst, a `←` i `→` przewijają o cały ekran. `Tab` przeskakuje do następnego linku. Pasek u góry pokazuje, dokąd prowadzi wybrany link, zanim otworzysz go klawiszem `Enter`. `Esc` wraca do poprzedniej strony. Klawiszem `B` dodasz lub usuniesz zakładkę, klawiszem `L` zmienisz adres, a klawiszem `C` włączysz lub wyłączysz kolory strony. `Enter` na polu pozwala je wypełnić, a na przycisku wysyła formularz. Cookies znikają po zamknięciu przeglądarki. Klawiszem `K` na stronie zachowasz cookies tej witryny albo je usuniesz. Strona, która bez JavaScriptu jest pusta, sama uruchamia swoje skrypty, a klawisz `J` uruchamia je na każdej innej. Duże serwisy mogą być dla urządzenia za ciężkie.
- Sushi rozgryza zakodowany tekst: Base64, gzip, JSON, tokeny, przesunięty alfabet. Wpisz lub wybierz dane i naciśnij `Enter`, żeby wykonać podpowiedziany krok, albo `Tab`, żeby zobaczyć wszystkie operacje. **Wygeneruj** tworzy hasła, PIN-y, klucze i UUID. Wynik podasz jako kod QR, zapiszesz na karcie albo wpiszesz w komputerze, dla którego Sushi jest klawiaturą USB lub Bluetooth. Komputer musi mieć układ amerykański albo polski (programisty). Nic się nie wpisze, dopóki nie naciśniesz `Enter` na ekranie, który pokazuje komputer. Historia leży na karcie jako zwykły tekst, także wygenerowane hasła, więc przeczyta ją każdy, kto ma kartę. Klawisze opisuje [strona apki](../../apps/sushi/README.md) (po angielsku).
- Żeby wysłać do Sushi tekst z komputera, otwórz w apce **Z komputera**. Potem użyj okna **Sushi** w [Portalu](../portal.md#in-the-browser) (po angielsku) albo polecenia `sumi put notatka.txt /sushi/inbox.txt` z programu [sumi](../../tools/sumi/README.md). Polecenie zastępuje tekst, który jeszcze czeka. W całości wchodzi do 8 KB.

Listy plików Fiszek, Mapy i Wideo pokazują do 32 plików. Po zmianie karty odśwież listę klawiszem `R`.

Pogoda, Sumi Browser, Wiadomości, Nami, Chat, Poczta, FTP, GitHub, Docker, SSH, VPN i stacje radiowe potrzebują [Wi-Fi](wifi.md). Mapa potrzebuje połączenia tylko do wyszukiwania i pobierania, a Wikipedia do wszystkiego, czego nie ma jeszcze na karcie.

Książki w formacie EPUB i TXT skopiuj do folderu `/books`. Czytnik najpierw sprawdza UTF-8. W starszych plikach TXT próbuje rozpoznać Windows-1250 lub Windows-1251. Przy bardzo krótkim tekście może się pomylić. Jeśli widzisz niewłaściwe litery, zapisz plik w UTF-8 i ponownie skopiuj go na kartę.

## Emulatory

Włóż kartę microSD i w Sklepie wybierz **Zainstaluj na microSD**. Przy [instalacji ręcznej](#apka-z-karty) pliki `.app` emulatorów trafiają do `/apps`. Gry umieść w osobnych folderach z tabeli poniżej.

Natywne gry znajdziesz pod kafelkiem **Gry**. Otwórz **Emulatory**, wybierz okładkę konsoli i naciśnij `Enter`.

<img src="../../tests/screens/emulators-gameboy-pl.png" width="240" alt="Game Boy na liście emulatorów">

Każda aplikacja zawiera [wbudowaną grę](../../games/README.md). Naciśnij `Enter` na pierwszej pozycji listy. Jeśli pojawi się ekran tytułowy, naciśnij `Enter` ponownie.

- W Orbit Rush na NES-a sterujesz statkiem za pomocą strzałek. Przytrzymaj `X`, żeby włączyć tarczę. Złote kryształy ją ładują.
- W grze Flux Flip na Game Boya klawiszem `X` zmieniasz kierunek grawitacji. Omijaj kolce i zbieraj diamenty.
- W Glow Tide na PICO-8 steruj rybką strzałkami i zbieraj perły. Kiedy niebieski pasek się zapełni, naciśnij `Z` lub `X`, żeby odpędzić meduzy.
- W Sun Run na GBA leć w górę lub w dół, żeby zebrać dziewięć kryształów z rzędu.
- W Sky Post na SNES-a steruj samolotem za pomocą strzałek. Zbieraj listy i omijaj burzowe chmury.
- W Star Tide na Master System i w Firefly na PC Engine używaj strzałek w lewo i w prawo, żeby łapać spadające gwiazdy.

| Emulator | Folder na karcie microSD | Plik |
| --- | --- | --- |
| [Game Boy / Color](../../apps/gameboy/README.md) | `/gb` | `.gb`, `.gbc` |
| [NES](../../apps/nes/README.md) | `/nes` | `.nes` |
| [PICO-8](../../apps/p8/README.md) | `/p8` | `.p8`, `.p8.png` |
| [GBA](../../apps/gba/README.md) | `/gba` | `.gba` |
| [SNES](../../apps/snes/README.md) | `/snes` | `.sfc`, `.smc` |
| [Sega 8-bit (Master System / Game Gear)](../../apps/sms/README.md) | `/sms` | `.sms`, `.gg` |
| [PC Engine / TurboGrafx-16](../../apps/pce/README.md) | `/pce` | `.pce` (HuCard) |

Skopiuj własne rozpakowane pliki do folderu odpowiedniej konsoli. Strzałkami wybierz grę i naciśnij `Enter`, żeby ją uruchomić. Zostaw kartę w urządzeniu do wyjścia z gry.

W grze strzałki działają jak krzyżak. Na Game Boyu, NES-ie i SNES-ie `X` to A, `Z` to B, `Enter` to Start, a `Tab` to Select. Na SNES-ie `A` i `S` to Y i X, a `Q` i `W` to L i R. Na PICO-8 klawisz `Z` odpowiada przyciskowi O, a `X` i `Enter` przyciskowi X. `Esc` otwiera pauzę. Jeśli gra obsługuje zapisy, najpierw zapisz postępy w grze, a potem wybierz **Zapisz i wróć**. Zapis znajdziesz obok pliku gry. Game Boy i NES używają rozszerzenia `.sav`, a SNES używa `.srm`.

Na konsolach Segi `Z` i `X` odpowiadają przyciskom 1 i 2. `Enter` wysyła Pause na Master System lub Start na Game Gear. Na PC Engine `X` to I, `Z` to II, `Enter` to Run, a `Tab` to Select. Obie aplikacje dopisują `.sav` do pełnej nazwy gry, np. `Moon.gg.sav`. PC Engine obsługuje kartridże HuCard bez rozszerzeń CD i SuperGrafx.

Emulator PICO-8 uruchamia małe gry do 160 KiB, które mieszczą się w jednym pliku. Obsługuje część funkcji Lua z PICO-8. [Lista ograniczeń](../../components/p8/README.md) jest po angielsku.

NES obsługuje też gry NES 2.0 i kartridże MMC3 (mapper 4). Przy grach powyżej 160 KiB emulator doczytuje dane z karty w trakcie rozgrywki.

Game Boy rozpoznaje tryb Color po nagłówku gry. Jeśli dwie gry mają tę samą nazwę, sprawdź [jak rozdzielić ich zapisy](../../apps/gameboy/README.md#saving).

GBA to prototyp bez dźwięku. Klawisze `X` i `Z` to A i B, `Q` i `W` to L i R, `Enter` to Start, a `Tab` to Select. Zapisy trafiają do plików `.gba.sav`. Pierwsze uruchomienie dużej gry trwa kilka sekund dłużej. Gry często odczytujące dane z karty zwalniają.

SNES to prototyp do kartridży LoROM i HiROM bez dodatkowych układów. Działa bez dźwięku. Gry czekające na odpowiedź procesora dźwięku mogą się zatrzymać.

Podczas emulacji muzyka w tle i sieć są wyłączone.

## Sklep

Na `dev` Sklep i Portal USB pobierają nowe apki i aktualizacje z GitHuba. Po odświeżeniu Sklepu wybierz apkę i naciśnij **Zaktualizuj**. Możesz zaktualizować ją osobno, bez wgrywania systemu. Jeśli nowa wersja potrzebuje funkcji, których brakuje w Twoim SumiOS, zobaczysz komunikat przy tej apce. Nadal możesz otworzyć zainstalowaną wersję i pobierać inne apki.

Otwórz **Sklep** po połączeniu z [Wi-Fi](wifi.md). Ma półkę **Wyróżnione**, półkę **Aktualizacje**, półkę **Nowe** i po jednej dla każdej kategorii: Gry, Emulatory, Muzyka i dźwięk, Na co dzień, Internet i wiedza, Książki i obraz, Sieć i serwery oraz Narzędzia. Puste półki się nie pokazują.

- `←` i `→` wybierają apkę. Nad półką widać, do czego służy, oraz jej rozmiar albo aktualizację.
- `↑` i `↓` przechodzą na poprzednią lub następną półkę. Nazwę następnej widać na dole ekranu.
- `←` na pierwszej apce otwiera listę wszystkich półek. Wybierz półkę klawiszami `↑` i `↓`, a potem naciśnij `Enter`.
- Zacznij pisać nazwę, żeby przeszukać wszystkie apki. Możesz pominąć polskie znaki lub wpisać identyfikator pakietu, np. `mail`, żeby znaleźć Pocztę. `Backspace` usuwa literę, a `Esc` czyści wyszukiwanie.

<img src="../../tests/screens/store-featured-pl.png" width="240" alt="Wyróżnione apki w Sklepie">
<img src="../../tests/screens/store-shelves-pl.png" width="240" alt="Lista półek">
<img src="../../tests/screens/store-search-pl.png" width="240" alt="Wyniki wyszukiwania w Sklepie">

Sklep wczytuje całą listę przy otwarciu, więc półki i wyszukiwanie nie wymagają kolejnego pobrania. Zamknij i otwórz Sklep, żeby jeszcze raz sprawdzić aktualizacje.

### Instalacja apki

1. Wybierz apkę i naciśnij `Enter`, żeby zobaczyć szczegóły. **Oficjalna** pod nazwą oznacza apkę projektu, a przy każdej innej jest tam jej autor.
2. Wybierz **Zainstaluj na microSD**, **Zaktualizuj**, **Otwórz** albo **Usuń**. Bez karty pierwszy przycisk to **Zainstaluj w pamięci flash**.
3. Poczekaj na tym ekranie. `Esc` przerywa pobieranie, a dotychczasowa wersja zostaje.

Gdy w urządzeniu jest karta, apka trafia na nią i kopiuje się do pamięci flash. Bez karty trafia prosto do pamięci flash. Bez twojej zgody nic się nie aktualizuje.

### Aktualizacja wszystkich apek

Pierwszy kafelek na półce **Aktualizacje** pokazuje ich liczbę. Wybierz **Zaktualizuj wszystkie**, a Sklep pobierze je po kolei. `Esc` przerywa, a apki zaktualizowane do tej chwili zostają w nowych wersjach.

<img src="../../tests/screens/store-updates-pl.png" width="240" alt="Półka Aktualizacje">
<img src="../../tests/screens/store-update-all-pl.png" width="240" alt="Aktualizacja wszystkich apek">

Jeśli jednej apki nie da się zaktualizować, pozostałe i tak się zaktualizują, a ostatni ekran powie, której i dlaczego. Gdy brakuje miejsca, **Zwolnij miejsce** pokaże apki, które możesz usunąć, a potem Sklep dokończy resztę.

Gdy działa [Portal USB](usb.md#pliki-z-przeglądarki), użyj Sklepu na jego stronie.

## Apka z karty

Pakiety projektu otwierają się od razu. Każdy inny najpierw pyta, zobacz [apki spoza SumiOS](#apki-spoza-sumios).

1. Weź pakiet z folderu [`store`](../../store) w repozytorium, w wersji z [tabeli](../../apps/README.md#published-versions). Dla systemu, który budujesz samodzielnie, `make s3-apps` kładzie pakiety w `build/s3/boot/apps`.
2. Utwórz folder `apps` w głównym katalogu karty i skopiuj plik `.app` prosto do niego. Podfoldery nie są czytane.
3. Włóż kartę i otwórz listę apek. Apka może się pojawić dopiero po minucie.

Przy pierwszym otwarciu urządzenie kopiuje apkę do pamięci flash. Potem otwiera się od razu, także bez karty.

## Apki spoza SumiOS

Możesz też uruchamiać apki, które nie pochodzą z projektu: od znajomego albo [własne](../first-app.md). Na początku są wyłączone.

Taka apka dostaje pełny dostęp do urządzenia. Może odczytać zapisane hasła do Wi-Fi i wszystko, co jest na karcie, a SumiOS nie sprawdza, co robi. Zezwalaj tylko na apki od osób, którym ufasz.

<img src="../../tests/screens/outside-app-pl.png" width="240" alt="Pytanie przed otwarciem apki spoza SumiOS">

1. Otwórz **Ustawienia → O urządzeniu → Aplikacje spoza SumiOS** i naciśnij `Enter` na **Zezwalaj na nie**. Po ostrzeżeniu wybierz **Włącz**.
2. [Skopiuj pakiet na kartę](#apka-z-karty) i otwórz apkę z listy.
3. Naciśnij `Enter`, żeby na nią zezwolić, albo `Esc`, żeby zrezygnować. Dopóki nie zezwolisz, nic nie trafia do pamięci flash.

- Zgoda dotyczy dokładnie tej kompilacji. Nowa wersja zapyta ponownie, tak samo jak ta sama wersja zbudowana jeszcze raz. Jeśli masz starszą, która może się otworzyć, otworzy ją `Esc`.
- Apka, która korzysta z internetu, zapyta potem o swoje serwery.
- Zapytać może też stara wersja apki ze Sklepu. Najpierw poszukaj tam aktualizacji.
- Poczta, Hasła i inne apki, które pracują z twoimi kontami, otwierają się tylko w wersjach z listy Sklepu. Każda inna pokaże komunikat **Tej wersji nie ma na liście Sklepu. Zaktualizuj ją tam.**
- Apki, na które zezwolono, są na liście pod przełącznikami. Żeby zabrać którąś z urządzenia, naciśnij na niej `Enter` i jeszcze raz `Enter`. Jej plik na karcie i to, co zapisała, zostają.
- Żeby nowe apki otwierały się bez pytania, naciśnij `Enter` na **Pytaj o każdą nową** i wybierz **Wyłącz**. Każda apka otwarta z karty od razu dostaje wtedy pełny dostęp i trafia na listę. Nowa kompilacja przejmuje to, co zapisała poprzednia, bez względu na to, kto ją zrobił. Nadal pyta tylko taka, która zastąpiłaby oficjalną apkę. Ponowny `Enter` w tym miejscu przywraca pytanie.
- Na liście mieści się 31 kompilacji. Następna wypycha najstarszą, a tamta apka przy kolejnym otwarciu zapyta ponownie.
- Po wyłączeniu przełącznika żadna z tych apek się nie otworzy. Zostają w urządzeniu i na liście, więc po ponownym włączeniu otwierają się bez pytania.

## Usuń apkę

Otwórz **Sklep**, wybierz apkę, a potem **Usuń**. Zniknie z karty i z pamięci flash, razem z zapisanym kontem. To, co apka zapisała, zostaje. Sklep w [Portalu USB](usb.md#pliki-z-przeglądarki) robi to samo bez Wi-Fi.

Gdy skasujesz tylko plik z folderu `apps` na karcie, kopia w pamięci flash zostaje i nadal się otwiera.

## Gdy w pamięci flash brakuje miejsca

Na apki jest 2,75 MB. Gdy miejsce się skończy, ustępuje apka najdłużej nieotwierana, o ile jej plik nadal leży na karcie. Przy następnym otwarciu skopiuje się znowu. Apek, które są tylko w pamięci flash, system sam nie usuwa.

## Zrzuty ekranu

Naciśnij `Fn` + `P` w dowolnym miejscu, także w apce. Obraz trafia do folderu `screenshots` na karcie jako plik PNG 240 × 135 pikseli, z datą i godziną w nazwie. Dopóki zegar nie jest ustawiony, pliki mają kolejne numery. Ekran stoi w miejscu, aż u góry pojawi się **Zapisano zrzut ekranu** i nazwa pliku. Muzyka gra dalej.

Przy **Nie zrobiono zrzutu** jest powód, na przykład brak karty, pełna karta albo komputer, który używa jej jako dysku. Nie da się zrobić zrzutu ekranu, na którym jest hasło lub kod: hasła do sieci, parowania, strony Portalu, pól konta, kodu logowania w VPN, ustawiania PIN-u ani całej apki Hasła i 2FA. Nagrywanie w dyktafonie trzeba najpierw zakończyć. Na [zablokowanym](lock.md) urządzeniu `Fn` + `P` nic nie robi.

Cała reszta ekranu jest na obrazie, więc obejrzyj go, zanim komuś go wyślesz.

## Wyjmowanie karty

Najpierw wyjdź z apki, która coś zapisuje na karcie.

- Apki otwierane wcześniej nadal działają. Pozostałe pokazują **Potrzebna karta microSD**.
- Notatki, rysunki i książki wracają razem z kartą.
- Ustawienia są w urządzeniu, nie na karcie.
