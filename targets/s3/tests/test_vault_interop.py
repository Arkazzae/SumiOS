"""Compare the native vault with the simulator, using disposable inputs only."""
from ctypes import CDLL, c_bool, c_int, c_size_t, c_void_p, create_string_buffer
import hashlib
import hmac
import os
from pathlib import Path
import random
import shlex
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
TARGET = ROOT / "targets/s3"


def build(directory, compiler, openssl, native):
    flags = ["-dynamiclib"] if sys.platform == "darwin" else ["-shared", "-fPIC"]
    library = directory / ("native.so" if native else "reference.so")
    if native:
        caller = directory / "caller.c"
        caller.write_text('#include <stdbool.h>\n'
                          'const char *s3_app_id(void) { return "passwords"; }\n'
                          'bool s3_app_sushi(void) { return false; }\n')
        args = ["-DS3_BOOT_APPS", "-Icomponents/gfx/include", caller,
                TARGET / "vault.c", TARGET / "vault_gcm.c", TARGET / "crypto/ghash.c", TARGET / "tests/vault_random.c",
                TARGET / "tests/vault_engine.c", TARGET / "boot/loader/sha256.c"]
    else:
        paths = [f"-I{openssl}/include", f"-L{openssl}/lib"] if openssl else []
        args = [*paths, "tools/vault/openssl.c", "-lcrypto"]
    subprocess.run([*shlex.split(compiler), "-std=c17", "-O2", *flags, "-Isdk/include",
                    *args, "-o", library], cwd=ROOT, check=True)
    lib = CDLL(str(library))
    ptr = c_void_p
    for func, result, inputs in [
        (lib.os_derive, c_bool, [ptr, ptr]),
        (lib.os_derived, c_int, [ptr]),
        (lib.os_seal, c_bool, [ptr, ptr, ptr, c_size_t, ptr]),
        (lib.os_unseal, c_bool, [ptr, ptr, ptr, c_size_t, ptr]),
        (lib.os_totp_mac, c_bool, [ptr, c_size_t, ptr, ptr]),
    ]:
        func.argtypes = inputs
        func.restype = result
    if native:
        lib.s3_vault_pending.restype = c_bool
        lib.s3_vault_step.restype = None
    return lib


class Interop(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        compiler = os.environ.get("CC", "cc")
        openssl = os.environ.get("OPENSSL_ROOT", "")
        cls.native = build(Path(tmp.name), compiler, openssl, True)
        cls.reference = build(Path(tmp.name), compiler, openssl, False)

    def setUp(self):
        self.data = random.Random(13721)

    def test_pbkdf2(self):
        native, reference = self.native, self.reference
        for size in (1, 12, 63, 64, 65, 96):
            password = bytes(self.data.randrange(32, 127) for _ in range(size))
            salt = self.data.randbytes(16)
            self.assertTrue(reference.os_derive(password, salt))
            self.assertTrue(native.os_derive(password, salt))
            for _ in range(600000):
                if not native.s3_vault_pending():
                    break
                native.s3_vault_step()
            key = hashlib.pbkdf2_hmac("sha256", password, salt, 600000)
            for lib in (native, reference):
                result = create_string_buffer(32)
                self.assertEqual(lib.os_derived(result), 1)
                self.assertEqual(result.raw, key)

    def test_seal_and_open_both_directions(self):
        native, reference = self.native, self.reference
        for size in (*range(1, 65), 511, 512, 513, 10561, 16384):
            key = self.data.randbytes(32)
            nonce = self.data.randbytes(12)
            clear = self.data.randbytes(size)
            out = create_string_buffer(size)
            a, b = create_string_buffer(size + 16), create_string_buffer(size + 16)
            self.assertTrue(native.os_seal(key, nonce, clear, size, a))
            self.assertTrue(reference.os_seal(key, nonce, clear, size, b))
            self.assertEqual(a.raw, b.raw)
            for lib, payload in ((native, b), (reference, a)):
                self.assertTrue(lib.os_unseal(key, nonce, payload, size, out))
                self.assertEqual(out.raw, clear)
                damaged = payload.raw[:-1] + bytes([payload.raw[-1] ^ 16])
                self.assertFalse(lib.os_unseal(key, nonce, damaged, size, out))
                self.assertEqual(out.raw, bytes(size))

    def test_totp_mac(self):
        for size in range(1, 65):
            key = self.data.randbytes(size)
            counter = self.data.randbytes(8)
            for lib in (self.native, self.reference):
                result = create_string_buffer(20)
                self.assertTrue(lib.os_totp_mac(key, size, counter, result))
                self.assertEqual(result.raw, hmac.digest(key, counter, "sha1"))


if __name__ == "__main__":
    unittest.main()
