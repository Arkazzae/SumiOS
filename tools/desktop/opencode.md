# Lokalny most do OpenCode

Na zaufanym komputerze uruchom z katalogu repozytorium poniższe polecenie w Pythonie 3.9 lub nowszym. Podstaw identyfikatory dostawcy i modelu, dokładny adres bazowy HTTPS z konfiguracji oraz ścieżkę do zaufanego, samodzielnego eksportu pulpitu z czatem.

```sh
python3 -B tools/desktop/opencode.py --provider demo --model model-id \
  --desktop /tmp/SumiOS-Desktop.html --port 49841 \
  --upstream https://example.test/v1 --key-file "$HOME/.config/sumi/token"
```

Otwórz [pulpit](http://127.0.0.1:49841/SumiOS-Desktop.html#chat). Wybierz własny serwer, wpisz `http://127.0.0.1:49841/v1/chat/completions` i identyczny model. Pozostaw klucz pusty. Opcjonalne `--no-thinking` dodaje `chat_template_kwargs.enable_thinking=false` dla serwerów obsługujących tę opcję. Zatrzymaj most przez Ctrl+C.

Most odczytuje `~/.config/opencode/opencode.jsonc` jako zwykły JSON bez komentarzy. Sprawdza model i dokładną zgodność `options.baseURL` z parametrem kończącym się na `/v1`. Z opcją `--key-file` przy wysłaniu wiadomości odczytuje wyłącznie osobny token. Zapisz go w prywatnym pliku poza repozytorium, w jednym wierszu ASCII bez spacji, maksymalnie 4096 bajtów łącznie z końcem wiersza. Plik musi być zwykłym plikiem bieżącego użytkownika z uprawnieniami np. `0600`. Dowiązania symboliczne i błędy odczytu blokują żądanie. Tylko pominięcie opcji `--key-file` włącza odczyt klucza typu `api` tego dostawcy z `~/.local/share/opencode/auth.json`. Wysyła rozmowę przez HTTPS do ścieżki `/chat/completions` pod tym adresem. Klucz pozostaje poza pulpitem. Przeglądarka zachowuje lokalną historię rozmów.

Serwer nasłuchuje tylko na `127.0.0.1` i wymaga zgodnego źródła strony. Inne programy na komputerze mogą ustawić taki sam nagłówek i korzystać z limitów konta. Uruchamiaj go tylko na czas pracy. Do sprawdzenia na fikcyjnych danych służy `python3 -B tools/desktop/test_opencode.py`.
