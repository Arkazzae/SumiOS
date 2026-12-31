"""Offline maintainer tool. Never fetch, run, sign or publish firmware."""
from datetime import date
from hashlib import sha256
import json
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
HEX = r"[a-f0-9]{64}"
SAFE = r"[A-Za-z0-9][A-Za-z0-9._-]{0,62}"
TESTS = {"install", "boot_twice", "display", "keyboard", "main_feature", "sd",
         "reset_to_sumios", "data_intact", "remove", "update_slot_restored"}
LIMIT = 8 * 1024 * 1024
BOARD = "cardputer-adv"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def unique(pairs):
    require(len(pairs) == len(dict(pairs)), "powtórzone pole JSON")
    return dict(pairs)


def read(path):
    return json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique)


def matches(regex, value):
    return isinstance(value, str) and re.fullmatch(regex, value) is not None


def line(value, limit):
    return isinstance(value, str) and 0 < len(value.encode()) <= limit and value.strip() == value and value.isprintable()


def validate(manifest):
    require(type(manifest["schema"]) is int and manifest["schema"] == 1, "format")
    require(manifest["board"] == BOARD, "model")
    require(matches(SAFE, manifest["sumios"]) and matches(r"[a-f0-9]{40}", manifest["commit"]), "SumiOS")
    require(type(manifest["sequence"]) is int and 0 < manifest["sequence"] < 2**32, "numer listy")
    blocked = manifest["withdrawn"]
    require(isinstance(blocked, list) and len(blocked)<=256 and all(matches(HEX, h) for h in blocked) and
            len(set(blocked)) == len(blocked), "wycofane pliki")
    rows = manifest["candidates"]
    require(isinstance(rows, list) and len(rows) <= 64, "za dużo wpisów")
    used = set()
    for c in rows:
        require(matches(r"[a-z][a-z0-9-]{0,19}", c["id"]), "identyfikator")
        require(matches(SAFE, c["version"]) and len(c["version"]) <= 20, "wersja")
        require(matches(SAFE + "/" + SAFE, c["repo"]), "repozytorium źródłowe")
        require(matches(SAFE, c["asset"]) and c["asset"].endswith(".bin"), "nazwa pliku")
        require(type(c["bytes"]) is int and 0 < c["bytes"] <= LIMIT, "rozmiar")
        require(matches(HEX, c["sha256"]), "SHA-256")
        require(c["policy"] in ("review", "reference"), "kwalifikacja")
        for field, cap in [("name", 40), ("purpose", 80), ("note", 512)]:
            require(line(c[field], cap), field)
        for key in ("id", "sha256", "asset"):
            token = (key, c[key].casefold())
            require(token not in used, "powtórzona wartość " + key)
            used.add(token)


def inspect(c, private):
    path = private / c["asset"]
    require(not path.is_symlink() and path.is_file() and path.stat().st_size == c["bytes"], "brak lub rozmiar " + c["asset"])
    body = path.read_bytes()
    require(len(body) == c["bytes"] and sha256(body).hexdigest() == c["sha256"], "inna zawartość " + c["asset"])
    result = subprocess.run([private / "probe"], input=body, stdout=subprocess.PIPE,
                            timeout=20, check=True)
    return json.loads(result.stdout)


def eligibility(manifest, c, probe, evidence):
    if c["sha256"] in manifest["withdrawn"]:
        return "withdrawn"
    if c["policy"] == "reference":
        return "reference"
    if probe.get("error") != 0 or probe.get("virtual_install_remove") is not True:
        return "incompatible"
    if not isinstance(evidence, dict):
        return "needs_device"
    expected = {"id": c["id"], "sha256": c["sha256"], "version": c["version"],
                "repo": c["repo"], "asset": c["asset"], "board": manifest["board"],
                "sumios": manifest["sumios"], "commit": manifest["commit"]}
    if any(evidence.get(k) != v for k, v in expected.items()):
        return "needs_device"
    tests = evidence.get("tests")
    if not isinstance(tests, dict) or set(tests) != TESTS or any(value is not True for value in tests.values()):
        return "needs_device"
    try:
        when = date.fromisoformat(evidence["tested_on"])
        if when > date.today() or when.isoformat() != evidence["tested_on"]:
            return "needs_device"
    except (ValueError, KeyError, TypeError):
        return "needs_device"
    if not line(evidence.get("tester"), 80) or not line(evidence.get("notes"), 1000):
        return "needs_device"
    if evidence.get("approved") is not True or not line(evidence.get("redistribution_basis"), 1000):
        return "needs_review"
    return "approved"


def build(manifest, root):
    validate(manifest)
    public = {k: manifest[k] for k in ("schema", "sequence", "board", "sumios", "commit", "withdrawn")}
    public["firmware"] = []
    report = []
    for c in manifest["candidates"]:
        probe = inspect(c, root / "private")
        path = root / "reports" / (c["sha256"] + ".json")
        evidence = read(path) if path.is_file() else None
        state = eligibility(manifest, c, probe, evidence)
        report.append({**c, "state": state, "probe": probe,
                       "source": f"https://github.com/{c['repo']}/releases/tag/{c['version']}"})
        if state != "approved":
            continue
        # The device derives the relative URL from the digest. It cannot be
        # supplied by an editor or redirect users to a third-party index.
        item = {k: c[k] for k in ("id", "name", "version", "purpose", "bytes", "sha256")}
        item.update(flash_bytes=probe["flash_bytes"], app_pages=probe["app_pages"],
                    tested_on=evidence["tested_on"])
        public["firmware"].append(item)
    require(len(json.dumps(public, ensure_ascii=False, indent=2).encode()) < 65536, "rozmiar katalogu")
    return public, report


def write_json(path, data):
    tmp = path.with_suffix(".json.tmp")
    tmp.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    tmp.replace(path)


if __name__ == "__main__":
    catalog, report = build(read(ROOT / "candidates.json"), ROOT)
    write_json(ROOT / "report.json", report)
    write_json(ROOT / "catalog.json", catalog)
    for row in report:
        print(row["name"], row["state"], row["probe"])
    print("W szkicu katalogu:", len(catalog["firmware"]))
