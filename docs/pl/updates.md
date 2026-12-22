# Aktualizacje i powrót

[In English](../owner/updates.md)

Aktualizacja wymienia sam system. Ustawienia, aplikacje i karta zostają. Nic nie instaluje się samo.

## Aktualizacja z karty

1. Pobierz `sumios-<wersja>.update` ze [strony wydań](https://github.com/Arkazzae/SumiOS/releases).
2. Skopiuj plik do głównego katalogu karty, nie do folderu.
3. Otwórz **Ustawienia → Aktualizacja** i wybierz **Zainstaluj teraz**.

## Aktualizacja przez Wi-Fi

Otwórz **Ustawienia → Aktualizacja**. Urządzenie poszuka nowej wersji i pokaże, co w niej jest. Wybierz **Zainstaluj teraz**.

Raz dziennie szuka też samo i pokazuje nową wersję obok pozycji **Aktualizacja**. Wszystkie dotychczasowe wersje są testowe, więc zostaw włączone **Ustawienia → O urządzeniu → Wersje testowe**.

## W trakcie instalacji

- Bateria musi mieć co najmniej 20%.
- `Esc` przerywa, a stara wersja zostaje.
- Urządzenie sprawdza, czy aktualizację podpisał SumiOS, i uruchamia się ponownie.

Nowa wersja ma jedną próbę. W ciągu 20 sekund musi pokazać ekran główny, a potem działać przez kolejne 20. Nie wyłączaj wtedy urządzenia. Jeśli nowa wersja się wysypie, zawiesi albo straci zasilanie, wróci poprzednia i napisze o tym:

<img src="../../tests/screens/update-did-not-start-pl.png" width="240" alt="Okno z wiadomością, że wróciła poprzednia wersja, bo nowa nie ruszyła">

Tę samą wersję możesz wypróbować ponownie przez **Zainstaluj jeszcze raz**.

> Następne wydanie: plik aktualizacji to `SUMIOS.S3U` w głównym katalogu karty. Otwórz System, naciśnij `C`, potem `I`. Gdy zobaczysz **Naciśnij RST, by uruchomić**, naciśnij przycisk reset.

## Gdy system ciągle się zatrzymuje

[Zainstaluj go od nowa](README.md#instalacja) przez USB. To kasuje ustawienia i aplikacje w pamięci flash. Karta zostaje nietknięta.

> Następne wydanie: po trzech zatrzymaniach z rzędu, każdym w ciągu minuty od startu, zobaczysz **System zatrzymał się trzy razy.** i pięć małych narzędzi, które niczego nie zapisują. Reset ponownie uruchamia zwykły system.

## Powrót do starszej wersji

**Ustawienia → Aktualizacja** nigdy nie proponuje starszej wersji. Są dwa sposoby, oba z programem `esptool` na komputerze:

- wgraj pełny obraz starszego wydania, co kasuje ustawienia i aplikacje w pamięci flash: `esptool write-flash 0 sumios-<wersja>-full.bin`
- [przywróć kopię](#kopia-zapasowa) zrobioną wcześniej

## Kopia zapasowa

Potrzebujesz [Pythona](https://www.python.org/downloads/) i wiersza poleceń. Program instaluje się raz:

```sh
pip install esptool
```

Tak zapiszesz wszystko, co jest w urządzeniu, niezależnie od tego, jaki ma system:

```sh
esptool read-flash 0 0x800000 backup.bin
```

A tak to przywrócisz:

```sh
esptool write-flash 0 backup.bin
```

Jeśli program nie widzi urządzenia, przytrzymaj `G0`, gdy je podłączasz. W kopii są Twoje hasła do Wi-Fi w czytelnej postaci, więc nikomu jej nie dawaj. Karty w niej nie ma: skopiuj ją osobno na komputerze.
