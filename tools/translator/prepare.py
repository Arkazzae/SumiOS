#!/usr/bin/env python3
"""Lay out two pinned Firefox Translations models for sequential reads on the Cardputer."""

import argparse
import gzip
import hashlib
import io
import struct
import urllib.request
from array import array
from functools import lru_cache
from pathlib import Path

BASE = "https://storage.googleapis.com/moz-fx-translations-data--303e-prod-translations-data/models"
# Pinned releases in Mozilla's db/models.json. Digests cover the uncompressed files.
PAIRS = {
    "pl-en": ("retrain_hr_HLLa6ZwsSomB0kyBr7Iz6w",
              "06dbab3baa3bbceab746bc6a3bba807878f38536382c03acddf59d3edf3b5d94",
              "b295dfefa7022a62e105276e8c39fdfd67bffe588f4fd78583edd4e04ee0cb3b"),
    "en-pl": ("retrain_hr_fix_names_YmTlfuUsSKCbUp75UXaUuw",
              "b0b59716bcc8f46b8dc6ab5c32a2732acaad42a5a6d9ae9b472526a1bb0d71d4",
              "d7d7b364673f633763c9f8f2e8ee9c7a184e92f4086e8b84abe870a2a8dbe5d5"),
}
VOCAB = "2000f182efa8ce5f69bc3f9e574666b5bc2c0af684eedd32f69d15aa9021ea85"
WORDS, WIDTH = 32000, 384


def get(cache, url, digest):
    path = cache / url.rsplit("/", 1)[1]
    if path.exists():
        compressed = path.read_bytes()
    else:
        print("Downloading", url)
        with urllib.request.urlopen(url, timeout=60) as response:
            compressed = response.read(32 << 20)
    with gzip.GzipFile(fileobj=io.BytesIO(compressed)) as stream:
        data = stream.read(32 << 20)
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"Unexpected data for {path.name}")
    if not path.exists():
        path.write_bytes(compressed)
    return data


def tensors(data):
    """Marian v1 binary. The weight multiplier follows the signed bytes before padding."""
    version, count = struct.unpack_from("<QQ", data)
    if version != 1:
        raise ValueError("Expected Marian binary version 1")
    pos = 16 + 32 * count
    headers = list(struct.iter_unpack("<4Q", data[16:pos]))
    end = pos + sum(h[0] for h in headers)
    names = data[pos:end].decode().split("\0")
    pos = end
    shapes = []
    for _, _, rank, _ in headers:
        shapes.append(struct.unpack_from(f"<{rank}I", data, pos))
        pos += 4 * rank
    pos += 8 + struct.unpack_from("<Q", data, pos)[0]
    for name, shape, (_, kind, _, size) in zip(names, shapes, headers):
        if len(shape) == 2 and not name.endswith("_QuantMultA"):
            n = shape[0] * shape[1]
            if kind == 0x4101:
                yield name, (data[pos:pos+n], 1.0 / struct.unpack_from("<f", data, pos+n)[0])
            elif kind == 0x404:
                yield name, data[pos:pos+4*n]
        pos += size


def varint(data, pos):
    value = shift = 0
    while True:
        byte = data[pos]
        pos += 1
        value |= (byte & 127) << shift
        if byte < 128:
            return value, pos
        shift += 7


def vocabulary(data):
    # The pinned SentencePiece protobuf begins with repeated pieces. Only their UTF-8
    # bytes and unigram scores are needed. 0 is EOS, 1..262 are control and byte pieces.
    pos = 0
    for i in range(WORDS):
        size, start = varint(data, pos + 1)
        n, word = varint(data, start + 1)
        if data[pos] != 10 or data[start] != 10 or data[word+n] != 21:
            raise ValueError("Unexpected SentencePiece record")
        text = data[word:word+n].decode().replace("▁", " ").encode() if i >= 263 else b""
        score, = struct.unpack_from("<f", data, word+n+1)
        if len(text) > 23:
            raise ValueError("Piece exceeds one record")
        yield text, score
        pos = start + size


def indexed_vocabulary(pieces):
    """Sort by UTF-8 bytes and keep the first key of each 512-byte page in RAM."""
    records = sorted((text, i, score) for i, (text, score) in enumerate(pieces))
    index = b"".join(struct.pack("<24s", text) for text, _, _ in records[::16])
    pages = b"".join(struct.pack("<HHf24s", len(text), i, score, text)
                     for text, i, score in records)
    return b"SPM2".ljust(512, b"\0") + index + bytes(-len(index) % 512) + pages


def lexicon(model, shortlist, pieces, magic):
    offsets = struct.unpack_from(f"<{WORDS + 1}Q", shortlist, 48)
    first = 48 + 8 * (WORDS + 1)
    weights, _ = model["Wemb"]
    bias = model["decoder_ff_logit_out_b"]
    out = io.BytesIO()
    out.write(magic.ljust(512, b"\0"))
    for i, (word, _) in enumerate(pieces):
        n = offsets[i+1] - offsets[i]
        ids = struct.unpack_from(f"<{n}I", shortlist, first + 4 * offsets[i])
        if n > 50 or any(j >= WORDS for j in ids):
            raise ValueError("Unexpected lexical shortlist")
        # One aligned sector per ID. The output projection shares the input embeddings.
        out.write(weights[i*WIDTH:(i+1)*WIDTH])
        out.write(bias[i*4:i*4+4])
        out.write(struct.pack("<24s50H", word, *ids, *([0] * (50 - n))))
    return out.getvalue()


@lru_cache(maxsize=256)
def quantizer(span):
    return bytes(round(i * 15 / span) for i in range(span + 1)) if span else b"\x00"


def pack4(weights):
    """Local affine quantization. Each group has a signed minimum, span and 16 bytes."""
    data = array("b", weights)
    out = bytearray()
    for i in range(0, len(data), 32):
        group = data[i:i+32]
        low = min(group)
        span = max(group) - low
        values = quantizer(span)
        out.extend((low & 255, span))
        for j in range(0, 32, 2):
            out.append(values[group[j]-low] | (values[group[j+1]-low] << 4))
    return out


def sparse_columns(weights, q4):
    """Preserve the dense model's rounding before transposing the decoder FF2."""
    width = 4 * WIDTH
    if len(weights) != WIDTH * width:
        raise ValueError("Unexpected decoder FF2 shape")
    if q4:
        restored = bytearray()
        for low, span, pairs in struct.iter_unpack("<BB16s", pack4(weights)):
            for pair in pairs:
                restored.append((low + ((pair & 15) * span + 7) // 15) & 255)
                restored.append((low + ((pair >> 4) * span + 7) // 15) & 255)
        weights = restored
    return b"".join(weights[i::width].ljust(512, b"\0") for i in range(width))


def network(model, magic, q4):
    out = io.BytesIO()
    out.write(bytes(512))
    scales = []

    def project(prefix, tag, sparse=False):
        weights, scale = model[prefix + "W" + tag]
        scales.append(scale)
        out.write(model.get(prefix + "b" + tag, bytes(4 * WIDTH)))
        if sparse:
            if out.tell() % 512:
                raise ValueError("Unaligned decoder columns")
            out.write(sparse_columns(weights, q4))
        else:
            out.write(pack4(weights) if q4 else weights)

    def norm(prefix):
        out.write(model[prefix + "_ln_scale"])
        out.write(model[prefix + "_ln_bias"])

    def attention_and_ffn(layer, name):
        for tag in "qo":
            project(layer + name, tag)
        norm(layer + name + "Wo")
        project(layer + "ffn_", "1")
        project(layer + "ffn_", "2", sparse=name == "context_")
        norm(layer + "ffn_ffn")

    for i in range(1, 7):
        layer = f"encoder_l{i}_"
        for tag in "kv":
            project(layer + "self_", tag)
        attention_and_ffn(layer, "self_")
    for i in range(1, 5):
        for tag in "kv":
            project(f"decoder_l{i}_context_", tag)
    # Only the following suffix is read again for the next output piece.
    decoder = out.tell()
    for i in range(1, 5):
        layer = f"decoder_l{i}_"
        for tag in ("", "f"):
            project(layer + "rnn_", tag)
        norm(layer + "rnn_ffn")
        attention_and_ffn(layer, "context_")
    out.seek(0)
    out.write(struct.pack("<8sIf68f", magic, decoder, model["Wemb"][1], *scales))
    print(f"  encoder + context {decoder-512:,} B, decoder on disk {len(out.getbuffer())-decoder:,} B")
    return out.getvalue()


def prepare(cache, out, pairs, q4):
    cache.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    pieces = None
    for pair in pairs:
        version, weights, shortlist = PAIRS[pair]
        name = pair.replace("-", "")
        root = f"{BASE}/{pair}/{version}/exported"
        if pieces is None:
            pieces = list(vocabulary(get(cache, f"{root}/vocab.{name}.spm.gz", VOCAB)))
            (out / "vocab.bin").write_bytes(indexed_vocabulary(pieces))
        print(pair)
        model = dict(tensors(get(cache, f"{root}/model.{name}.intgemm.alphas.bin.gz", weights)))
        lex = get(cache, f"{root}/lex.50.50.{name}.s2t.bin.gz", shortlist)
        (out / f"{name}.lex").write_bytes(lexicon(model, lex, pieces, ("LEX1" + name).encode()))
        magic = ("NET5" if q4 else "NET2") + name
        (out / f"{name}.net").write_bytes(network(model, magic.encode(), q4))
    print("Model files in", out)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=Path("build/translator/card/translator"))
    parser.add_argument("--cache", type=Path, default=Path("build/translator/cache"))
    parser.add_argument("--pair", choices=PAIRS, help="Prepare just this direction")
    parser.add_argument("--q4", action="store_true", help="Requantize network matrices to 4 bits")
    args = parser.parse_args()
    prepare(args.cache, args.out, [args.pair] if args.pair else PAIRS, args.q4)
