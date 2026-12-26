#!/usr/bin/env python3
"""Build a SumiOS SWK1 index from a folder of plain text or WikiExtractor JSON Lines."""
import argparse
import json
import os
from pathlib import Path
import shutil
import struct
import tempfile

ENTRY = struct.Struct("<96sII")
CHUNK = 24576
FOLD = str.maketrans("ABCDEFGHIJKLMNOPQRSTUVWXYZĄĆĘŁŃÓŚŹŻЁё" +
                     "".join(map(chr, range(0x410, 0x430))),
                     "abcdefghijklmnopqrstuvwxyząćęłńóśźżее" +
                     "".join(map(chr, range(0x430, 0x450))))


def articles(source):
    if source.is_dir():
        for path in sorted(source.glob("*.txt")):
            yield path.stem, path.read_text(encoding="utf-8-sig")
    else:
        with source.open(encoding="utf-8-sig") as file:
            for line in file:
                if line.strip():
                    entry = json.loads(line)
                    text = entry["text"]
                    if entry.get("url"):
                        text += "\n\n" + entry["url"]
                    yield entry["title"], text


def chunks(text):
    data = text.encode("utf-8")
    start = 0
    while start < len(data):
        end = min(start + CHUNK, len(data))
        if end < len(data):
            while data[end] & 0xC0 == 0x80:
                end -= 1
            space = max(data.rfind(b"\n", end - 1024, end), data.rfind(b" ", end - 1024, end))
            if space >= 0:
                end = space + 1
        yield data[start:end]
        start = end


def build(source, dest):
    if source.resolve() == dest.resolve() or dest.suffix.lower() != ".swk":
        raise ValueError("Choose a separate .swk output file")
    index = []
    with tempfile.TemporaryDirectory(dir=dest.parent) as temp, tempfile.TemporaryFile(dir=temp) as body:
        path = Path(temp) / "index.swk"
        for title, text in articles(source):
            title = " ".join(title.split())
            text = text.replace("\r\n", "\n").replace("\r", "\n").strip()
            if not title or not text:
                continue
            if any(ord(c) < 32 and c not in "\t\n" for c in title + text):
                raise ValueError(f"Control character in {title}")
            for part, data in enumerate(chunks(text), 1):
                suffix = "" if part == 1 else f" ({part:04d})"
                name = title.encode()[:95-len(suffix)].decode("utf-8", "ignore") + suffix
                index.append((name.translate(FOLD), name.encode(), body.tell(), len(data)))
                body.write(data)
        offset = 8 + len(index) * ENTRY.size
        if not index or offset + body.tell() >= 2**32:
            raise ValueError("Empty index or too large for FAT32")
        with path.open("wb") as file:
            file.write(struct.pack("<4sI", b"SWK1", len(index)))
            for _, name, pos, size in sorted(index):
                file.write(ENTRY.pack(name, offset + pos, size))
            body.seek(0)
            shutil.copyfileobj(body, file)
        os.replace(path, dest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Directory of title.txt files or a JSONL file")
    parser.add_argument("dest", type=Path)
    args = parser.parse_args()
    try:
        build(args.source, args.dest)
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
