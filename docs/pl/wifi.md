# Wi-Fi

[In English](../owner/wifi.md)

SumiOS łączy się z sieciami 2,4 GHz: otwartymi oraz z hasłem WPA2 lub WPA3. Nie łączy się z sieciami 5 GHz, z sieciami, które pytają o nazwę użytkownika, ani ze starymi WEP i WPA. Nie otworzy też strony logowania, jaką mają na przykład hotele.

Sterownik Wi-Fi pochodzi od firmy Espressif, producenta układu, i ma zamknięty kod. Poza nim i sterownikiem [Bluetooth](bluetooth.md) cały SumiOS jest otwarty.

## Połącz się z siecią

Przy pierwszym uruchomieniu wybór sieci jest zaraz po języku. **Dalej bez Wi-Fi** go pomija. Później:

1. Otwórz **Ustawienia → Wi-Fi → Dodaj sieć**.
2. Wybierz swoją sieć i naciśnij `Enter`. Kłódka oznacza sieć z hasłem. Jeśli sieć ukrywa nazwę, wybierz **Inna sieć** i wpisz nazwę.
3. Wpisz hasło i naciśnij `Enter`.

<img src="../../tests/screens/wifi-add-pl.png" width="240" alt="Sieci w pobliżu, z kłódką i siłą sygnału każdej z nich">

Urządzenie pamięta osiem sieci. Dziewiąta zajmuje miejsce tej, z której najdłużej nie korzystasz. Żeby usunąć sieć, wybierz ją w **Ustawienia → Wi-Fi**, a potem **Zapomnij**.

## Kiedy działa

Wi-Fi włącza się, gdy potrzebuje go apka, a wyłącza około pół minuty po ostatniej z nich. Dlatego pierwsze pobranie trwa kilka sekund dłużej, a brak ikony na górze nie oznacza, że coś nie działa. Apka, która pisze, że nie ma sieci, spróbuje jeszcze raz, gdy naciśniesz jej klawisz.

Żeby Wi-Fi się nie włączało, otwórz **Ustawienia → Wi-Fi** i wyłącz **Wi-Fi**. Zapisane sieci zostają.

## Z komputera

[Portal USB](usb.md#pliki-z-przeglądarki) pokazuje zapisane sieci w **Ustawienia → Łączność**. Możesz tam dodać lub zapomnieć sieć, bez wpisywania hasła na małej klawiaturze.

## Pliki przez Wi-Fi

Portal pokazuje kartę pamięci w przeglądarce komputera lub telefonu w tej samej sieci. Na telefonie jeszcze nie był sprawdzony.

1. Otwórz **Ustawienia → Portal → Portal Wi-Fi** i naciśnij `Enter`.
2. W przeglądarce otwórz adres z ekranu albo zeskanuj telefonem kod QR.
3. Wpisz sześć cyfr z Cardputera.

<img src="../../tests/screens/device-portal-code-pl.png" width="240" alt="Kod parowania, adres i jego kod QR">

Inni w tej sieci mogliby podejrzeć przesyłane dane. Mogliby też przejąć Twoją sesję, oglądać ekran i zmieniać lub usuwać pliki i ustawienia, dopóki Portal działa. Dlatego hasła, klucze i pliki w `/passwords` wymagają [kabla](usb.md#pliki-z-przeglądarki), [ekran na żywo](../portal.md#live-screen) (po angielsku) nie przyjmuje klawiszy, a w sieci bez hasła Portal się nie włączy. Używaj go tylko w sieci, której użytkownikom ufasz.

`Esc` zamyka stronę, a Portal działa dalej: widać to po małym oknie obok ikony Wi-Fi. Wyłączysz go tym samym przełącznikiem. Kończy się też po dziesięciu minutach bez użycia, po dziesięciu błędnych kodach i po utracie Wi-Fi. Po restarcie jest wyłączony. [PIN](lock.md) go nie kończy: gdy urządzenie jest zablokowane, nowej przeglądarki nikt nie sparuje, ale sparowana wcześniej nadal ma dostęp do plików. Wyłącz Portal, żeby wylogować wszystkie przeglądarki. Duże apki, muzyka i pendrive muszą poczekać, aż się skończy.

## Czas

Gdy **Ustawienia → Czas → Ustaw automatycznie** jest włączone, godzina przychodzi z internetu po połączeniu, raz dziennie, dla miasta z wiersza **Strefa**. Zegar idzie dalej, gdy Wi-Fi jest wyłączone. **Synchronizuj** pyta o godzinę od razu.

## Czego jeszcze nie ma

Aktualizacji systemu przez Wi-Fi. Przychodzą [z karty](updates.md).
