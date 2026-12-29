# 13 aplikacji: obsługa, konta i klucze

Muzyka, Dyktafon, Pilot IR, Klawiatura i mysz, Hasła i 2FA oraz Stroik działają bez sieci. Poczta, GitHub, Nami, Wiadomości RSS, Docker, FTP i SSH potrzebują [Wi-Fi](pl/wifi.md). Jak zbudować system z aplikacjami, opisuje [targets/s3](../targets/s3/README.md).

## Sześć aplikacji działających lokalnie

| Aplikacja | Obsługa |
| --- | --- |
| **Muzyka** | Umieść własne pliki MP3 w `/music` lub w katalogach `/music/Wykonawca - Album`. Strzałki wybierają album, utwór lub sąsiedni utwór w odtwarzaczu. Enter otwiera, spacja przełącza pauzę, Shift ze strzałką przewija plik o 10 s, X zatrzymuje. R odświeża bibliotekę. L pokazuje tekst z pliku o tej samej nazwie z rozszerzeniem `.txt` w UTF-8. Opcjonalna okładka `cover.565` ma 96 × 96 pikseli RGB565 w kolejności little-endian. Limit wynosi 27 katalogów i osobny album główny. Lista mieści 32 utwory lub 4096 bajtów opisów i ścieżek. |
| **Dyktafon** | Enter na pozycji „Nowe nagranie” włącza mikrofon. Spacja pauzuje i wznawia. Enter lub Esc zamyka plik. Wybierz nagranie i naciśnij Enter, żeby je odsłuchać. Delete i Enter usuwają zaznaczone nagranie. Lista pokazuje 64 najnowsze pliki `/recordings/S0001.wav` itd. Format to PCM mono 16 bitów przy 11 025 Hz. Nagranie w toku ma rozszerzenie `.tmp`. Przed nagrywaniem lub strojeniem zatrzymaj inny odtwarzacz. |
| **Pilot IR** | Profile LG i Samsung wysyłają ramki NEC i Samsung32 na 38 kHz. Wybierz klawisz strzałkami i naciśnij Enter. P steruje zasilaniem, M wyciszeniem, + i − głośnością, nawiasy kwadratowe kanałami. „Dodaj urządzenie” pozwala wybrać kod, wysłać pojedynczą próbę zasilania i zapisać nazwę. Delete usuwa profil po potwierdzeniu. Dopasowanie zależy od modelu odbiornika. |
| **Klawiatura i mysz** | Działa [przez kabel USB](../targets/s3/usb/README.md). Ctrl+U włącza i wyłącza połączenie. Sprawdziliśmy to z symulowanym hostem USB. Tab zmienia tryby. Klawiatura wysyła fizyczne kody klawiszy w układzie US. W trybie myszy przechyl urządzenie lub użyj strzałek. G przełącza żyroskop, spacja i Enter to przyciski, W i S przewijają. W prezentacji lewo i prawo zmieniają slajdy, góra i dół ustawiają limit, spacja steruje czasem, R go zeruje. Ostatni tryb ma cztery skróty Ctrl, zatwierdzane Enterem. |
| **Hasła i 2FA** | Przy pierwszym uruchomieniu dwukrotnie podaj hasło główne o długości co najmniej 12 znaków. Ctrl+N dodaje wpis. Enter przechodzi przez nazwę, login, hasło i opcjonalny sekret Base32. Wpisz nazwę lub login, by szukać. Enter otwiera wpis i może odsłonić hasło na 8 sekund. Strzałki przewijają dłuższe hasła. E edytuje, Delete i Enter usuwają wpis. Esc na liście blokuje sejf. |
| **Stroik** | Używa mikrofonu. Domyślne struny to E, A, D, G, H, E. Tab przełącza tryb chromatyczny. Strzałki zmieniają częstotliwość A4 w zakresie 430–450 Hz. Domyślnie A4 = 440 Hz. Zielony ekran oznacza odchylenie do 3 centów. |

Pilot może odczytać z karty dodatkowe profile. W `/remote.txt` umieść po jednym profilu na wiersz. Pola oznaczają nazwę, protokół, adres, zasilanie, głośniej, ciszej, następny kanał, poprzedni kanał i wyciszenie. Podaj każdy bajt jako dwie cyfry szesnastkowe.

```text
LG;NEC;04;08;02;03;00;01;09
Samsung;Samsung32;07;02;07;0B;12;10;0F
```

### Sejf

Plik `/passwords/vault.bin` jest szyfrowany przez AES-256-GCM. Klucz powstaje przez PBKDF2-HMAC-SHA256 z 600 000 iteracji oraz losową solą. Wyliczenie klucza odbywa się w tle. Zachowaj kopię pliku oraz hasło główne w bezpiecznym miejscu. Nie ma funkcji odzyskiwania hasła. Po przerwaniu zapisu skopiuj również pliki `.bak` i `.tmp`, zanim podejmiesz próbę odzyskania danych.

Sejf mieści 32 wpisy i blokuje się po minucie bezczynności. Kody [TOTP](https://www.rfc-editor.org/rfc/rfc6238.html) mają sześć cyfr, okres 30 sekund i używają SHA-1. Potrzebują prawidłowej daty, godziny i strefy. Przy dodawaniu wpisu podaj sekret Base32, a nie adres otpauth. Hasła i kody są odczytywane lokalnie.

Kod natywnych aplikacji współdzieli pamięć z systemem. Instaluj zaufane pakiety. Testy na komputerze nie obejmują niezależnego audytu bezpieczeństwa ani odporności na fizyczny dostęp do urządzenia. Przed użyciem prawdziwych danych przetestuj tworzenie, ponowne otwieranie i kopię zapasową na przykładowym wpisie.

## Siedem aplikacji sieciowych

Bez sieci każda pokazuje ekran offline, a Wiadomości RSS także zapisane wcześniej artykuły.

Konto wpiszesz na urządzeniu. Aplikacja bez konta sama je proponuje, `Fn` + `A` otwiera konto aplikacji, z której korzystasz, a wszystkie są w Ustawieniach w wierszu **Konta aplikacji**. Góra i dół zmieniają pole, Enter otwiera je i przechodzi dalej, Tab pokazuje wpisywane hasło, Esc wraca. Po zapisaniu aplikacja od razu próbuje się połączyć. SSH łączy się dopiero przy pierwszym poleceniu, a Wiadomości RSS z zapisanymi artykułami po naciśnięciu R.

Profile możesz też przygotować zawczasu: uzupełnij [przykładowe pliki INI](../examples/accounts/) i skopiuj wybrane do `/accounts` na karcie przy wyłączonym urządzeniu. Konta zapiszesz też w [Portalu](portal.md#settings-and-accounts) przez USB.

**Chroń kartę i jej kopie.** Profile w `/accounts` są zapisane jawnie, oddzielnie od sejfu aplikacji Hasła. Portal ukrywa katalog, a formularze nie pokazują zapisanych haseł ani tokenów. Edytując samą nazwę profilu, możesz zachować sekret. Po zmianie serwera lub tożsamości podaj go ponownie. Osoba z dostępem do karty może odczytać te pliki. Używaj kont o ograniczonym dostępie. Nie udostępniaj katalogu `accounts`.

### Profile i skróty

Każdy profil zaczyna się od `[profile]` i wymaga `name=`. Plik UTF-8 bez BOM ma do 4095 bajtów i do 8 profili. Poczta obsługuje jedną skrzynkę. Poniżej podano nazwy pól z plików INI.

| Aplikacja i plik | Konfiguracja i obsługa na urządzeniu |
| --- | --- |
| **Poczta** · `mail.ini` | `host`, `user`, `password` dla IMAP przez TLS na porcie 993. Dla wysyłki dodaj `smtp` i `send=1`. SMTP używa TLS od początku połączenia na porcie 465 i AUTH LOGIN. Opcjonalny adres nadawcy to `from`. Enter otwiera wiadomość, S zmienia gwiazdkę, R odpowiada, C otwiera szkic, Tab zmienia pole. Ctrl+Enter i oddzielny Enter potwierdzają wysyłkę. Ctrl+Delete proponuje usunięcie szkicu. |
| **GitHub** · `github.ini` | `repo=owner/repo`, opcjonalnie `token` do odczytu i `actions=1` dla nieudanych uruchomień. Tab przełącza repozytoria. Enter otwiera opis i komentarze. D pokazuje zmiany PR do 10 plików. Klient korzysta z github.com i obsługuje odczyt. |
| **Nami** · `nami.ini` | Wpisz bazowy adres HTTPS serwera zgodnego z [Subsonic](https://www.subsonic.org/pages/api.jsp), np. Navidrome, w `url`, a dane konta w `user` i `password`. Wymagany jest strumień MP3. S lub Tab zmieniają serwer, Enter otwiera album lub utwór, N i P zmieniają stronę. Spacja steruje pauzą, strzałki zmieniają utwór na stronie, X zatrzymuje. Przy braku obsługiwanej miniatury JPEG pojawia się ilustracja. |
| **Wiadomości RSS** · `news.ini` | Każdy `url` to końcowy adres HTTPS kanału RSS lub Atom. Enter otwiera źródło, listę i artykuł, R odświeża. Na urządzeniu dwie ostatnie kopie w `/news` pozwalają czytać bez sieci. Wydanie mieści do 32 wiadomości i łącznie 17 999 bajtów. Treść pochodzi z kanału i może być skrócona. |
| **Docker** · `docker.ini` | Podaj `host`, opcjonalnie `port` (domyślnie 2376) i pliki klienta opisane poniżej. Enter otwiera akcje kontenera i logi. Start, stop i restart wymagają `control=1` oraz potwierdzenia. |
| **FTP** · `ftp.ini` | Podaj `host`, `user`, `password` i opcjonalnie `root`, `port`. Obsługiwany jest FTPS z AUTH TLS na porcie 21 lub z `implicit=1` na 990. Serwer musi obsługiwać EPSV, MLSD, SIZE i szyfrowanie danych. Tab przełącza serwer i `/ftp` na karcie. Enter wybiera plik i po potwierdzeniu rozpoczyna transfer. Q obsługuje kolejkę do 5 zadań, Delete zdejmuje pierwsze. Limit wynosi 16 MiB na plik. Wysyłanie wymaga `upload=1`. Używaj nowych nazw plików. |
| **SSH** · `ssh.ini` | `host`, opcjonalnie `port` (domyślnie 22), `user`, `password` albo klucz SSH oraz zweryfikowany odcisk klucza hosta `pin=SHA256:…` z 43 znakami Base64 bez dopełnienia. Enter wykonuje jedno polecenie bez PTY. Góra i dół przeglądają historię sesji, lewo i prawo przewijają wynik. Każde polecenie otwiera nowe połączenie. Esc przerywa oczekiwanie. Polecenie może nadal działać na hoście. Klucz Ed25519 utworzysz w wierszu **Klucz SSH** konta albo w Portalu, a pokazaną linię dopiszesz na serwerze do `~/.ssh/authorized_keys`. |

**Poczta Gmail.** Użyj `imap.gmail.com`, `smtp.gmail.com` i pełnego adresu e-mail. Klient obsługuje [hasła aplikacji Google](https://support.google.com/accounts/answer/185833?hl=pl) na kontach, na których Google pozwala je utworzyć. Logowanie przez OAuth i załączniki nie są obsługiwane. Lista obejmuje 20 ostatnich wiadomości z INBOX. Czytnik przetwarza pierwsze 12 KiB wiadomości i obsługuje podstawowe warianty MIME. Dłuższy tekst może zostać ucięty. Szkic aplikacji na urządzeniu jest jawny. Po przerwaniu wysyłki sprawdź skrzynkę przed ponowieniem.

**Docker.** Włącz [wzajemne uwierzytelnianie TLS](https://docs.docker.com/engine/security/protect-access/) na serwerze. Certyfikat CA, certyfikat klienta i klucz klienta bez hasła, w PEM i każdy do 3071 bajtów, wybierz w [Portalu](portal.md#settings-and-accounts) na koncie Dockera. Możesz też skopiować je do `/accounts` jako `dock1.ca`, `dock1.crt` i `dock1.key`. Numer odpowiada pozycji profilu liczonej od 1, więc przy ręcznej zmianie kolejności hostów zmień też numery. Klucz klienta może dawać bardzo szerokie uprawnienia na serwerze. Ustawienie `control=0` ogranicza przyciski i akcje klienta. Ogranicz uprawnienia także na serwerze.

Pozostałe połączenia TLS wymagają nazwy hosta zgodnej z certyfikatem i łańcucha zaufanego przez system. Podawaj docelowe adresy HTTPS bez przekierowań. Odcisk SSH uzyskaj od administratora hosta zaufanym kanałem.

## Sprawdzanie w repozytorium

```sh
make -j3 test
make sim APP=mail
python3 tools/apps/build.py --out build/appset
```

Testy sejfu na komputerze wymagają nagłówków OpenSSL 3 i biblioteki libcrypto. Na macOS można wskazać katalog zmienną `OPENSSL_ROOT`. Pakiety buduje kompilator Xtensa opisany w [targets/s3](../targets/s3/README.md#build-and-preview). Odpowiedzi sieciowe, mikrofon, HID i IR w testach aplikacji są symulowane.

## Co sprawdzić na urządzeniu

- Otwórz każdą aplikację z karty i po ponownym uruchomieniu systemu. Sprawdź też przełączanie języków.
- Nagraj krótką wypowiedź, sprawdź odsłuch oraz zachowanie po wyjęciu karty. Zweryfikuj wskazanie stroika na znanym sygnale i reakcję odbiornika IR.
- W zaufanym edytorze sprawdź naciśnięcie i zwolnienie klawiszy przez USB. Skontroluj kierunek ruchu myszy.
- Użyj testowego sejfu i porównaj kod z drugim urządzeniem o tej samej godzinie.
