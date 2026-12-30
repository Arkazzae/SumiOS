"""What the operations of Sushi have to give, as Python and the zlib and OpenSSL behind it see it.

    python tests/sushi_vectors.py <file>

A record is: operation, shift, length of the key, length of the input, the result as op_run returns
it, then the key, the input and the output. The random inputs are the same in every run. The tests
of tests/test_sushi_ops.c read the file.
"""
import base64
import calendar
import datetime
import decimal
import hashlib
import hmac
import html
import ipaddress
import json
import math
import random
import re
import stat
import struct
import sys
import urllib.parse
import zlib
from pathlib import Path

DATA_MAX = 8192
REFUSED, TOO_LONG = -1, -2
HEADER = Path(__file__).resolve().parents[1] / "apps" / "sushi" / "ops.h"
OPS = {name: i for i, name in enumerate(
    re.findall(r"\w+", re.search(r"typedef enum \{([^}]*)\} op_t;", HEADER.read_text()).group(1)))}
R = random.Random(20261229)
records = []


def vector(op, data, want, shift=0, key=b""):
    """`want` is the output, or None when the input is refused."""
    if isinstance(data, str):
        data = data.encode()
    if isinstance(want, str):
        want = want.encode()
    result = REFUSED if want is None else TOO_LONG if len(want) > DATA_MAX else len(want)
    out = want if result >= 0 else b""
    records.append(struct.pack("<BBBxIi", OPS[op], shift, len(key), len(data), result)
                   + key + data + out)


def noise(n):
    return bytes(R.getrandbits(8) for _ in range(n))


def key_bytes():
    return bytes(R.randrange(1, 256) for _ in range(R.randrange(1, 33)))


SIZES = [*range(0, 300), 447, 448, 511, 512, 513, 1023, 1024, 4095, 8190, 8191, 8192]


def hashes():
    for n in SIZES:
        data, key = noise(n), key_bytes()
        vector("CRC32", data, "%08x" % zlib.crc32(data))
        for op in ("MD5", "SHA1", "SHA256", "SHA512"):
            vector(op, data, hashlib.new(op.lower(), data).hexdigest())
        vector("HMAC_SHA256", data, hmac.new(key, data, "sha256").hexdigest(), key=key)


def codes():
    for n in [*range(1, 140), 1000, 5000, 6143, 6144, 6145, 8192]:
        data = noise(n)
        for op, coded in (("BASE64", base64.b64encode(data)), ("BASE32", base64.b32encode(data)),
                          ("HEX", data.hex().encode())):
            vector("TO_" + op, data, coded)
            if len(coded) <= DATA_MAX:
                vector("FROM_" + op, coded, data)
                vector("FROM_" + op, coded.rstrip(b"="), data)
        vector("FROM_BASE64", base64.urlsafe_b64encode(data)[:DATA_MAX // 4 * 4], data[:6144])
        vector("FROM_BASE64", base64.encodebytes(data[:4000]), data[:4000])
        vector("FROM_BASE32", base64.b32encode(data[:4000]).lower(), data[:4000])
        vector("FROM_HEX", data[:2000].hex(" ").upper(), data[:2000])
        vector("TO_BINARY", data, " ".join("%08d" % int(bin(b)[2:]) for b in data))
        vector("FROM_BINARY", " ".join("%08d" % int(bin(b)[2:]) for b in data[:900]), data[:900])
        vector("TO_URL", data, urllib.parse.quote_from_bytes(data, safe=""))
        vector("FROM_URL", urllib.parse.quote_from_bytes(data[:2700], safe=" ").replace(" ", "+"), data[:2700])
        text = "".join(R.choice("ab &<>\"'ąж€😀;#") for _ in range(n))[:1200]
        vector("TO_HTML", text, html.escape(text).replace("&#x27;", "&#39;"))
        vector("FROM_HTML", html.escape(text), text)
        vector("FROM_HTML", "".join("&#%d;" % ord(c) if R.random() < .5 else "&#x%X;" % ord(c)
                                    for c in text[:800]), text[:800])
        vector("FROM_ESCAPES", json.dumps(text)[1:-1], text)
    for _ in range(3000):  # Damaged Base64: right only when Python can decode and encode it back.
        coded = bytearray(base64.b64encode(noise(R.randrange(1, 9))))
        coded[R.randrange(len(coded))] = R.choice(b"AZaz09+/=!")
        coded = bytes(coded[:R.randrange(1, len(coded) + 1)])
        bare = coded.rstrip(b"=")
        pads = len(coded) - len(bare)
        want = None
        if bare and b"=" not in bare and b"!" not in bare and len(bare) % 4 != 1:
            data = base64.b64decode(bare + b"=" * (-len(bare) % 4))
            if pads <= -len(bare) % 4 and base64.b64encode(data).rstrip(b"=") == bare:
                want = data
        vector("FROM_BASE64", coded, want)


def texture(kind, n):
    if kind == 0:
        return noise(n)
    if kind == 1:
        return bytes(R.choice(b"etaoin shrdlu") for _ in range(n))
    if kind == 2:
        return b"\0" * n
    words = [noise(R.randrange(1, 12)) for _ in range(40)]
    return b"".join(R.choice(words) for _ in range(n))[:n]


def unpacked(data):
    """What zlib makes of one zlib stream or several gzip members, None when it is damaged."""
    out, window = b"", 31 if data[:1] == b"\x1f" else 15
    while True:
        engine = zlib.decompressobj(window)
        try:
            part = engine.decompress(data, DATA_MAX + 1 - len(out))
        except zlib.error:
            return None
        out += part
        if len(out) > DATA_MAX:
            return out
        if not engine.eof:
            return None
        data = engine.unused_data
        if not data or (window == 31 and not data.strip(b"\0")):
            return out
        if window == 15 or data[0] == 0:
            return None


def gzip_member(data, flags, level=6):
    head = bytes([0x1f, 0x8b, 8, flags]) + noise(6)
    if flags & 4:
        more = noise(R.randrange(0, 70))
        head += struct.pack("<H", len(more)) + more
    if flags & 8:
        head += b"notes.txt\0"
    if flags & 16:
        head += b"a comment\0"
    if flags & 2:
        head += struct.pack("<H", zlib.crc32(head) & 0xffff)
    engine = zlib.compressobj(level, zlib.DEFLATED, -15)
    return (head + engine.compress(data) + engine.flush()
            + struct.pack("<II", zlib.crc32(data), len(data)))


def squeezed():
    small = []
    for level in range(10):
        for strategy in range(5):
            for kind in range(4):
                for n in (0, 1, R.randrange(2, 400), R.randrange(400, 8192), 8192):
                    data = texture(kind, n)
                    window = R.randrange(9, 16) + R.choice((0, 16))
                    engine = zlib.compressobj(level, zlib.DEFLATED, window, R.randrange(1, 10), strategy)
                    half = R.randrange(n + 1)
                    coded = engine.compress(data[:half])
                    if R.random() < .3:
                        coded += engine.flush(R.choice((zlib.Z_SYNC_FLUSH, zlib.Z_FULL_FLUSH)))
                    coded += engine.compress(data[half:]) + engine.flush()
                    vector("GUNZIP", coded, data)
                    if len(coded) < 500:
                        small.append(coded)
    for flags in range(256):
        data = texture(1, R.randrange(200))
        coded = gzip_member(data, flags)
        vector("GUNZIP", coded, data if flags < 32 else None)
        if flags < 32:
            small.append(coded)
            more = texture(3, R.randrange(200))
            vector("GUNZIP", coded + gzip_member(more, 0), data + more)
            vector("GUNZIP", coded + b"\0" * 9, data)
            vector("GUNZIP", coded + b"\0\0x", None)
            vector("GUNZIP", coded + b"x", None)
    # A second member that copies from the first one, which would be right if they were one text.
    first = gzip_member(b"hello hello", 0)
    engine = zlib.compressobj(9, zlib.DEFLATED, -15, 8, zlib.Z_FIXED, b"hello hello")
    body = engine.compress(b"hello hello") + engine.flush()
    vector("GUNZIP", first + first, b"hello hello" * 2)
    vector("GUNZIP", first + first[:10] + body + first[-8:], None)
    vector("GUNZIP", zlib.compress(b"a" * 8193), b"a" * 8193)
    vector("GUNZIP", zlib.compress(b"a" * 1000000), b"a" * 1000000)
    for _ in range(12000):
        coded = bytearray(R.choice(small))
        for _ in range(R.choice((1, 1, 1, 2, 5))):
            coded[R.randrange(min(len(coded), R.choice((8, 40, 500))))] ^= 1 << R.randrange(8)
        vector("GUNZIP", bytes(coded), unpacked(bytes(coded)))


def value(deep):
    kind = R.randrange(8 if deep else 6)
    if kind < 2:
        return "".join(R.choice("ab \"\\/\n\t\x01ąж€😀{}[]:,") for _ in range(R.randrange(8)))
    if kind == 2:
        return R.choice((True, False, None))
    if kind == 3:
        return R.randrange(-10**R.randrange(1, 25), 10**12)
    if kind < 6:
        return R.choice((0.5, -1e-7, 1e300, 12.25, 0, -3.0))
    if kind == 6:
        return [value(deep - 1) for _ in range(R.randrange(4))]
    return {str(value(0)): value(deep - 1) for _ in range(R.randrange(4))}


def constant(name):
    raise ValueError(name)


def json_text(data):
    try:
        return json.loads(data.decode(), parse_constant=constant), True
    except ValueError:
        return None, False


def jsons():
    for i in range(1500):
        v = value(4)
        texts = {plain: json.dumps(v, ensure_ascii=plain, indent=R.choice((None, 1, 3, "\t"))) for plain in (0, 1)}
        for plain, text in texts.items():
            vector("JSON", text, json.dumps(v, ensure_ascii=plain, indent=2))
            vector("JSON_SMALL", " " + text + "\r\n", json.dumps(v, ensure_ascii=plain, separators=(",", ":")))
        broken = bytearray(texts[0].encode())
        for _ in range(4):
            at = R.randrange(len(broken))
            what = R.randrange(3)
            if what == 0:
                broken[at] = R.choice(b"{}[]\",:0123.eE+-tfn\\u \n\x80\xc4")
            elif what == 1 and len(broken) > 1:
                del broken[at]
            else:
                broken.insert(at, R.choice(b"{}[]\",:01.e-\\ "))
            small, fine = json_text(bytes(broken))
            if not fine:
                vector("JSON", bytes(broken), None)
            elif not re.search(r"\\|[eE.]|-0", broken.decode()) and "{" not in broken.decode():
                # Python writes other numbers and escapes in its own way, and keeps one of equal names.
                vector("JSON", bytes(broken), json.dumps(small, ensure_ascii=False, indent=2))
        part = [base64.urlsafe_b64encode(json.dumps({"a": v}, indent=R.choice((None, 1))).encode()).rstrip(b"=")
                for _ in range(2)]
        small = json.dumps({"a": v}, separators=(",", ":"))
        vector("JWT", b".".join(part) + b"." + base64.urlsafe_b64encode(noise(32)).rstrip(b"="),
               '{"header":%s,"payload":%s}' % (small, small))


def letters():
    """The characters that UPPER and LOWER know, and the ones between that they leave alone."""
    known = [*range(0x20, 0x7f), *range(0xa1, 0x180), *range(0x400, 0x530)]
    for c in map(chr, known):
        for op, other in (("UPPER", c.upper()), ("LOWER", c.lower())):
            # ß and ŉ become two letters, µ is Greek, and İ, ı and ſ belong to a letter of ASCII.
            vector(op, c * 3, (c if c in "ßŉµİıſ" else other) * 3)
    for n in range(1, 200, 7):
        text = "".join(chr(R.choice((R.randrange(32, 127), R.randrange(0x400, 0x500), 0x20ac, 0x1f600)))
                       for _ in range(n))
        vector("REVERSE", text, text[::-1])
        key = "Zażółć 7 Lis!"
        by = [ord(c) - 97 for c in key.lower() if "a" <= c <= "z"]
        for op, sign in (("TO_VIGENERE", 1), ("FROM_VIGENERE", -1)):
            out, at = "", 0
            for c in text:
                if c.isascii() and c.isalpha():
                    first = ord("a") if c.islower() else ord("A")
                    c = chr(first + (ord(c) - first + sign * by[at % len(by)]) % 26)
                    at += 1
                out += c
            vector(op, text, out, key=key.encode())
        for shift in range(1, 26):
            vector("CAESAR", text, "".join(
                chr((ord(c) - 65 + shift) % 26 + 65) if "A" <= c <= "Z" else
                chr((ord(c) - 97 + shift) % 26 + 97) if "a" <= c <= "z" else c for c in text), shift=shift)


def lines():
    for i in range(400):
        count, width = R.choice(((3, 3), (40, 2), (600, 1), (1300, 3), (2000, 2), (4000, 1), (100, 40)))
        rows = [bytes(R.choice(b"ab\xc5 \r" if i % 3 else b"0123456789abcdefghijklmnopqrstuvwxyz")
                      for _ in range(R.randrange(width + 1))).rstrip(b"\r") for _ in range(count)]
        if i % 5 == 0:
            rows.sort(reverse=True)
        end = R.choice((b"\n", b"\r\n"))
        data, last = end.join(rows), R.choice((b"", b"\n"))
        if len(data) >= DATA_MAX or not data or (not rows[-1] and not last):
            continue
        vector("SORT", data + (last and end), b"\n".join(sorted(rows)) + last)
        vector("UNIQUE", data + (last and end), b"\n".join(dict.fromkeys(rows)) + last)
    for i in range(300):
        text = "".join(R.choice("aab  \n\tąж😀") for _ in range(R.randrange(1, 2000)))
        data = text.encode()
        bits = -sum(k / len(data) * math.log2(k / len(data)) for k in map(data.count, set(data)))
        if abs(bits * 100 % 1 - .5) < .001:
            continue  # Too near the middle for a comparison of the last digit.
        vector("COUNT", data, "characters %d\nwords %d\nlines %d\nbytes %d\nentropy %.2f" % (
            len(text), len(text.split()), text.count("\n") + (text[-1] != "\n"), len(data), abs(bits)))


def plain(x):
    text = format(x, "f")
    text = text.rstrip("0").rstrip(".") if "." in text else text
    return "0" if text in ("-0", "") else text


def numbers():
    first = datetime.datetime(1, 1, 1)
    for i in range(6000):
        when = first + datetime.timedelta(seconds=R.randrange(3652059 * 86400) if i % 2 else
                                          R.randrange(1900 * 31556952, 2100 * 31556952))
        if i % 3 == 0:  # The ends of months are where a calendar goes wrong.
            when = when.replace(day=calendar.monthrange(when.year, when.month)[1], hour=23, minute=59, second=59)
        since = calendar.timegm(when.timetuple()) if when.year >= 1000 else \
            (when - datetime.datetime(1970, 1, 1)) // datetime.timedelta(seconds=1)
        shown = when.isoformat(" ")
        if abs(since) < 10**11:
            vector("DATE", str(since), shown + " UTC")
        if abs(since * 1000) >= 10**11:
            vector("DATE", str(since * 1000 + R.randrange(1000)), shown + " UTC")
        minutes = R.randrange(-14 * 60, 14 * 60 + 1)
        zone = "%s%02d%s%02d" % ("-" if minutes < 0 else "+", abs(minutes) // 60, R.choice((":", "")),
                                 abs(minutes) % 60)
        vector("SECONDS", shown + R.choice(("", "Z", " UTC", ".250Z")), str(since))
        vector("SECONDS", when.isoformat() + zone, str(since - minutes * 60))
        vector("SECONDS", shown[:10], str(since - since % 86400))
        year, month, day = R.randrange(1890, 2110), R.randrange(14), R.randrange(33)
        try:
            datetime.date(year, month, day)
        except ValueError:
            vector("SECONDS", "%04d-%02d-%02d" % (year, month, day), None)
    for i in range(1500):
        v = R.getrandbits(R.randrange(1, 67))
        fits = v < 1 << 64
        for text in (str(v), hex(v), oct(v), bin(v)):
            vector("BASES", text, "dec %d\nhex %x\noct %o\nbin %s" % (v, v, v, bin(v)[2:]) if fits else None)
        address = ipaddress.ip_interface("%d.%d.%d.%d/%d" % (*noise(4), i % 33))
        net = address.network
        ends = net.prefixlen < 31
        low, high = net.network_address, net.broadcast_address
        vector("SUBNET", str(address), "network %s\nbroadcast %s\nfirst %s\nlast %s\nmask %s\nhosts %d" % (
            low, high if ends else "-", low + ends, high - ends, net.netmask,
            net.num_addresses - 2 * ends))
        digits = [R.randrange(10) for _ in range(R.randrange(2, 33))]
        total = sum(d if k % 2 == 0 else sum(divmod(2 * d, 10)) for k, d in enumerate(reversed(digits)))
        vector("LUHN", "-".join(map(str, digits)), "valid" if total % 10 == 0 else
               "invalid, last digit should be %d" % ((digits[-1] - total) % 10))
    for mode in range(0o10000):
        shown = stat.filemode(mode)[1:]
        vector("CHMOD", "%03o" % mode, shown)
        vector("CHMOD", "d" + shown, "%03o" % mode)
    decimal.getcontext().prec = 80
    for i in range(1500):
        places = R.choice((0, 2, 2, 6, 18))
        size = 10**R.choice((1, 3, 9, 18, 36))
        values = [decimal.Decimal(R.randrange(-size, size) if i % 2 else R.randrange(size)).scaleb(-R.randrange(places + 1))
                  for _ in range(R.choice((1, 2, 3, 7, 60, 256)))]
        text = R.choice((" ", "\n", "; ", " zł, ")).join(format(v, "f") for v in values)
        if len(text) > DATA_MAX:
            continue
        shown = max(6, min(9, max(-v.as_tuple().exponent for v in values)))
        mean = sum(values) / len(values)
        mean = mean.quantize(decimal.Decimal(1).scaleb(-shown), decimal.ROUND_HALF_UP)
        vector("SUM", text, "count %d\nsum %s\nmean %s\nmin %s\nmax %s" % (
            len(values), plain(sum(values)), plain(mean), plain(min(values)), plain(max(values))))


for part in (hashes, codes, squeezed, jsons, letters, lines, numbers):
    part()
with open(sys.argv[1], "wb") as f:
    f.write(b"".join(records))
print(len(records), "vectors")
