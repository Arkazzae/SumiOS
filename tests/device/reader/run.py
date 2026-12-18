"""Measures the reader on the device with books this test makes: converting them, turning pages,
opening a book again, broken books and memory.

Needs a device with SumiOS in slot A, a microSD card and the ESP-IDF environment:
    python tests/device/reader/run.py /dev/ttyACM0
It overwrites slot B and leaves slot A running. The reader's package goes to the last 256 KB of slot
B, which the test's own image does not reach, so the apps installed on the device stay as they are.
On the card it writes only in /sumios-test, which must not exist before or must be one an earlier
run left, and removes it again. The app's saved values stay in memory. Nothing plays a sound. A
restart that the test did not ask for ends it at once.

The books, made here from a fixed seed, so that every run has the same ones:
    novel.epub     about 320 KB of text in 12 chapters, a JPEG cover and nav.xhtml
    chapters.epub  400 short chapters, contents in toc.ncx
    plain.txt      about 200 KB of text
    cut.epub       the first half of novel.epub, which the device writes
    xml.epub       an OPF that ends before its spine
What to expect. The reader's code on a computer, through tools/stage, turns novel.epub into 329,687
bytes of text, 2,041 pages and 12 chapters in 225 pictures; chapters.epub into 238,165 bytes, 1,761
pages and 400 chapters in 249 pictures; plain.txt into 215,437 bytes and 1,331 pages in 141
pictures. It refuses cut.epub and xml.epub as broken. Each picture does one step of at most 4 KB
of text, and the panel takes 59.5 pictures a second, so on the device a conversion lasts at least
3.8, 4.2 and 2.4 s, more where a step takes longer than a refresh. Enter is ignored until the book
is converted, so the first page comes after the whole book. A page turn reads about 2 KB from the
card and lays out six lines: a few milliseconds in the app, and up to one refresh more until the
panel has it. Times are reported, never failed on.
"""

import importlib.util
import io
import random
import re
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import OTADATA, ROOT, SLOT_B, build, claim, flash, log_until, partition, start_next

spec = importlib.util.spec_from_file_location("packer", ROOT / "tools" / "apps" / "build.py")
packer = importlib.util.module_from_spec(spec)
spec.loader.exec_module(packer)

BUILD = ROOT / "build" / "device-reader"
SLOT_SIZE = partition("system_b")[1]
TAIL = packer.PAGES_MAX * packer.PAGE  # The most a package can take, at the end of slot B.
DONE = r"reader: done, \d+ failed"
# The log starts with the restart that log_until asks for. Any later one ends the test.
RESTART = r"(?s:rst:.*?\nrst:)"
BACK = r"from system_a,"
TIMEOUT = 15 * 60

# --- Books ---

DATE = (2026, 1, 1, 0, 0, 0)
WORDS = """the a harbour boat morning water stone wall rope net gull tide light window letter city
road field river bridge winter summer evening quiet slowly under over along between never always
again almost little old new long short green grey white dark warm cold she he they walked said
looked waited carried opened closed counted heard found kept and but with from into""".split()
# Words with letters beyond ASCII, so that the text is UTF-8 that matters.
ACCENTED = "łódka mgła świt jezioro żagiel pomost księżyc źródło café naïve".split()
CONTAINER = ('<?xml version="1.0"?><container version="1.0" '
             'xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile '
             'full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/>'
             '</rootfiles></container>')


def paragraphs(rng, count, low, high):
    for _ in range(count):
        words = [rng.choice(ACCENTED if rng.random() < 0.03 else WORDS)
                 for _ in range(rng.randint(low, high))]
        text = " ".join(words)
        yield text[0].upper() + text[1:] + "."


def chapter(heading, texts):
    body = "".join(f"<p>{t}</p>\n" for t in texts)
    return ('<?xml version="1.0" encoding="utf-8"?>\n<html xmlns="http://www.w3.org/1999/xhtml">'
            f"<head><title>{heading}</title></head>\n<body><h2>{heading}</h2>\n{body}</body></html>")


def cover():
    """The 160 x 224 baseline JPEG that the reader's own tests use."""
    text = (ROOT / "apps" / "reader" / "test_pictures.h").read_text()
    size, body = re.search(r"jpeg_small420\[(\d+)\] = \{(.*?)\};", text, re.S).groups()
    data = bytes(int(b, 16) for b in re.findall(r"0x([0-9a-f]{2})", body))
    assert len(data) == int(size)
    return data


def epub(title, chapters, toc, picture=None, cut_opf=False):
    """An EPUB from (heading, text) pairs, with the contents in nav.xhtml or toc.ncx."""
    files = [("META-INF/container.xml", CONTAINER)]
    manifest = [f'<item id="c{i}" href="text/part{i}.xhtml" media-type="application/xhtml+xml"/>'
                for i in range(len(chapters))]
    if picture:
        manifest.append('<item id="pic" href="images/front.jpg" media-type="image/jpeg" '
                        'properties="cover-image"/>')
    links = [(f"text/part{i}.xhtml", heading) for i, (heading, _) in enumerate(chapters)]
    if toc == "nav":
        manifest.append('<item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" '
                        'properties="nav"/>')
        items = "".join(f'<li><a href="{href}">{h}</a></li>' for href, h in links)
        files.append(("OEBPS/nav.xhtml",
                      '<html xmlns="http://www.w3.org/1999/xhtml" '
                      'xmlns:epub="http://www.idpf.org/2007/ops"><body>'
                      f'<nav epub:type="toc"><ol>{items}</ol></nav></body></html>'))
    else:
        manifest.append('<item id="ncx" href="toc.ncx" media-type="application/x-dtbncx+xml"/>')
        points = "".join(f'<navPoint id="p{i}"><navLabel><text>{h}</text></navLabel>'
                         f'<content src="{href}"/></navPoint>' for i, (href, h) in enumerate(links))
        files.append(("OEBPS/toc.ncx", '<ncx xmlns="http://www.daisy.org/z3986/2005/ncx/">'
                      f"<docTitle><text>{title}</text></docTitle><navMap>{points}</navMap></ncx>"))
    spine = "".join(f'<itemref idref="c{i}"/>' for i in range(len(chapters)))
    opf = ('<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" version="3.0">'
           '<metadata xmlns:dc="http://purl.org/dc/elements/1.1/">'
           f"<dc:title>{title}</dc:title><dc:creator>Test Author</dc:creator></metadata>"
           f'<manifest>{"".join(manifest)}</manifest><spine toc="ncx">{spine}</spine></package>')
    if cut_opf:
        opf = opf[:opf.index("</manifest>") - 20]
    files.append(("OEBPS/content.opf", opf))
    files += [(f"OEBPS/text/part{i}.xhtml", chapter(h, t)) for i, (h, t) in enumerate(chapters)]
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as z:
        z.writestr(zipfile.ZipInfo("mimetype", DATE), "application/epub+zip")
        if picture:
            z.writestr(zipfile.ZipInfo("OEBPS/images/front.jpg", DATE), picture)
        for name, text in files:
            info = zipfile.ZipInfo(name, DATE)
            info.compress_type = zipfile.ZIP_DEFLATED
            z.writestr(info, text)
    return out.getvalue()


def books(folder):
    rng = random.Random(2026)
    novel = [(f"Chapter {i + 1}", list(paragraphs(rng, 58, 40, 120))) for i in range(12)]
    many = [(f"Part {i + 1}", list(paragraphs(rng, 2, 30, 70))) for i in range(400)]
    short = [("One", list(paragraphs(rng, 3, 10, 20)))]
    plain = "\n\n".join(paragraphs(rng, 470, 40, 120)) + "\n"
    folder.mkdir(parents=True, exist_ok=True)
    (folder / "novel.epub").write_bytes(epub("A Harbour Novel", novel, "nav", cover()))
    (folder / "chapters.epub").write_bytes(epub("Many Chapters", many, "ncx"))
    (folder / "plain.txt").write_text(plain, encoding="utf-8")
    (folder / "xml.epub").write_bytes(epub("Broken", short, "nav", cut_opf=True))
    return {p.name: p.stat().st_size for p in sorted(folder.iterdir())}


def main():
    if len(sys.argv) != 2:
        sys.exit(f"usage: {sys.argv[0]} PORT")
    port = sys.argv[1]
    sizes = books(BUILD / "books")
    print("books: " + ", ".join(f"{name} {size // 1024} KB" for name, size in sizes.items()))
    package = BUILD / "package"
    packer.build(ROOT / "apps" / "reader", package)
    app = (package / "reader.app").read_bytes()
    build(HERE, BUILD, f"-DBOOKS={BUILD / 'books'}")
    image = (BUILD / "reader.bin").stat().st_size
    if image > SLOT_SIZE - TAIL:
        sys.exit(f"the test image has {image} bytes and reaches the package at the end of slot B")
    device = claim(port)  # Until the end of the program.
    flash(port, BUILD, {SLOT_B: BUILD / "reader.bin", SLOT_B + SLOT_SIZE - TAIL: app,
                        OTADATA: start_next("b")})
    finished, text = log_until(port, f"{DONE}|{RESTART}", timeout=TIMEOUT)
    (BUILD / "log.txt").write_text(text)
    flash(port, BUILD, {OTADATA: start_next("a")})
    back, _ = log_until(port, BACK, timeout=30)

    results = [line.strip() for line in text.splitlines() if re.match(r"(ok  |FAIL|info) ", line)]
    print("\n".join(results))
    failed = sum(line.startswith("FAIL") for line in results)
    if not re.search(DONE, text):
        why = [line.strip() for line in text.splitlines()
               if re.match(r"(abort\(\)|Guru|Backtrace|rst:|E \()", line.strip())]
        print("FAIL " + ("the device restarted by itself:" if finished else
                         f"the device did not finish in {TIMEOUT} s"))
        print("\n".join(why[-6:]))
        failed += 1
    if not back:
        print("FAIL slot A did not start again")
        failed += 1
    print(f"{failed} failed, whole log in {BUILD / 'log.txt'}")
    device.close()
    sys.exit(min(failed, 1))


if __name__ == "__main__":
    main()
