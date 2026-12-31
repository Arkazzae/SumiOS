#!/usr/bin/env python3
"""Bundle the two built SumiOS apps with selected, verified model files."""

import argparse
import zipfile

from assets import BUILD, HERE, NAMES, ROOT, check, index

INTRO = """Tłumacz PL ↔ EN 0.2.0 dla SumiOS na Cardputerze ADV

Rozpakuj foldery apps oraz translator do głównego katalogu karty FAT32.
Zostaw inne aplikacje w apps. Włącz aplikacje spoza Sklepu w Ustawieniach
w sekcji O urządzeniu. Zamknij Portal i otwórz Tłumacz.

Wpisz krótkie zdanie i naciśnij Enter. Tab zmienia kierunek. Esc przerywa.
Przy pustym tekście strzałka w dół otwiera Modele tłumacza. Możesz też uruchomić
je bezpośrednio. Tab zmienia kierunek, strzałki góra i dół wybierają Q4 lub INT8.
Enter sprawdza i włącza wybrany model. Esc wraca do tłumacza po otwarciu z niego.
Ustawienia obu kierunków są niezależne. Modele już na karcie działają offline.
Pobranie brakujących plików wymaga publikacji wydania translator-models-v2
i wdrożenia GitHub Pages. Wersja lokalna była testowana z symulowanym serwerem.

Tłumacz nie wysyła tekstu do sieci. Obsługuje maksymalnie 96 bajtów UTF-8
i 19 fragmentów słów. To prototyp. Tłumaczenie może długo trwać, zawierać
błędy lub powtórzenia. Wyświetlany czas zależy od urządzenia i karty.

Modele Firefox Translations są dostępne na licencji MPL 2.0.
https://github.com/mozilla/translations
Opis zmian, źródła i licencję znajdziesz w folderze source. Plik prepare.py
zawiera adresy źródłowe i sumy kontrolne. Pełny zestaw przygotowuje
python3 tools/translator/assets.py w katalogu SumiOS.
"""


def bundle(variant):
    folder = BUILD / "release-models"
    check(index(folder))
    path = BUILD / f"translator-pl-en-{variant}.zip"
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=5) as z:
        for app in ("translator.app", "mtmodels.app"):
            z.write(BUILD / "package" / app, f"apps/{app}")
        if variant != "lite":
            for name in NAMES:
                if variant == "all" or not name.endswith(".net") or name.endswith(f"-{variant}.net"):
                    z.write(folder / name, f"translator/mt2/{name}")
            for pair in ("plen", "enpl"):
                z.writestr(f"translator/mt2/{pair}.use", b"MTI8" if variant == "int8" else b"MTQ4")
        z.writestr("translator/START.txt", INTRO)
        z.write(ROOT / "LICENSES/Mozilla-CA-MPL-2.0.txt", "translator/source/MPL-2.0.txt")
        z.write(ROOT / "LICENSE", "translator/source/LICENSE")
        for src in sorted(HERE.rglob("*")):
            if src.is_file() and src.suffix in {".c", ".h", ".py", ".md", ".json", ".svg"}:
                z.write(src, "translator/source/" + src.relative_to(HERE).as_posix())
    with zipfile.ZipFile(path) as z:
        if bad := z.testzip():
            raise ValueError(f"Bad ZIP member {bad}")
    print(path, path.stat().st_size)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("variant", choices=("lite", "q4", "int8", "all"))
    bundle(parser.parse_args().variant)
