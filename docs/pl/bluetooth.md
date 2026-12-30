# Bluetooth

[In English](../owner/bluetooth.md)

Przez Bluetooth Cardputer jest klawiaturą i myszą dla komputera, telefonu lub tabletu, bez kabla. Nie odtwarza dźwięku przez Bluetooth i sam nie przyjmuje klawiatur ani słuchawek.

Część, która steruje radiem, jest dziełem Espressif, producenta układu, i ma zamknięty kod. Parowanie, klucze i wszystko powyżej są otwarte.

## Sparuj urządzenie

1. Otwórz **Ustawienia → Bluetooth** i włącz **Bluetooth**.
2. Wybierz **Sparuj urządzenie**.
3. Na drugim urządzeniu otwórz ustawienia Bluetooth i wybierz Cardputer.
4. Wpisz tam sześć cyfr z ekranu Cardputera.

<img src="../../tests/screens/bluetooth-code-pl.png" width="240" alt="Kod do wpisania na drugim urządzeniu">

Cardputer pamięta cztery urządzenia. Aby usunąć jedno z nich, wskaż je w **Ustawienia → Bluetooth** i wybierz **Zapomnij**, a na drugim urządzeniu też usuń Cardputer.

## Pisanie i wskaźnik

Otwórz apkę Klawiatura i mysz. Sparowane urządzenie łączy się samo, także po [odblokowaniu](lock.md) Cardputera. `Tab` przełącza pisanie, mysz, slajdy i skróty. `Ctrl` + `U` przechodzi na [kabel USB](usb.md#klawiatura-i-mysz) i z powrotem.

## Kiedy jest włączony

Bluetooth nadaje na stronie parowania i wtedy, gdy korzysta z niego Klawiatura i mysz lub Sushi. Może też nadawać do pół minuty później. Gdy **Bluetooth** jest wyłączony w Ustawieniach, nie nadaje nic.

Bluetooth i Wi-Fi działają na zmianę. Komunikat „Radia używa teraz Wi-Fi” oznacza, że jakaś apka jeszcze potrzebuje sieci: zamknij ją i spróbuj ponownie. Gdy działa Bluetooth, apki nie dostają nic przez Wi-Fi.
