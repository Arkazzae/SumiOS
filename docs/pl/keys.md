# Klawisze

[In English](../owner/keys.md)

## Wszędzie

| Klawisz | Co robi |
| --- | --- |
| `G0` | Wraca z każdego miejsca na ekran główny i zamyka apkę. Wystarczy nacisnąć, nie trzeba trzymać |
| `Esc` | Krok wstecz. Podczas startu, gdy pod paskiem widać skrót, otwiera [Wybór systemu](firmware.md#przy-każdym-starcie) |
| `Fn` + `-`, `Fn` + `=` | Ciszej, głośniej. Na ekranie głównym, liście apek i w Ustawieniach, nie w apce |
| `Fn` + `M` | Wyłącza i włącza dźwięk, w tych samych miejscach |
| `Fn` + `A` | Konto otwartej apki, jeśli go używa |
| `Fn` + `P` | Zrzut ekranu, zobacz [Zrzuty ekranu](apps.md#zrzuty-ekranu) |
| `Fn` + `L` | Od razu blokuje urządzenie, gdy ma [PIN](lock.md) |
| `Fn` + `N` | Otwiera [Powiadomienia](#powiadomienia). Najpierw zamyka apkę |

Gdy ekran jest ciemny, pierwszy klawisz tylko go zapala.

### Gdy emulator się zawiesi

Naciśnij `G0` raz. Jeśli emulator nadal nie reaguje, **przytrzymaj `G0`
przez 3 sekundy i puść**. Drugi rdzeń może wtedy ponownie uruchomić SumiOS.
Niezapisany postęp może przepaść. Gdy gra działa, najpierw użyj zapisu w grze
i wyjdź przez menu pauzy.

Monitor działa, gdy drugi rdzeń obsługuje ekran emulatora. Jeśli system wciąż
obsługuje kartę, poczekaj na zakończenie operacji i spróbuj ponownie.

## Ekran główny

| Klawisz | Co robi |
| --- | --- |
| `Enter` albo `→` | Otwiera listę apek. Gdy działają co najmniej dwie rzeczy, użyj `Enter` |
| litera lub cyfra | Szuka apek i ustawień |
| `-` `=` | Ciszej, głośniej |
| `←` `→` | Przełącza między rzeczami, które działają |
| `↓` | Przechodzi do sterowania tym, co działa, albo otwiera jego apkę |
| `Spacja` | Pauza i wznowienie. Wyłącza dzwoniący minutnik |
| `↑` | Otwiera [Powiadomienia](#powiadomienia) |

W sterowaniu:

| Klawisz | Co robi |
| --- | --- |
| `←` `→` | Poprzedni i następny utwór |
| `Enter` albo `Spacja` | Pauza i wznowienie albo wyłączenie dzwonka |
| `↓` | Otwiera apkę |
| `↑` albo `Esc` | Wychodzi ze sterowania |

Gdy nic nie działa, a zegar ma wygląd **Plan dnia**, `↓` otwiera Kalendarz.

## Lista apek i Gry

Gdy zamkniesz apkę klawiszem `Esc`, wrócisz do jej kafelka na liście apek, w Grach lub w Emulatorach. Klawisz `G0` przenosi od razu na ekran główny.

| Klawisz | Co robi |
| --- | --- |
| `←` `→` | Przesuwa po apkach |
| `Enter` | Otwiera |
| litera lub cyfra | Szuka, ale tylko na liście apek |
| `Esc` | Wraca |

## Wyszukiwarka

| Klawisz | Co robi |
| --- | --- |
| `↑` `↓` | Wybiera wynik |
| `Enter` | Otwiera go |
| `Backspace` | Usuwa literę. Gdy nie ma już żadnej, wraca |
| `Esc` | Wraca |

## Powiadomienia

Trafiają tu przypomnienia z Kalendarza, wiadomości od innych apek, minutniki, które zadzwoniły, i ostrzeżenia o słabej baterii. Nowe powiadomienie widać przez cztery sekundy u góry ekranu i słychać krótki dźwięk. Dopóki go nie obejrzysz, obok baterii jest mały dzwonek.

<img src="../../tests/screens/notices-list-pl.png" width="240" alt="Lista powiadomień">

| Klawisz | Co robi |
| --- | --- |
| `↑` `↓` | Przesuwa po liście |
| `Enter` | Otwiera apkę, z której przyszło. Na **Wyczyść wszystko** pod ostatnim czyści listę |
| `Backspace` | Usuwa jedno |
| `M` | Wycisza apkę albo znów pozwala jej powiadamiać. Jej minutniki i tak dzwonią |
| `Esc` | Wraca na ekran główny |

Na liście jest dwanaście najnowszych, najwyżej osiem z jednej apki, do ponownego uruchomienia Cardputera. Przypomnienia na później przetrwają restart. Jeśli termin minął, gdy urządzenie było wyłączone, przypomnienie pojawi się po włączeniu.

Gra, emulator i nagrywanie mają spokój: powiadomienie trafia tylko na listę. Minutnik dzwoni mimo to. W **Ustawienia → Powiadomienia** jest **Nie przeszkadzać**, dźwięk i lista wyciszonych apek.

## Listy i pytania

| Klawisz | Co robi |
| --- | --- |
| `↑` `↓` | Przesuwa po liście |
| `←` `→` | Zmienia wartość, na przykład jasność. W pytaniu wybiera odpowiedź |
| `Enter` | Otwiera, przełącza albo potwierdza |
| `Esc` | Wraca. W pytaniu zamyka okno |

## Pamięć

W **Ustawienia → Pamięć** wybierz pozycję strzałkami i naciśnij `Enter`.

- **Flash** pokazuje, ile miejsca zajmują apki, ile jeszcze można na nie przeznaczyć i jak podzielono pozostałą część 8 MB. Drugi system może zająć miejsce systemu B, raportów o awarii i części apek.
- **RAM** pokazuje limity pamięci na dane, stronę aplikacji, wspólną pulę i główny stos. Część obszarów się pokrywa. Duża gra może korzystać z pamięci, którą w innych chwilach zajmują odtwarzacz i Wi-Fi.
- **microSD** pokazuje zajęte i wolne miejsce, ich sumę oraz system plików. Część pojemności karty zajmują struktury systemu plików i tablica partycji. Po zmianie karty wybierz **Odśwież**.

<img src="../../tests/screens/settings-memory-pl.png" width="240" alt="Pamięć w Ustawieniach">

Formatowanie usuwa wszystkie pliki i partycje z karty. Najpierw zrób kopię.
Zakończ odtwarzanie, transfery i udostępnianie karty. Wybierz **microSD → Formatuj kartę**.
Obok tej opcji zobaczysz przyszły format, FAT16 lub FAT32. Domyślnie zaznaczone jest **Anuluj**.
Naciśnij `→`, a potem dwa razy `Enter` w ciągu trzech sekund. Do drugiego potwierdzenia możesz wrócić klawiszem `Esc`.
Poczekaj na komunikat **Karta sformatowana**. W tym czasie nie wyjmuj karty ani nie wyłączaj urządzenia.
To szybkie formatowanie. Dane mogą być nadal możliwe do odzyskania.

## Pisanie

Strzałki są na tych samych klawiszach co `;` `.` `,` `/`. W polu tekstowym te klawisze wpisują znaki.

| Klawisz | Co wpisuje |
| --- | --- |
| `Fn` + `;` `.` `,` `/` | W górę, w dół, w lewo, w prawo |
| `Fn` + `Backspace` | Usuwa znak za kursorem |
| `Fn` + `` ` `` | Znak `` ` `` |
| `Fn` + `Shift` naciśnięte razem i puszczone | Włącza i wyłącza wielkie litery |
| `Alt` + `a` `c` `e` `l` `n` `o` `s` `x` `z` | ą ć ę ł ń ó ś ź ż |

Po rosyjsku `Alt` + `Shift` naciśnięte razem i puszczone przełącza alfabet łaciński i cyrylicę, a `РУС` albo `LAT` widać przez sekundę. Litery leżą jak na rosyjskiej klawiaturze, a `ё` jest pod `Fn` + `` ` ``. `Fn` + `;` `.` `,` `/` to dalej strzałki. Każda apka pamięta swój układ do ponownego uruchomienia Cardputera. Hasła i adresy w polach systemu oraz apka Hasła i 2FA zaczynają się od alfabetu łacińskiego.

Przytrzymany klawisz powtarza znak. Apki mają też własne klawisze.
