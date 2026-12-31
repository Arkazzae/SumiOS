# Inny firmware

[In English](../owner/firmware.md)

SumiOS może trzymać w pamięci flash, obok siebie, jeden inny firmware dla ESP32-S3 i uruchomić go, gdy o to poprosisz. Na razie działało to tylko w testach na komputerze i w emulatorze.

Włączenie zasilania, przycisk reset i komputer, który resetuje Cardputera przez USB, zawsze otwierają SumiOS.

<img src="../../tests/screens/guest-list-pl.png" width="240" alt="Wybór systemu: SumiOS, firmware w pamięci i pliki na karcie">

## Zanim coś wgrasz

- Taki firmware przejmuje całe urządzenie. Może czytać i zmieniać całą pamięć flash, razem z hasłami do Wi-Fi zapisanymi przez SumiOS, i wszystko na karcie. SumiOS nie może mu w tym przeszkodzić. Wgrywaj tylko to, czemu ufasz.
- Mieści się tylko jeden naraz. Wgranie następnego usuwa poprzedni razem z danymi.
- Zajmuje miejsce następnej aktualizacji SumiOS i część miejsca na apki. Apki, które mają ten sam plik na karcie, ustępują i wracają z niej.

## Wgranie i start

1. Skopiuj plik `.bin` do folderu `/firmware` na [karcie](apps.md#przygotuj-kartę). Musi być dla ESP32-S3: sama aplikacja albo cały obraz pamięci flash.
2. Otwórz **Ustawienia → Wybór systemu**, wybierz plik i naciśnij `Enter`. Pierwsze sprawdzenie niczego nie zmienia.
3. Ekran pokaże, ile plik zajmie i ile apek ustąpi. Wybierz **Wgraj**. `Esc` przerywa, a SumiOS zostaje taki, jaki był.
4. Przy **Gotowe do startu** wybierz **Uruchom**.

Jeśli widzisz **Najpierw restart**, SumiOS musi przejść na swoje główne miejsce. Wybierz **Uruchom ponownie**. Strona otworzy się sama jakieś pół minuty po restarcie.

Podczas wgrywania apki, Portal i pendrive muszą być zamknięte. Muzyka się zatrzyma.

## Przy każdym starcie

<img src="../../tests/screens/boot-key-pl.png" width="240" alt="Logo SumiOS, pasek postępu i klawisz Esc do wyboru systemu">

Gdy pod paskiem z logo SumiOS zobaczysz **Esc wybór systemu**, naciśnij `Esc`. Otworzysz listę, nawet jeśli pierwszy plik `.bin` dopiero trafił do `/firmware`. Jeśli masz [PIN](lock.md), wpisz go, żeby zobaczyć listę. Samo otwarcie listy niczego nie wgrywa.

Na naciśnięcie `Esc` masz 1,5 sekundy. Jeśli drugi system jest w pamięci lub SumiOS widział już plik na karcie, masz 2 sekundy i działają też `Enter` oraz `G0`. Bez naciśnięcia klawisza uruchomi się SumiOS. Z otwartej przy starcie listy wrócisz do niego po 10 sekundach bezczynności.

Podczas pierwszej konfiguracji i próbnego startu po aktualizacji SumiOS pomija skrót. Po pełnej instalacji przez USB logo widać już podczas sprawdzania systemu. Aktualizacja z pliku `.s3u` zachowuje dotychczasowy program rozruchowy, więc na starszej instalacji logo pojawi się później.

## Powrót

Naciśnij reset albo wyłącz i włącz Cardputera. Jeśli firmware zatrzyma się trzy razy z rzędu krótko po starcie, SumiOS wróci sam i pokaże **SumiOS wrócił**.

## Usuwanie

W wyborze systemu wskaż firmware w pamięci i naciśnij `Del`, a potem wybierz **Usuń**. Jego dane też znikną, a miejsce wróci do apek.

**Ustawienia → Aktualizacja** potrzebuje tego samego miejsca. Gdy w pamięci jest firmware, pokazuje **Drugi tor jest zajęty** i pyta, czy najpierw go usunąć.

## Co nie działa

- Aktualizacja, którą taki firmware sam pobiera, się nie uda. Skopiuj nowy plik na kartę i wgraj go tutaj.
- To, co zapisał, znika, gdy go usuniesz albo zastąpisz.
- Pliki zaszyfrowane, dla innych układów i za duże są odrzucane, a ekran mówi dlaczego.
