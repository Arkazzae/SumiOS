# PIN

[In English](../owner/lock.md)

PIN zatrzyma kogoś, kto weźmie Cardputera do ręki. Niczego nie szyfruje: zobacz, [przed czym nie chroni](#przed-czym-nie-chroni).

## Ustaw go

1. Otwórz **Ustawienia → Blokada ekranu → Ustaw PIN**.
2. Wpisz od 4 do 8 cyfr i naciśnij `Enter`, potem jeszcze raz te same.

Od tej pory urządzenie blokuje się przy każdym włączeniu. **Blokuj** mówi, kiedy jeszcze: **Po wygaszeniu**, **Minutę po wygaszeniu**, **5 min po wygaszeniu** albo **Tylko po włączeniu**. `Fn` + `L` blokuje od razu.

Nie blokuje się w trakcie nagrywania, przesyłania ani aktualizacji, tylko zaraz po ich końcu. `Fn` + `L` najpierw kończy nagranie, tak jak `G0`.

**Zmień PIN** i **Wyłącz PIN** pytają o obecny.

## Odblokuj

<img src="../../tests/screens/lock-clock-pl.png" width="480" alt="Zegar z małą kłódką obok baterii"> <img src="../../tests/screens/lock-typed-pl.png" width="480" alt="Cztery kropki zamiast cyfr PIN-u">

Wpisz PIN i naciśnij `Enter`. Pierwsza cyfra otwiera ekran PIN-u. Wrócisz do poprzednio otwartej apki.

Gdy ekran się blokuje, Cardputer przestaje pisać na komputerze i puszcza klawisze. Przez Bluetooth może jeszcze wysłać do czterech znaków z Sushi, które wcześniej trafiły do radia. Po odblokowaniu ekranu Klawiatura i mysz łączy się ponownie. W Sushi trzeba jeszcze raz uruchomić wpisywanie tekstu.

| Gdy jest zablokowany | |
| --- | --- |
| Działa | Muzyka, która gra, jej głośność z `Fn`, Wi-Fi, pendrive, który komputer już ma, przeglądarki, które są już sparowane |
| Nie działa | Każdy inny klawisz, parowanie nowej przeglądarki, kod Portalu |

Minutnik, który się skończy, i tak dzwoni. Na ekranie jest wtedy nazwa jego apki, a `Enter` go wyłącza. Inne [powiadomienia](keys.md#powiadomienia) przychodzą bez dźwięku, a blokada mówi tylko, ile ich jest. Po odblokowaniu są na liście.

## Zły albo zapomniany PIN

Po pięciu złych z rzędu czekasz 30 sekund, a po każdym kolejnym 1, 2, 5 i potem 15 minut. Wyłączenie urządzenia nie skraca czekania: zaczyna się ono od nowa.

Zapomnianego PIN-u nikt nie odczyta. Od pierwszego czekania `Tab` otwiera **Nie pamiętasz? Wymaż urządzenie**. Pyta dwa razy, a potem robi to samo co **Ustawienia → O urządzeniu → Wymaż wszystko**:

| Znika | Zostaje |
| --- | --- |
| Ustawienia, PIN, sieci Wi-Fi, sparowane urządzenia Bluetooth, to, co apki zapisały w urządzeniu, czas spędzony w grach | Karta pamięci ze wszystkimi plikami, także z kontami apek, bo tam są trzymane. Zainstalowane apki i system |

Gdy na ekranie jest **Nie można odczytać PIN-u**, zapis jest uszkodzony albo pochodzi z nowszej wersji. Wtedy pomaga tylko wymazanie albo zainstalowanie tamtej wersji od nowa.

## Przed czym nie chroni

- Kartę pamięci odczyta każdy komputer. Wyjmij ją, jeśli jest na niej coś prywatnego.
- Kto ma kabel i trochę czasu, skopiuje pamięć flash i odczyta jej zawartość. PIN nie jest tam zapisany wprost, ale tak mało cyfr komputer sprawdzi po kolei.
- Przez kabel da się zainstalować system bez blokady.
- [Firmware, który sam wgrasz](firmware.md), może odczytać wszystko, co jest na urządzeniu, i nie pyta o PIN. Żeby uruchomić go z wyboru systemu, trzeba podać PIN.
- Przeglądarka sparowana wcześniej ma dostęp do plików także wtedy, gdy urządzenie jest zablokowane.
