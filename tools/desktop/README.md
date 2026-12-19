# Pulpit SumiOS na komputerze

Uruchom z głównego katalogu repozytorium na Node.js 22 lub nowszym.

```sh
node tools/desktop/install.mjs --standalone /tmp/SumiOS-Chat.html
```

Otwórz wynik w przeglądarce. Pulpit zawiera okna czatu AI i VPN Maca. Skrypt osadza tapetę, ikony i kod obu okien. Aby dodać te okna do pełnego eksportu pulpitu z 18 grudnia, podaj ścieżkę do oryginalnego pliku zamiast `--standalone` oraz osobny plik wynikowy. Integrator wymaga zgodnej wersji szablonu i sprawdza każdą zmianę przed zapisem. Fragment `#chat` otwiera czat, a `#vpn` panel VPN.

## VPN Maca i Portal urządzenia

[Panel VPN Maca](vpn.md) wymaga lokalnego mostu do odczytu stanu połączeń. Domyślnie działa w trybie podglądu. Możesz go uruchomić bez czatu i bez kluczy. Instrukcje dla [mostu OpenCode](opencode.md) opisują tryb z czatem.

Ustawienia Cardputera znajdziesz w [Portalu urządzenia](../../docs/portal.md). W tej samej zaufanej sieci LAN otwórz adres HTTP z ekranu Cardputera i wpisz kod parowania. Możesz zmienić ekran, dźwięk, czas, język i Bluetooth. Wi-Fi i VPN są tylko do odczytu. Portal nie wymaga podawania danych logowania do sieci ani VPN. Przed próbą użycia [eksperymentalnego klienta Tailscale na Cardputerze](../../apps/vpn/README.md) wyłącz Portal. Stan VPN na Macu nie potwierdza połączenia urządzenia.

## Czat AI

Do pracy nad samym klientem użyj `python3 -m http.server 8080 --bind 127.0.0.1 --directory tools/desktop` i otwórz [czat](http://127.0.0.1:8080/). Ten wariant ułatwia ustawienie konkretnego źródła CORS. Portal urządzenia pozostaje oddzielny.

Wybierz profil nad rozmową i sprawdź nazwę modelu w ustawieniach. GPT, Google i Anthropic mają stałe adresy i wymagają klucza. Ollama domyślnie używa lokalnego portu 11434 bez klucza. Własny serwer musi obsługiwać Chat Completions, w tym żądanie z `stream: true`. Wpisz pełny URL HTTPS. HTTP działa tylko na adresie pętli zwrotnej. Klient obsługuje odpowiedzi SSE i JSON. Serwer musi dopuszczać połączenia z przeglądarki przez CORS. Na żądania do api.anthropic.com klient dodaje nagłówek dostępu [opisany przez Anthropic](https://github.com/anthropics/anthropic-sdk-typescript/issues/248).

Używaj zaufanego, prywatnego pulpitu. Przeglądarka wysyła historię bieżącej rozmowy bezpośrednio do wybranego API. Rozmowy, adresy i nazwy modeli zapisują się w localStorage, oddzielnie dla każdego źródła strony. Klucze są w pamięci okna do zamknięcia lub przeładowania. Minimalizacja zachowuje klucze. Nie umieszczaj sekretów w wiadomościach, nazwach modeli ani adresach.

## Testy

```sh
node --test tools/desktop/transport.test.mjs
node tools/desktop/browser.test.cjs file:///tmp/SumiOS-Chat.html
```

Druga komenda wymaga pakietu Playwright z Chromium. Zawsze uruchamia test klienta z serwera na pętli zwrotnej. Opcjonalny argument dodatkowo sprawdza wygenerowany pulpit lub pełny lokalny URL z `#chat`. Test przechwytuje ruch do dostawców i używa fikcyjnych danych.
