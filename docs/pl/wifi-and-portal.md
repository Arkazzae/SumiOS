# Wi-Fi i Portal

[In English](../owner/wifi-and-portal.md)

Wi-Fi, parowanie i aktualizacje przez Wi-Fi działały dotąd tylko w testach na komputerze, a nie na prawdziwym Cardputerze. Jeśli coś zawiedzie, [daj nam znać](https://github.com/Arkazzae/SumiOS/issues). Aplikacje i aktualizacje możesz też wgrać [z karty](apps.md#aplikacja-z-pliku).

## Połącz z Wi-Fi

1. Otwórz **Ustawienia → Wi-Fi → Dodaj sieć**.
2. Wybierz swoją sieć. Jeśli jest ukryta, wybierz **Inna sieć** i wpisz jej nazwę.
3. Wpisz hasło i naciśnij `Enter`.

Działają sieci 2,4 GHz: otwarte oraz z hasłem WPA2 lub WPA3. Nie działają sieci 5 GHz, WEP, takie, które pytają o nazwę użytkownika, ani hotelowe i kawiarniane ze stroną logowania.

Urządzenie pamięta osiem sieci. Dziewiąta zastępuje tę, której najdłużej nie używano. Żeby usunąć sieć, naciśnij na niej `Enter` i wybierz **Zapomnij**.

Radio włącza się tylko wtedy, gdy coś go potrzebuje, dlatego ikony Wi-Fi często nie widać. Raz dziennie urządzenie ustawia zegar i szuka aktualizacji.

## Otwórz Portal

Portal pokazuje Cardputera w przeglądarce na komputerze albo telefonie w tej samej sieci. Używaj go tylko w domu, bo połączenie nie jest szyfrowane.

1. Otwórz **Ustawienia → Portal** i włącz **Portal**.
2. W przeglądarce otwórz `http://sumi.local` albo adres z ekranu Cardputera.
3. Wpisz sześć cyfr z ekranu Cardputera.

<img src="../../tests/screens/portal-code-named-pl.png" width="240" alt="Portal z sześciocyfrowym kodem i dwoma adresami pod spodem">

Po połączeniu każdej przeglądarki kod się zmienia. Zobaczysz go znowu, gdy otworzysz wiersz **Parowanie**. Połączona przeglądarka zostaje zapamiętana na 90 dni od ostatniej wizyty, a może ich być osiem. Po trzech błędnych kodach trzeba odczekać 30 sekund, a po każdym następnym dłużej.

Portal działa, dopóki go nie wyłączysz, nie zniknie sieć albo urządzenie nie uruchomi się ponownie.

> Następne wydanie: Portal działa przez kabel USB pod adresem `http://192.168.77.1`. Wi-Fi w tamtym systemie jeszcze nie ma.

## Co można zrobić w przeglądarce

| Okno | Do czego służy |
| --- | --- |
| **Ekran na żywo** | Podgląd ekranu. **Steruj klawiaturą** wysyła klawisze do Cardputera, a dwa razy `Esc` oddaje klawiaturę. Naraz mogą patrzeć dwie przeglądarki |
| **Pliki** | Przeglądanie karty, tworzenie folderów, zmiana nazw, pobieranie i usuwanie |
| **Notatki** | Pisanie notatek, które otworzy aplikacja Notatki |
| **Rysowanie** | Rysowanie albo wstawianie zdjęcia |
| **Sklep** | Instalowanie, aktualizowanie i usuwanie aplikacji |
| **Ustawienia** | Zmiana jasności, głośności, zegara i języka |

Żeby wysłać pliki, otwórz **Pliki**, wejdź do folderu i upuść je na okno albo użyj **Wyślij pliki**. Aplikacje wgrywaj do `apps`, książki do `books`, notatki do `notes`.
