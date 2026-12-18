# Czat AI w SumiOS

Uruchom z głównego katalogu repozytorium na Node.js 22 lub nowszym.

```sh
node tools/desktop/install.mjs --standalone /tmp/SumiOS-Chat.html
```

Otwórz wynik w przeglądarce. To mały pulpit z jednym działającym oknem. Skrypt osadza tapetę z repozytorium, ikonę i kod czatu. Aby włączyć czat do pełnego eksportu pulpitu z 18 grudnia, podaj ścieżkę do oryginalnego pliku zamiast `--standalone` oraz osobny plik wynikowy. Integrator wymaga zgodnej wersji szablonu i sprawdza każdą zmianę przed zapisem. Fragment `#chat` otwiera okno w pełnym pulpicie.

Do pracy nad samym klientem użyj `python3 -m http.server 8080 --bind 127.0.0.1 --directory tools/desktop` i otwórz [czat](http://127.0.0.1:8080/). Ten wariant ułatwia ustawienie konkretnego źródła CORS. Portal urządzenia pozostaje oddzielny.

Wybierz profil nad rozmową i sprawdź nazwę modelu w ustawieniach. GPT, Google i Anthropic mają stałe adresy i wymagają klucza. Ollama domyślnie używa lokalnego portu 11434 bez klucza. Własny serwer musi obsługiwać Chat Completions, w tym żądanie z `stream: true`. Wpisz pełny URL HTTPS. HTTP działa tylko na adresie pętli zwrotnej. Klient obsługuje odpowiedzi SSE i JSON. Serwer musi dopuszczać połączenia z przeglądarki przez CORS. Na żądania do api.anthropic.com klient dodaje nagłówek dostępu [opisany przez Anthropic](https://github.com/anthropics/anthropic-sdk-typescript/issues/248).

Używaj zaufanego, prywatnego pulpitu. Przeglądarka wysyła historię bieżącej rozmowy bezpośrednio do wybranego API. Rozmowy, adresy i nazwy modeli zapisują się w localStorage, oddzielnie dla każdego źródła strony. Klucze są w pamięci okna do zamknięcia lub przeładowania. Minimalizacja zachowuje klucze. Nie umieszczaj sekretów w wiadomościach, nazwach modeli ani adresach.

## Testy

```sh
node --test tools/desktop/transport.test.mjs
node tools/desktop/browser.test.cjs file:///tmp/SumiOS-Chat.html
```

Druga komenda wymaga pakietu Playwright z Chromium. Zawsze uruchamia test klienta z serwera na pętli zwrotnej. Opcjonalny argument dodatkowo sprawdza wygenerowany pulpit lub pełny lokalny URL z `#chat`. Test przechwytuje ruch do dostawców i używa fikcyjnych danych.
