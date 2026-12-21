"""Make a disposable P-256 update key for one build, in that build's folder.

Writes key.pem, the private key the tests sign with, and key.h with its
public point as SUMIOS_TEST_KEY, which only test builds trust. Nothing
here is ever committed or used for a release.
"""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/release"))
from public_keys import source_keys


def openssl(*args):
    return subprocess.run(["openssl", *args], check=True, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE).stdout


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    key = out / "key.pem"
    key.write_bytes(openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout"))
    key.chmod(0o600)
    point = openssl("ec", "-in", str(key), "-pubout", "-outform", "DER")[-65:]
    if len(point) != 65 or point[0] != 4 or point in source_keys():
        raise ValueError("Unexpected test key")
    (out / "key.h").write_text("#define SUMIOS_TEST_KEY " + ",".join(map(str, point)) + "\n")


if __name__ == "__main__":
    main()
