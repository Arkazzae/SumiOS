#!/usr/bin/env python3
"""Replay 50 fixed sentences and optionally compare two host runners and card layouts."""

import argparse
import re
import subprocess
from pathlib import Path

SAMPLES = {
    "pl-en": [
        "Cześć!",
        "Dzień dobry!",
        "Dobranoc.",
        "Dziękuję bardzo.",
        "Przepraszam.",
        "Ile to kosztuje?",
        "Miłego dnia!",
        "Gdzie jest najbliższy dworzec?",
        "Czy mogę zapłacić kartą?",
        "To jest mój pies.",
        "Czy możesz mi pomóc?",
        "Lubię czarną kawę.",
        "Co robisz jutro?",
        "Mam na imię Adam.",
        "Czy masz czas?",
        "  Gdzie   jest hotel? ",
        "Potrzebuję biletu do Warszawy.",
        "Chcę kupić chleb i mleko.",
        "Pociąg odjeżdża o 10.",
        "Kiedy wracasz do domu?",
        "Zgubiłem telefon.",
        "Do zobaczenia!",
        "Nie rozumiem.",
        "Mieszkamy w Polsce.",
        "Woda z cytryną, proszę.",
    ],
    "en-pl": [
        "Hello!",
        "Good morning!",
        "Thank you very much.",
        "Good night.",
        "Sorry.",
        "How much is it?",
        "Have a nice day!",
        "Where is the nearest station?",
        "How are you?",
        "Can I pay by card?",
        "I like black coffee.",
        "My name is Peter.",
        "Could you open the window, please?",
        "I will see you tomorrow.",
        "What time is it?",
        "Do you speak Polish?",
        "The train leaves at 10.",
        "I need a ticket to Warsaw.",
        "Is this the right bus?",
        "How long does it take?",
        "I would like to order lunch.",
        "See you soon!",
        "Where can I buy water?",
        "This is my new phone.",
        "I live in London.",
    ],
}


def run(runner, card):
    results = []
    total = 0
    for direction, samples in SAMPLES.items():
        process = subprocess.run([runner.resolve(), direction, *samples], cwd=card,
                                 check=True, stdout=subprocess.PIPE, encoding="utf-8")
        lines = process.stdout.splitlines()
        if len(lines) != len(samples):
            raise ValueError(f"{direction} returned {len(lines)} results for {len(samples)} inputs")
        for line in lines:
            match = re.fullmatch(r"(.+), (\d+) bytes, status (\d+)\)", line)
            if not match:
                raise ValueError(f"Unexpected runner output {line!r}")
            # Keep source, translation, piece counts and final status for comparison.
            results.append((match[1], match[3]))
            total += int(match[2])
    print(f"{card} — {len(results)} sentences, {total:,} bytes read")
    return results, total


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runner", type=Path)
    parser.add_argument("card", type=Path)
    parser.add_argument("--compare", nargs=2, type=Path, metavar=("OLD_RUNNER", "OLD_CARD"))
    args = parser.parse_args()
    current, size = run(args.runner, args.card)
    if args.compare:
        previous, baseline = run(*args.compare)
        if current != previous:
            for before, after in zip(previous, current):
                if before != after:
                    print(f"Before {before}\nAfter  {after}")
            raise SystemExit("Translations or piece counts changed")
        print(f"All results match. Change in read volume {100 * (size - baseline) / baseline:+.2f}%")


if __name__ == "__main__":
    main()
