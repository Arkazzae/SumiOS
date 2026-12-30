# Aktualizacje i powrót

[In English](../owner/updates.md)

SumiOS nie szuka aktualizacji w sieci. Nowsza wersja trafia na urządzenie jako plik na karcie albo [instalujesz ją od nowa](README.md#instalacja) przez USB. Dodaj `--import-settings` do polecenia `install`, żeby zachować ustawienia.

## Podpisana aktualizacja z karty

Każde [wydanie](https://github.com/Arkazzae/SumiOS/releases) ma podpisany plik `sumios-….s3u`, który system instaluje z karty w drugim miejscu w pamięci flash. Może go przygotować tylko posiadacz klucza projektu. Szczegóły opisuje [format aktualizacji](../../targets/s3/update/README.md) (po angielsku). Jeden Cardputer przeszedł tak z 0.1.0-alpha.7 na alpha.8.

<img src="../../tests/screens/device-update-pl.png" width="240" alt="Strona aktualizacji, zanim zajrzy na kartę">

1. Zmień nazwę pliku na `SUMIOS.S3U` i skopiuj go na kartę, poza folderami.
2. Otwórz **Ustawienia → Aktualizacja** i naciśnij `Enter` na **Szukaj aktualizacji**. Muzyka się zatrzyma.
3. Gdy pokaże nową wersję, wybierz **Zainstaluj teraz**. `Esc` przerywa, a stara wersja zostaje.

- Bateria musi mieć co najmniej 20%.
- Restart jest automatyczny, a nowa wersja dostaje jedną próbę. Musi narysować ekran, a potem działać przez 20 sekund. Jeśli tego nie zrobi, uruchomi się poprzednia.

## Gdy system ciągle się zatrzymuje

Gdy zatrzyma się trzy razy z rzędu, startuje mały system ratunkowy z komunikatem **System zatrzymał się trzy razy.** Zmiany w nim znikają po restarcie. Zainstaluj system od nowa przez USB.

## Zacznij od nowa

**Ustawienia → O urządzeniu → Wymaż wszystko** czyści ustawienia, sieci, sparowane urządzenia Bluetooth, [PIN](lock.md) i to, co apki zapisały w urządzeniu. Karta i zainstalowane apki zostają.

## Kopia i przywracanie

Kopia to cała pamięć flash, z dowolnym systemem. Może zawierać hasła, więc jej nie udostępniaj. Nie obejmuje karty: tę skopiuj na komputerze.

Zapisz ją, niczego nie zmieniając, instalatorem z wydania:

```sh
python3 -IBS sumios-…-install.pyz backup PORT original.s3bak
```

Przywróć:

```sh
python3 -IBS sumios-…-install.pyz restore PORT original.s3bak
```

Wpisz wersję w nazwie pliku. `PORT` to port szeregowy USB Cardputera, na przykład `/dev/cu.usbmodem1101`. Jeśli urządzenie nie jest widoczne, przytrzymaj `G0` przy resecie albo podłączaniu. Przywracanie było sprawdzane tylko na symulowanym układzie.
