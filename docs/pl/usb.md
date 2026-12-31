# USB

[In English](../owner/usb.md)

Przez kabel USB działają trzy rzeczy. Na czas ich pracy znika port szeregowy.

## Pendrive

Komputer dostaje kartę pamięci jako dysk. Działało to na prawdziwym Cardputerze z Makiem. Windows i Linux nie były sprawdzane.

<img src="../../tests/screens/drive-off-pl.png" width="240" alt="Karta jako pendrive, przed Enterem">

1. Otwórz **Ustawienia → Pendrive** i naciśnij `Enter`.
2. Podłącz kabel USB z transmisją danych. Mac może pokazać dysk dopiero po pół minuty.
3. Na koniec wysuń dysk na komputerze. Karta wróci do Cardputera.

Komputer widzi wszystkie pliki na karcie, także konta i klucze. Wyjęcie kabla w trakcie zapisu może uszkodzić pliki.

## Pliki z przeglądarki

Portal USB pokazuje kartę w przeglądarce na podłączonym komputerze. Działał na Macu i na Linuksie Debian, jeszcze nie na Windowsie. Połączenie nie jest szyfrowane: używaj własnego komputera.

1. Otwórz **Ustawienia → Portal → Portal USB**.
2. Na komputerze otwórz `http://192.168.77.1`.
3. Wpisz sześć cyfr spod napisu **Kod parowania** na Cardputerze.

<img src="../../tests/screens/device-portal-pl.png" width="240" alt="Wiersze Portalu w Ustawieniach">

Masz okna **Pliki**, **Notatki**, **Rysowanie**, **Terminal** i **Ustawienia**, a w oknie **Sklep** instalujesz, aktualizujesz i usuwasz apki przez internet komputera. Otwarcie strony ustawia też zegar Cardputera, gdy nie ma on czasu albo ma zły. Po trzech błędnych kodach trzeba odczekać 30 sekund, a po każdym następnym dłużej.

`G0` zostawia Portal włączony, gdy używasz Cardputera. Ten sam wiersz znów pokazuje jego stronę i kod, a `Esc` na niej kończy wszystkie sesje. Gdy Portal działa, nie uruchomisz dużych apek, muzyki, pendrive'a, klawiatury USB ani aktualizacji z karty. Gdy na Cardputerze jest otwarta apka, strona nie zainstaluje ani nie usunie apek i nie zmieni kont.

Czarny kafelek w docku otwiera [ekran na żywo](../portal.md#live-screen) (po angielsku): widzisz Cardputera w przeglądarce i sterujesz nim z klawiatury komputera. Kodów i haseł tam nie widać.

Te same strony działają też [przez Wi-Fi](wifi.md#pliki-przez-wi-fi), bez kabla.

## Klawiatura i mysz

Otwórz apkę Klawiatura i mysz i naciśnij `Ctrl` + `U`: komputer zobaczy klawiaturę i mysz. `Tab` przełącza pisanie, mysz, slajdy i skróty. Działało tylko z symulowanym komputerem.

## Jeden plik przez port szeregowy

**Ustawienia → Portal → Jeden plik ze skryptu** czeka na plik, bez sterownika sieciowego: [przesyłanie plików](../../targets/s3/transfer.md) (po angielsku).
