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

Gdy w pamięci jest firmware albo w `/firmware` są pliki, SumiOS przed ekranem głównym pokazuje przez dwie sekundy pasek. Naciśnij `Enter` lub `G0`, żeby otworzyć wybór systemu. Bez klawisza startuje SumiOS, a wybór systemu sam przechodzi do niego po 10 sekundach.

Jeśli jest ustawiony [PIN](lock.md), po `Enter` najpierw go wpisz, a potem otworzy się wybór systemu.

## Powrót

Naciśnij reset albo wyłącz i włącz Cardputera. Jeśli firmware zatrzyma się trzy razy z rzędu krótko po starcie, SumiOS wróci sam i pokaże **SumiOS wrócił**.

## Usuwanie

W wyborze systemu wskaż firmware w pamięci i naciśnij `Del`, a potem wybierz **Usuń**. Jego dane też znikną, a miejsce wróci do apek.

**Ustawienia → Aktualizacja** potrzebuje tego samego miejsca. Gdy w pamięci jest firmware, pokazuje **Drugi tor jest zajęty** i pyta, czy najpierw go usunąć.

## Co nie działa

- Aktualizacja, którą taki firmware sam pobiera, się nie uda. Skopiuj nowy plik na kartę i wgraj go tutaj.
- To, co zapisał, znika, gdy go usuniesz albo zastąpisz.
- Pliki zaszyfrowane, dla innych układów i za duże są odrzucane, a ekran mówi dlaczego.
