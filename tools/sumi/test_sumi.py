#!/usr/bin/env python3
"""Tries the sumi command line against the portal's mock, as a person would use it.

    python3 tools/sumi/test_sumi.py

Each test starts its own mock on a free port with an empty card and gives sumi a home folder of
its own, so nothing here touches the real ~/.config/sumi. Needs Node 20.
"""

import contextlib
import importlib.util
import io
import json
import os
import queue
import re
import shutil
import signal
import stat
import subprocess
import sys
import tempfile
import threading
import time
import types
import unittest
from pathlib import Path
from unittest.mock import patch

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SUMI = HERE / "sumi.py"
MOCK = ROOT / "tools" / "portal" / "mock.mjs"
WAIT = 10


class Lines:
    """The lines a process prints, read on a thread so that waiting for one never blocks."""

    def __init__(self, stream):
        self.lines = queue.Queue()
        self.seen = []
        threading.Thread(target=self.read, args=(stream,), daemon=True).start()

    def read(self, stream):
        for line in stream:
            self.lines.put(line.rstrip("\n"))

    def wait(self, pattern, timeout=WAIT):
        end = time.monotonic() + timeout
        while True:
            for line in self.seen:
                m = re.search(pattern, line)
                if m:
                    self.seen.remove(line)
                    return m
            left = end - time.monotonic()
            if left <= 0:
                raise AssertionError(f"no line matching {pattern!r}")
            try:
                self.seen.append(self.lines.get(timeout=left))
            except queue.Empty:
                pass


class Mock:
    def __init__(self, folder, dev=True, port=0):
        self.card = Path(tempfile.mkdtemp(dir=folder))
        command = ["node", str(MOCK), "--port", str(port), "--card", str(self.card), "--app", "none", "--auto-accept"]
        self.process = subprocess.Popen(command + (["--dev"] if dev else []), cwd=ROOT,
                                        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.out = Lines(self.process.stdout)
        self.code = self.out.wait(r"pairing code: (\d{6})")[1]
        self.address = self.out.wait(r"portal: http://(127\.0\.0\.1:\d+)")[1]

    def next_code(self):
        """The mock draws a new code after every pairing."""
        self.code = self.out.wait(r"pairing code: (\d{6})")[1]

    def stop(self):
        if self.process.poll() is None:
            self.process.terminate()
            self.process.wait(WAIT)
        self.process.stdout.close()


class Test(unittest.TestCase):
    def setUp(self):
        self.folder = Path(tempfile.mkdtemp(prefix="sumi-test-"))
        self.home = self.folder / "home"
        self.home.mkdir()
        self.mocks = []
        self.processes = []
        self.mock = self.start()

    def tearDown(self):
        for p in self.processes:
            if p.poll() is None:
                p.kill()
                p.wait()
            p.stdout.close()
            p.stderr.close()
        for m in self.mocks:
            m.stop()
        shutil.rmtree(self.folder, ignore_errors=True)

    def start(self, **kw):
        m = Mock(self.folder, **kw)
        self.mocks.append(m)
        return m

    def env(self, **extra):
        env = {k: v for k, v in os.environ.items() if k != "SUMI_DEVICE"}
        env.update(HOME=str(self.home), PYTHONIOENCODING="utf-8", **extra)
        return env

    def sumi(self, *args, input=None, env=None):
        return subprocess.run([sys.executable, str(SUMI), *args], input=input, capture_output=True,
                              text=True, encoding="utf-8", env=env or self.env(), timeout=120)

    def ok(self, *args, **kw):
        r = self.sumi(*args, **kw)
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout

    def refused(self, code, *args, **kw):
        r = self.sumi(*args, **kw)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        return r.stderr

    def background(self, *args):
        p = subprocess.Popen([sys.executable, str(SUMI), *args], stdout=subprocess.PIPE,
                             stderr=subprocess.PIPE, text=True, encoding="utf-8", env=self.env())
        self.processes.append(p)
        return p, Lines(p.stdout)

    def pair(self, mock=None):
        mock = mock or self.mock
        out = self.ok("pair", mock.address, input=mock.code + "\n")
        mock.next_code()
        return out

    @property
    def config(self):
        return self.home / ".config" / "sumi" / "devices.json"

    # --- Pairing ---

    def test_pair(self):
        out = self.pair()
        self.assertIn("Paired", out)
        saved = json.loads(self.config.read_text())
        self.assertEqual(saved["default"], self.mock.address)
        self.assertRegex(saved["devices"][self.mock.address]["token"], r"^[0-9a-f]{32}$")
        self.assertIn("dev mode  on", self.ok("status"))

    def test_file_mode(self):
        self.pair()
        self.assertEqual(stat.S_IMODE(self.config.stat().st_mode), 0o600)
        self.assertEqual(stat.S_IMODE(self.config.parent.stat().st_mode), 0o700)
        # Writing it again, as a second pairing does, keeps the mode.
        self.pair()
        self.assertEqual(stat.S_IMODE(self.config.stat().st_mode), 0o600)

    def test_wrong_code(self):
        wrong = f"{(int(self.mock.code) + 1) % 1000000:06d}"
        self.assertIn("Wrong code", self.refused(1, "pair", self.mock.address, input=wrong + "\n"))
        self.assertFalse(self.config.exists())
        # Not six digits is caught here and never counts against the lockout on the device.
        self.assertIn("six digits", self.refused(2, "pair", self.mock.address, input="12345\n"))
        self.pair()

    def test_lockout_in_words(self):
        wrong = f"{(int(self.mock.code) + 1) % 1000000:06d}"
        for _ in range(3):
            self.refused(1, "pair", self.mock.address, input=wrong + "\n")
        err = self.refused(1, "pair", self.mock.address, input=self.mock.code + "\n")
        self.assertRegex(err, r"Try again in (30|29) seconds")

    def test_no_device(self):
        self.assertIn("Cannot reach", self.refused(3, "pair", "127.0.0.1:1", input="123456\n"))
        self.assertIn("sumi pair", self.refused(2, "status"))

    def test_choosing_a_device(self):
        self.pair()
        other = self.start()
        self.pair(other)
        # The last paired is the default; --device and SUMI_DEVICE pick the other one.
        self.assertIn(other.address, self.ok("status"))
        self.assertIn(self.mock.address, self.ok("-d", self.mock.address, "status"))
        self.assertIn(self.mock.address, self.ok("status", "--device", f"http://{self.mock.address}/"))
        self.assertIn(self.mock.address, self.ok("status", env=self.env(SUMI_DEVICE=self.mock.address)))
        self.assertIn("Not paired", self.refused(1, "-d", "127.0.0.1:1", "status"))

    # --- Files ---

    def test_round_trip(self):
        self.pair()
        folder = "/Zdjęcia z wakacji"
        self.assertIn("Made", self.ok("mkdir", folder))
        names = ["Łódź nad morzem.txt", "a+b ąę śćź.bin", "100% żółw.txt"]
        data = {names[0]: "Zażółć gęślą jaźń\n".encode(), names[1]: os.urandom(300000), names[2]: b""}
        sent, back = self.folder / "sent", self.folder / "back"
        sent.mkdir()
        back.mkdir()
        for name in names:
            (sent / name).write_bytes(data[name])
            self.ok("put", str(sent / name), folder + "/")
        listing = self.ok("ls", folder)
        for name in names:
            self.assertIn(name, listing)
            self.assertEqual((self.mock.card / folder[1:] / name).read_bytes(), data[name])
            self.ok("get", f"{folder}/{name}", str(back))
            self.assertEqual((back / name).read_bytes(), data[name])
        self.assertEqual(sorted(os.listdir(back)), sorted(names))
        # A file can be put under another name, and read to stdout.
        self.ok("put", str(sent / names[0]), "/inny plik.txt")
        self.assertEqual(self.ok("get", "/inny plik.txt", "-"), data[names[0]].decode())
        self.assertIn("inny plik.txt", self.ok("ls"))

    def test_ls_says_the_space_once_it_is_known(self):
        """The device answers 0 of 0 while it still counts the card."""
        spec = importlib.util.spec_from_file_location("sumi", SUMI)
        sumi = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(sumi)
        for free, total, said in (0, 0, ""), (0, 2048, "0 bytes free of 2.0 KB\n"), (1024, 2048, "1.0 KB free of 2.0 KB\n"):
            device = types.SimpleNamespace(call=lambda *_, **__: {"entries": [], "free": free, "total": total})
            out = io.StringIO()
            with patch.object(sumi, "connect", lambda _: device), contextlib.redirect_stdout(out):
                sumi.cmd_ls(types.SimpleNamespace(path="/"))
            self.assertEqual(out.getvalue(), said)

    def test_rm_mkdir_mv(self):
        self.pair()
        local = self.folder / "note.txt"
        local.write_text("note\n")
        self.ok("mkdir", "/a")
        self.ok("mkdir", "/a/b c")
        self.assertIn("already there", self.refused(1, "mkdir", "/a"))
        self.assertIn("does not exist", self.refused(1, "mkdir", "/x/y"))
        self.ok("put", str(local), "/note.txt")
        # A target ending in / keeps the name.
        self.ok("mv", "/note.txt", "/a/b c/")
        self.assertTrue((self.mock.card / "a" / "b c" / "note.txt").exists())
        self.ok("mv", "/a/b c/note.txt", "/a/b c/notatka ż.txt")
        self.assertIn("notatka ż.txt", self.ok("ls", "/a/b c"))
        self.ok("mkdir", "/c")
        self.assertIn("already there", self.refused(1, "mv", "/c", "/a/b c"))
        self.assertIn("folder into itself", self.refused(1, "mv", "/a", "/a/b c/"))
        self.ok("rm", "/c")
        self.assertIn("not empty", self.refused(1, "rm", "/a/b c"))
        self.ok("rm", "/a/b c/notatka ż.txt")
        self.ok("rm", "/a/b c")
        self.ok("rm", "/a")
        self.assertIn("no folder", self.refused(1, "ls", "/a"))
        self.assertIn("no such file", self.refused(1, "rm", "/a"))
        self.assertIn("keeps that folder", self.refused(1, "put", str(local), "/system/x.txt"))
        self.assertIn("absolute", self.refused(2, "ls", "notes"))
        self.assertIn("Not a card path", self.refused(2, "rm", "/a/../b"))

    # --- Developer mode ---

    def image(self, size=200000):
        path = self.folder / "system.bin"
        path.write_bytes(os.urandom(size))
        return str(path)

    def test_push(self):
        self.pair()
        # The mock accepts at once, so the line about pressing Enter on the device is not shown.
        out = self.ok("push", self.image())
        self.assertIn("keeps the new system only if it runs for 20 s", out)

    def test_push_too_large(self):
        self.pair()
        err = self.refused(1, "push", self.image(0x280000 + 1))
        self.assertIn("too large", err)

    def test_push_dev_off(self):
        off = self.start(dev=False)
        self.pair(off)
        r = self.sumi("push", self.image())
        self.assertEqual(r.returncode, 1)
        self.assertIn("Developer mode is off. Turn it on in Settings", r.stderr)
        self.assertNotIn("press Enter", r.stdout)

    def test_push_then_log(self):
        self.pair()
        p, out = self.background("push", "--log", self.image())
        out.wait(r"keeps the new system")
        out.wait(r"I update: verified")
        p.send_signal(signal.SIGINT)
        self.assertEqual(p.wait(WAIT), 0)

    def test_log(self):
        self.pair()
        p, out = self.background("log")
        # First what the device logged before, then what happens now.
        out.wait(r"I portal: sumi paired")
        local = self.folder / "zdjęcie.txt"
        local.write_text("x")
        self.ok("put", str(local), "/zdjęcie.txt")
        out.wait(r"I portal: wrote /zdjęcie.txt, 1 bytes")
        p.send_signal(signal.SIGINT)
        self.assertEqual(p.wait(WAIT), 0)

    def test_log_unreachable(self):
        self.pair()
        self.mock.stop()
        self.assertIn("Cannot reach", self.refused(3, "log"))
        self.assertIn("Cannot reach", self.refused(3, "status"))

    def test_log_after_restart(self):
        self.pair()
        p, out = self.background("log")
        out.wait(r"sumi paired")
        port = self.mock.address.split(":")[1]
        self.mock.stop()
        # A device that comes back without this session: the log stops and says to pair again.
        time.sleep(0.5)
        self.start(port=port)
        self.assertEqual(p.wait(WAIT), 1)
        err = p.stderr.read()
        self.assertIn("connecting again", err)
        self.assertIn("sumi pair", err)

    # --- Logging out ---

    def test_logout(self):
        self.pair()
        self.assertIn("Logged out", self.ok("logout"))
        self.assertNotIn(self.mock.address, json.loads(self.config.read_text())["devices"])
        self.assertIn("sumi pair", self.refused(2, "status"))
        self.assertIn(f"sumi pair {self.mock.address}", self.refused(1, "-d", self.mock.address, "ls"))

    def test_session_ended_on_device(self):
        self.pair()
        kept = self.config.read_bytes()
        self.ok("logout", "--all")
        # This computer still has the token, but the device no longer knows it.
        self.config.write_bytes(kept)
        err = self.refused(1, "status")
        self.assertIn("not paired", err)
        self.assertIn(f"Run: sumi pair {self.mock.address}", err)
        self.assertIn("already ended", self.ok("logout"))
        self.assertEqual(json.loads(self.config.read_text())["devices"], {})


if __name__ == "__main__":
    unittest.main(verbosity=2)
