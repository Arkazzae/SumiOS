# Aktualizacje i powrót

[In English](../owner/updates.md)

Dla tego systemu nie są publikowane żadne aktualizacje i sam ich nie szuka. Nowsza wersja trafia na urządzenie tak jak pierwsza: zbuduj ją i [zainstaluj](README.md#instalacja). Dodaj `--import-settings` do polecenia `install`, żeby zachować ustawienia.

## Podpisana aktualizacja z karty

System umie zainstalować z karty podpisany plik `SUMIOS.S3U` w drugim miejscu w pamięci flash. Może go przygotować tylko posiadacz klucza projektu. Kroki opisuje [format aktualizacji](../../targets/s3/update/README.md) (po angielsku). Działało to wyłącznie na symulowanym układzie.

<img src="../../tests/screens/device-update-pl.png" width="240" alt="Strona aktualizacji, zanim zajrzy na kartę">

1. Skopiuj `SUMIOS.S3U` na kartę, poza folderami.
2. Otwórz **Ustawienia → Aktualizacja** i naciśnij `Enter` na **Szukaj aktualizacji**. Muzyka się zatrzyma.
3. Gdy pokaże nową wersję, wybierz **Zainstaluj teraz**. `Esc` przerywa, a stara wersja zostaje.

- Bateria musi mieć co najmniej 20%.
- Restart jest automatyczny, a nowa wersja dostaje jedną próbę. Musi narysować ekran, a potem działać przez 20 sekund. Jeśli tego nie zrobi, uruchomi się poprzednia.

## Gdy system ciągle się zatrzymuje

Gdy zatrzyma się trzy razy z rzędu, startuje mały system ratunkowy z komunikatem **System zatrzymał się trzy razy.** Zmiany w nim znikają po restarcie. Zainstaluj system od nowa przez USB.

## Zacznij od nowa

**Ustawienia → O urządzeniu → Wymaż wszystko** czyści ustawienia i to, co apki zapisały w urządzeniu. Karta i zainstalowane apki zostają.

## Kopia i przywracanie

Kopia to cała pamięć flash, z dowolnym systemem. Może zawierać hasła, więc jej nie udostępniaj. Nie obejmuje karty: tę skopiuj na komputerze.

Zapisz ją, niczego nie zmieniając, zbudowanym instalatorem:

```sh
python3 -IBS sumios-s3-install.pyz backup PORT original.s3bak
```

Przywróć:

```sh
python3 -IBS sumios-s3-install.pyz restore PORT original.s3bak
```

`PORT` to port szeregowy USB Cardputera, na przykład `/dev/cu.usbmodem1101`. Jeśli urządzenie nie jest widoczne, przytrzymaj `G0` przy resecie albo podłączaniu. Przywracanie było sprawdzane tylko na symulowanym układzie.
