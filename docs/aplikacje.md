# SumiOS na Cardputerze ADV · 13 nowych aplikacji

To lokalny zestaw deweloperski dla **M5Stack Cardputer ADV z ESP32-S3 i 8 MB flash**, z firmware opartym na ESP-IDF. Zawiera aplikacje po polsku i angielsku. Osobny port z `targets/s3` ma własny zestaw usług i pakietów.

## Instalacja z ZIP

1. Zrób kopię urządzenia i karty. Sprawdź model, układ partycji oraz plik `SHA256SUMS`. Oba warianty systemu udostępniają nowe funkcje SDK. Starszy system może odrzucić pakiet wymagający tych funkcji.
2. Jeśli masz już zgodny system, skopiuj zawartość katalogu `apps` z ZIP do `/apps` na microSD. To 13 plików `.app`. Otwórz launcher po włożeniu karty. Przy pierwszym uruchomieniu system kopiuje aplikację do flash. Nie usuwaj istniejących aplikacji, aby zrobić miejsce, dopóki nie sprawdzisz ilości wolnej pamięci.
3. Przy instalacji firmware wybierz **jeden** katalog w `firmware`. Wariant `ble` zachowuje konsolę USB i korzysta z klawiatury Bluetooth. Wariant `usb-hid` dodaje przewodową klawiaturę i mysz, wyłącza konsolę USB i wyklucza równoczesne użycie wariantu USB Portal. Oba zawierają bootloader, tablicę partycji, inicjalizację OTA i system.
4. Pełny obraz `apps.bin` jest przeznaczony do instalacji wszystkich 30 aplikacji z tego drzewa. **Zapis obrazu zastępuje partycję aplikacji**, w tym lokalnie zainstalowane pakiety i indeks karty. Pomiń ten krok przy dodawaniu plików z microSD.

### Instalacja deweloperska po USB

W środowisku ESP-IDF 6.1.1, po sprawdzeniu kopii zapasowej, uruchom poniższe polecenie **wewnątrz wybranego katalogu firmware**. Zastąp `PORT` portem urządzenia. Ta operacja zastępuje bootloader, układ partycji, wybór systemu OTA i system w slocie A. Nie używaj jej do aktualizacji urządzenia z innym układem flash.

```sh
python -m esptool --chip esp32s3 -p PORT write-flash "@flash_args"
```

Dla nowej instalacji z kompletem 30 aplikacji można w tym samym katalogu dopisać obraz aplikacji do powyższego polecenia. Wybierz wtedy poniższą komendę zamiast pierwszej.

```sh
python -m esptool --chip esp32s3 -p PORT write-flash "@flash_args" 0x530000 ../../apps.bin
```

## Sześć aplikacji działających lokalnie

| Aplikacja | Obsługa |
| --- | --- |
| **Muzyka** | Umieść własne pliki MP3 w `/music` lub w katalogach `/music/Wykonawca - Album`. Strzałki wybierają album, utwór lub sąsiedni utwór w odtwarzaczu. Enter otwiera, spacja przełącza pauzę, Shift ze strzałką przewija plik o 10 s, X zatrzymuje. R odświeża bibliotekę. L pokazuje tekst z pliku o tej samej nazwie z rozszerzeniem `.txt` w UTF-8. Opcjonalna okładka `cover.565` ma 96 × 96 pikseli RGB565 w kolejności little-endian. Limit wynosi 27 katalogów i osobny album główny. Lista mieści 32 utwory lub 4096 bajtów opisów i ścieżek. |
| **Dyktafon** | Enter na pozycji „Nowe nagranie” włącza mikrofon. Spacja pauzuje i wznawia. Enter lub Esc zamyka plik. Wybierz nagranie i naciśnij Enter, żeby je odsłuchać. Delete i Enter usuwają zaznaczone nagranie. Lista pokazuje 64 najnowsze pliki `/recordings/S0001.wav` itd. Format to PCM mono 16 bitów przy 11 025 Hz. Nagranie w toku ma rozszerzenie `.tmp`. Przed nagrywaniem lub strojeniem zatrzymaj inny odtwarzacz. |
| **Pilot IR** | Profile LG i Samsung wysyłają ramki NEC i Samsung32 na 38 kHz. Wybierz klawisz strzałkami i naciśnij Enter. P steruje zasilaniem, M wyciszeniem, + i − głośnością, nawiasy kwadratowe kanałami. „Dodaj urządzenie” pozwala wybrać kod, wysłać pojedynczą próbę zasilania i zapisać nazwę. Delete usuwa profil po potwierdzeniu. Dopasowanie zależy od modelu odbiornika. |
| **Klawiatura i mysz** | Sparuj komputer w ustawieniach Bluetooth urządzenia. Ctrl+U przełącza USB i BLE w wariancie USB HID. W [wersji bez ESP-IDF](../targets/s3/usb/README.md) Ctrl+U włącza lub wyłącza połączenie przewodowe. Ten wariant sprawdziliśmy z symulowanym hostem USB. Tab zmienia tryby. Klawiatura wysyła fizyczne kody klawiszy w układzie US. W trybie myszy przechyl urządzenie lub użyj strzałek. G przełącza żyroskop, spacja i Enter to przyciski, W i S przewijają. W prezentacji lewo i prawo zmieniają slajdy, góra i dół ustawiają limit, spacja steruje czasem, R go zeruje. Ostatni tryb ma cztery skróty Ctrl, zatwierdzane Enterem. |
| **Hasła i 2FA** | Przy pierwszym uruchomieniu dwukrotnie podaj hasło główne o długości co najmniej 12 znaków. Ctrl+N dodaje wpis. Enter przechodzi przez nazwę, login, hasło i opcjonalny sekret Base32. Wpisz nazwę lub login, by szukać. Enter otwiera wpis i może odsłonić hasło na 8 sekund. Strzałki przewijają dłuższe hasła. E edytuje, Delete i Enter usuwają wpis. Esc na liście blokuje sejf. |
| **Stroik** | Używa mikrofonu. Domyślne struny to E, A, D, G, H, E. Tab przełącza tryb chromatyczny. Strzałki zmieniają częstotliwość A4 w zakresie 430–450 Hz. Domyślnie A4 = 440 Hz. Zielony ekran oznacza odchylenie do 3 centów. |

Pilot może odczytać z karty dodatkowe profile. W `/remote.txt` umieść po jednym profilu na wiersz. Pola oznaczają nazwę, protokół, adres, zasilanie, głośniej, ciszej, następny kanał, poprzedni kanał i wyciszenie. Podaj każdy bajt jako dwie cyfry szesnastkowe.

```text
LG;NEC;04;08;02;03;00;01;09
Samsung;Samsung32;07;02;07;0B;12;10;0F
```

### Sejf

Plik `/passwords/vault.bin` jest szyfrowany przez AES-256-GCM. Klucz powstaje przez PBKDF2-HMAC-SHA256 z 600 000 iteracji oraz losową solą. Wyliczenie klucza odbywa się w tle. Zachowaj kopię pliku oraz hasło główne w bezpiecznym miejscu. Nie ma funkcji odzyskiwania hasła. Po przerwaniu zapisu skopiuj również pliki `.bak` i `.tmp`, zanim podejmiesz próbę odzyskania danych.

Sejf mieści 32 wpisy, blokuje się po minucie bezczynności i wyłącza zdalny obraz oraz klawisze Portalu na czas pracy. Kody [TOTP](https://www.rfc-editor.org/rfc/rfc6238.html) mają sześć cyfr, okres 30 sekund i używają SHA-1. Potrzebują prawidłowej daty, godziny i strefy. Przy dodawaniu wpisu podaj sekret Base32, a nie adres otpauth. Hasła i kody są odczytywane lokalnie.

Kod natywnych aplikacji współdzieli pamięć z systemem. Instaluj zaufane pakiety. Testy na komputerze nie obejmują niezależnego audytu bezpieczeństwa ani odporności na fizyczny dostęp do urządzenia. Przed użyciem prawdziwych danych przetestuj tworzenie, ponowne otwieranie i kopię zapasową na przykładowym wpisie.

## Siedem aplikacji sieciowych

Poczta, GitHub, Nami, Wiadomości RSS, Docker, FTP i SSH łączą się z usługami przez Wi-Fi Cardputera. Każda ma ekran 240 × 135 i osobne okno w Portalu. Oba widoki używają tych samych profili na karcie. Przeglądarkę możesz zamknąć po konfiguracji. Do korzystania z aplikacji na samym urządzeniu Portal może być wyłączony.

### Pierwsze uruchomienie

1. Użyj firmware z tej wersji. Same pakiety `.app` nie dodają do starszego systemu obsługi protokołów ani nowych okien Portalu. Skonfiguruj Wi-Fi i sprawdź zegar Cardputera.
2. Przy wyłączonym urządzeniu skopiuj swój prywatny katalog `accounts` do katalogu głównego microSD. Sprawdź, czy pliki mają ścieżki `/accounts/portal.crt` oraz `/accounts/portal.key`. Jeśli katalog już istnieje, zachowaj dotychczasowe profile. ZIP celowo nie zawiera prywatnego klucza. Dla nowego urządzenia utwórz własną parę zgodnie z instrukcją poniżej.
3. Uruchom urządzenie z kartą. Wybierz **Ustawienia → Portal**. Na telefonie lub komputerze w tej samej zaufanej sieci otwórz adres HTTPS z ekranu, zwykle [https://sumi.local](https://sumi.local). Przed wpisaniem kodu porównaj odcisk SHA-256 certyfikatu w przeglądarce z odciskiem uzyskanym przy jego tworzeniu. Przy różnicy przerwij parowanie.
4. W przeglądarce wpisz sześciocyfrowy kod z ekranu Cardputera. Wybierz **Ustawienia → Konta aplikacji**, wybierz aplikację, wpisz profil i zapisz. Okno w przeglądarce otworzysz w **Aplikacje → Pulpit webowy**. Sekcja **Na Cardputerze** uruchamia aplikację na urządzeniu. Ikona konta w oknie prowadzi do ustawień profilu.
5. Zacznij od odczytu. Do pierwszej próby możesz wybrać GitHub i publiczne repozytorium `Arkazzae/SumiOS`. Podaj nazwę profilu i repozytorium, zostaw token pusty. Sprawdź ten sam profil na urządzeniu po zamknięciu przeglądarki.

**Gdy widzisz adres HTTP**, wyłącz Portal i sprawdź kartę oraz położenie certyfikatu. Zwykły tryb HTTP blokuje obsługę kont i usług. Hasła i tokeny wprowadza się w oknie HTTPS. Sesje HTTP i HTTPS są oddzielne.

### Własny certyfikat

Na komputerze z OpenSSL uruchom z katalogu zestawu poniższe polecenie. Skrypt tworzy certyfikat na rok, wypisuje odcisk SHA-256 i zapisuje parę w `SD/accounts`. Nie zastępuje istniejącej pary. Dla kolejnego urządzenia wybierz inny katalog.

```sh
sh tools/portal/portal-tls.sh ./SD
```

Dostępne nazwy to `sumi.local`, `sumi-2.local` i `sumi-3.local`. Jeśli sieć nie obsługuje mDNS, przy tworzeniu dodaj jako drugi argument stały adres IPv4 Cardputera. Przygotowując odnowienie, utwórz nową parę w oddzielnym katalogu. Zatrzymaj Portal przed wymianą obu plików. Odcisk zapisanej pary możesz odczytać poleceniem `openssl x509 -in SD/accounts/portal.crt -noout -fingerprint -sha256`.

**Chroń kartę i jej kopie.** Profile w `/accounts` są zapisane jawnie, oddzielnie od sejfu aplikacji Hasła. Portal ukrywa katalog i nie zwraca zapisanych haseł ani tokenów w formularzach. Edytując samą nazwę profilu, możesz zachować sekret. Po zmianie serwera lub tożsamości podaj go ponownie. Osoba z dostępem do karty lub złośliwy pakiet natywny mogą odczytać te pliki. Sparowana przeglądarka może wykonywać operacje w ramach kont, w tym polecenia SSH. Używaj zaufanych urządzeń i kont o ograniczonym dostępie. Nie udostępniaj katalogu `accounts`.

### Profile i skróty

Możesz też uzupełnić [przykładowe pliki INI](../examples/accounts/) w edytorze i skopiować wybrane pliki do `/accounts` przy wyłączonym urządzeniu. Wtedy korzystanie z aplikacji na Cardputerze w ogóle nie wymaga Portalu ani certyfikatu serwera Portalu. Każdy profil zaczyna się od `[profile]` i wymaga `name=`. Plik UTF-8 bez BOM ma do 4095 bajtów i do 8 profili. Poczta obsługuje jedną skrzynkę. Poniżej podano nazwy pól z plików INI.

| Aplikacja i plik | Konfiguracja i obsługa na urządzeniu |
| --- | --- |
| **Poczta** · `mail.ini` | `host`, `user`, `password` dla IMAP przez TLS na porcie 993. Dla wysyłki dodaj `smtp` i `send=1`. SMTP używa TLS od początku połączenia na porcie 465 i AUTH LOGIN. Opcjonalny adres nadawcy to `from`. Enter otwiera wiadomość, S zmienia gwiazdkę, R odpowiada, C otwiera szkic, Tab zmienia pole. Ctrl+Enter i oddzielny Enter potwierdzają wysyłkę. Ctrl+Delete proponuje usunięcie szkicu. |
| **GitHub** · `github.ini` | `repo=owner/repo`, opcjonalnie `token` do odczytu i `actions=1` dla nieudanych uruchomień. Tab przełącza repozytoria. Enter otwiera opis i komentarze. D pokazuje zmiany PR do 10 plików. Klient korzysta z github.com i obsługuje odczyt. |
| **Nami** · `nami.ini` | Wpisz bazowy adres HTTPS serwera zgodnego z [Subsonic](https://www.subsonic.org/pages/api.jsp), np. Navidrome, w `url`, a dane konta w `user` i `password`. Wymagany jest strumień MP3. S lub Tab zmieniają serwer, Enter otwiera album lub utwór, N i P zmieniają stronę. Spacja steruje pauzą, strzałki zmieniają utwór na stronie, X zatrzymuje. Portal steruje dźwiękiem na Cardputerze. Przy braku obsługiwanej miniatury JPEG pojawia się ilustracja. |
| **Wiadomości RSS** · `news.ini` | Każdy `url` to końcowy adres HTTPS kanału RSS lub Atom. Enter otwiera źródło, listę i artykuł, R odświeża. Na urządzeniu dwie ostatnie kopie w `/news` pozwalają czytać bez sieci. Wydanie mieści do 32 wiadomości i łącznie 17 999 bajtów. Treść pochodzi z kanału i może być skrócona. |
| **Docker** · `docker.ini` | Podaj `host`, opcjonalnie `port` (domyślnie 2376) i pliki klienta opisane poniżej. Enter otwiera akcje kontenera i logi. Start, stop i restart wymagają `control=1` oraz potwierdzenia. |
| **FTP** · `ftp.ini` | Podaj `host`, `user`, `password` i opcjonalnie `root`, `port`. Obsługiwany jest FTPS z AUTH TLS na porcie 21 lub z `implicit=1` na 990. Serwer musi obsługiwać EPSV, MLSD, SIZE i szyfrowanie danych. Tab przełącza serwer i `/ftp` na karcie. Enter wybiera plik i po potwierdzeniu rozpoczyna transfer. Q obsługuje kolejkę do 5 zadań, Delete zdejmuje pierwsze. Limit wynosi 16 MiB na plik. Wysyłanie wymaga `upload=1`. Używaj nowych nazw plików. |
| **SSH** · `ssh.ini` | `host`, opcjonalnie `port` (domyślnie 22), `user`, `password` oraz zweryfikowany odcisk klucza hosta `pin=SHA256:…` z 43 znakami Base64 bez dopełnienia. Enter wykonuje jedno polecenie bez PTY. Góra i dół przeglądają historię sesji, lewo i prawo przewijają wynik. Każde polecenie otwiera nowe połączenie. Esc przerywa oczekiwanie. Polecenie może nadal działać na hoście. |

**Poczta Gmail.** Użyj `imap.gmail.com`, `smtp.gmail.com` i pełnego adresu e-mail. Klient obsługuje [hasła aplikacji Google](https://support.google.com/accounts/answer/185833?hl=pl) na kontach, na których Google pozwala je utworzyć. Logowanie przez OAuth i załączniki nie są obsługiwane. Lista obejmuje 20 ostatnich wiadomości z INBOX. Czytnik przetwarza pierwsze 12 KiB wiadomości i obsługuje podstawowe warianty MIME. Dłuższy tekst może zostać ucięty. Szkic aplikacji na urządzeniu jest jawny. Po przerwaniu wysyłki sprawdź skrzynkę przed ponowieniem.

**Docker.** Włącz [wzajemne uwierzytelnianie TLS](https://docs.docker.com/engine/security/protect-access/) na serwerze. W `/accounts` umieść certyfikat CA `dock1.ca`, certyfikat klienta `dock1.crt` i klucz klienta `dock1.key` w PEM, każdy do 3071 bajtów. Numer odpowiada pozycji profilu liczonej od 1. Aktualizuj numery po zmianie kolejności hostów. Klucz klienta może dawać bardzo szerokie uprawnienia na serwerze. Ustawienie `control=0` ogranicza przyciski i akcje klienta. Ogranicz uprawnienia także na serwerze.

Pozostałe połączenia TLS wymagają nazwy hosta zgodnej z certyfikatem i łańcucha zaufanego przez firmware. Podawaj docelowe adresy HTTPS bez przekierowań. Certyfikat `portal.crt` dotyczy połączenia przeglądarki z Cardputerem. Odcisk SSH uzyskaj od administratora hosta zaufanym kanałem.

## Budowanie i sprawdzanie w repozytorium

```sh
make -j5 test
make test-portal
node tools/portal/browser.test.cjs
node tools/portal/services.test.cjs
python tools/apps/build.py --out build/appset
idf.py -B build/apps-firmware -DSDKCONFIG="$PWD/build/apps-firmware/sdkconfig" build
python3 -BS tools/portal_usb/prepare.py
idf.py -B build/apps-hid -DSUMIOS_USB_HID=ON -DSDKCONFIG="$PWD/build/apps-hid/sdkconfig" build
```

Do kompilacji firmware i pakietów aktywuj środowisko ESP-IDF 6.1.1. Dwie ostatnie komendy dotyczą USB HID. Testy okien przeglądarki wymagają Playwright i Chromium. Pierwsza konfiguracja pobiera archiwa libssh 0.12.2 i sock_utils 0.3.1, a następnie sprawdza ich SHA-256. Do budowania offline skopiuj pliki ZIP z katalogu `third-party` do podkatalogu `direct-deps` w każdym katalogu budowania firmware. Wcześniejsza konfiguracja SDK wymaga włączonego `CONFIG_VFS_SUPPORT_TERMIOS=y`. Testy sejfu na komputerze wymagają nagłówków OpenSSL 3 i biblioteki libcrypto. Na macOS można wskazać katalog zmienną `OPENSSL_ROOT`. Symulator uruchamia się przez `make sim APP=mail`. Odpowiedzi sieciowe, mikrofon, HID i IR w testach aplikacji są symulowane.

## Co sprawdzić na urządzeniu

- Otwórz każdą aplikację z karty i po ponownym uruchomieniu systemu. Sprawdź też przełączanie języków.
- Nagraj krótką wypowiedź, sprawdź odsłuch oraz zachowanie po wyjęciu karty. Zweryfikuj wskazanie stroika na znanym sygnale i reakcję odbiornika IR.
- W zaufanym edytorze sprawdź naciśnięcie i zwolnienie klawiszy po BLE i USB. Skontroluj kierunek ruchu myszy.
- Użyj testowego sejfu i porównaj kod z drugim urządzeniem o tej samej godzinie.
- Sprawdź konta testowe i utratę sieci. Zacznij od odczytu. Wysyłkę poczty, transfer do FTPS i zmianę stanu kontenera sprawdź wyłącznie na przeznaczonych do tego danych.
