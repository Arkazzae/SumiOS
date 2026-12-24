#!/usr/bin/env python3
"""Tests of tools/release/apps_list.py, of the workflow that signs the list on GitHub, and of the
list in updates/ when there is one. The signing tests make a key in a temporary folder and need the
Python package `cryptography`; without it they are skipped. GitHub runs them all, in firmware.yml."""

import contextlib
import hashlib
import importlib.util
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
import unittest.mock
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "release"))
import apps_list  # noqa: E402

CRYPTOGRAPHY = importlib.util.find_spec("cryptography") is not None
WORKFLOW = ROOT / ".github/workflows/apps-list.yml"
LIST = apps_list.PUBLISHED
# Git without the settings of this computer, and without the repository of a hook that runs this.
CLEAN = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
CLEAN.update(GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1")


def quiet(argv):
    with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
        return apps_list.main(argv)


class Format(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.entries = apps_list.from_index()
        cls.data = apps_list.render(cls.entries, 5)

    def test_every_published_version(self):
        index = json.loads((ROOT / "sumios.json").read_text())
        versions = sum(len(app["versions"]) for app in index["apps"])
        windows = sum("portal" in version for app in index["apps"] for version in app["versions"])
        self.assertEqual(len(self.entries), versions + windows)
        self.assertTrue(self.data.startswith(b"sumios-apps 1 5\napp calculator "))
        self.assertEqual(self.data.count(b"\n"), versions + windows + 1)

    def test_same_bytes_every_time(self):
        shuffled = list(reversed(self.entries))
        self.assertEqual(apps_list.render(shuffled, 5), self.data)
        self.assertEqual(apps_list.parse(self.data), (5, self.entries))

    def test_refused(self):
        lines = self.data.split(b"\n")
        cases = {
            "crlf": self.data.replace(b"\n", b"\r\n"),
            "trailing space": self.data.replace(b"\n", b" \n"),
            "duplicate": b"\n".join(lines[:2] + lines[1:]),
            "unsorted": b"\n".join([lines[0], lines[2], lines[1]] + lines[3:]),
            "long id": self.data + b"app " + b"a" * 16 + b" 1.0.0 1 " + b"0" * 64 + b"\n",
            "uppercase hex": self.data[:-2] + b"F\n",
            "truncated": self.data[:-1],
            "leading zero": self.data.replace(b" 5\n", b" 05\n", 1),
            "zero": self.data.replace(b" 5\n", b" 0\n", 1),
            "other format": self.data.replace(b"apps 1", b"apps 2", 1),
            "other kind": self.data + b"apps x 1.0.0 1 " + b"0" * 64 + b"\n",
            "update list": (ROOT / "tests/data/signed_list.json").read_bytes(),
            "too long": b"sumios-apps 1 5\n" + b"".join(
                f"app x{i:03d} 1.0.0 1 {i:064x}\n".encode() for i in range(100)),
        }
        for name, data in cases.items():
            with self.subTest(name), self.assertRaises(ValueError):
                apps_list.parse(data)

    def test_not_an_update_list(self):
        with self.assertRaises(json.JSONDecodeError):
            json.loads(self.data)

    def test_portal_entries_parse(self):
        portal = ("portal", "zz", "1.1.0", 4096, "ab" * 32)
        sequence, entries = apps_list.parse(apps_list.render(self.entries + [portal], 9))
        self.assertEqual(sequence, 9)
        self.assertEqual(entries[-1], portal)

    def test_no_sha_or_version_twice(self):
        app = self.entries[0]
        for twin in (app[:3] + (1, "cd" * 32), ("app", "other", "1.0.0", 1, app[4])):
            with self.subTest(twin), self.assertRaises(ValueError):
                apps_list.render(self.entries + [twin], 5)


class Files(unittest.TestCase):
    def setUp(self):
        self.folder = Path(tempfile.mkdtemp(prefix="apps-list-"))
        self.out = self.folder / "sumios-apps.list"

    def tearDown(self):
        for path in sorted(self.folder.rglob("*"), reverse=True):
            path.rmdir() if path.is_dir() else path.unlink()
        self.folder.rmdir()

    def test_check(self):
        self.assertEqual(quiet(["--sequence", "3", "--out", str(self.out)]), 0)
        self.assertEqual(quiet(["--check", str(self.out)]), 0)
        lines = self.out.read_bytes().split(b"\n")
        self.out.write_bytes(b"\n".join(lines[:1] + lines[2:]))
        self.assertEqual(quiet(["--check", str(self.out)]), 1)
        self.assertEqual(apps_list.check(self.out)[0][:9], "missing: ")
        self.out.write_bytes(apps_list.render(apps_list.from_index() + [
            ("app", "zzz", "1.0.0", 1, "ef" * 32)], 3))
        self.assertTrue(apps_list.check(self.out)[0].startswith("not in sumios.json"))
        self.out.write_bytes(b"{}")
        self.assertEqual(quiet(["--check", str(self.out)]), 1)

    def test_numbers_only_grow(self):
        self.assertEqual(quiet(["--sequence", "4", "--out", str(self.out)]), 0)
        first = self.out.read_bytes()
        self.assertEqual(quiet(["--sequence", "3", "--out", str(self.out)]), 1)
        self.assertEqual(quiet(["--sequence", "4", "--out", str(self.out)]), 0)
        self.out.write_bytes(apps_list.render(apps_list.from_index()[1:], 4))
        self.assertEqual(quiet(["--sequence", "4", "--out", str(self.out)]), 1)
        self.assertEqual(quiet(["--sequence", "5", "--out", str(self.out)]), 0)
        self.assertNotEqual(self.out.read_bytes(), first)
        self.assertEqual(quiet(["--sequence", "0", "--out", str(self.out)]), 1)
        self.assertEqual(quiet(["--sequence", str(2**32), "--out", str(self.out)]), 1)

    def test_stale_signature_removed(self):
        sig = self.folder / "sumios-apps.list.sig"
        sig.write_bytes(b"\1\0" + bytes(64))
        self.assertEqual(quiet(["--sequence", "2", "--out", str(self.out)]), 0)
        self.assertFalse(sig.exists())

    def test_package_must_match(self):
        store = self.folder / "store/level"
        store.mkdir(parents=True)
        (store / "1.0.0.app").write_bytes(b"x" * 10)
        index = {"format": 1, "apps": [{"id": "level", "versions": [
            {"version": "1.0.0", "size": 10, "sha256": "00" * 32,
             "file": "store/level/1.0.0.app"}]}]}
        (self.folder / "sumios.json").write_text(json.dumps(index))
        with self.assertRaises(ValueError):
            apps_list.from_index(self.folder / "sumios.json", self.folder)


@unittest.skipUnless(CRYPTOGRAPHY, "needs the Python package cryptography")
class Signature(unittest.TestCase):
    def setUp(self):
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric import ec
        self.folder = Path(tempfile.mkdtemp(prefix="apps-list-"))
        self.key = self.folder / "test.pem"
        private = ec.generate_private_key(ec.SECP256R1())
        self.key.write_bytes(private.private_bytes(serialization.Encoding.PEM,
                                                   serialization.PrivateFormat.PKCS8,
                                                   serialization.NoEncryption()))
        self.point = private.public_key().public_bytes(
            serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
        self.keys = apps_list.source_keys() + [self.point]
        self.out = self.folder / "sumios-apps.list"
        self.data = apps_list.render(apps_list.from_index(), 8)

    def tearDown(self):
        for path in self.folder.iterdir():
            path.unlink()
        self.folder.rmdir()

    def test_signed_with_the_slot_of_the_key(self):
        apps_list.write(self.out, self.data, self.key, self.keys)
        sig = self.out.with_name("sumios-apps.list.sig").read_bytes()
        self.assertEqual(sig[:2], bytes([1, len(self.keys) - 1]))
        self.assertTrue(apps_list.verify(self.keys, self.data, sig))
        changed = bytearray(self.data)
        changed[40] ^= 1
        self.assertFalse(apps_list.verify(self.keys, bytes(changed), sig))
        for at in (0, 1, 2, 34, 65):
            bad = bytearray(sig)
            bad[at] ^= 1
            self.assertFalse(apps_list.verify(self.keys, self.data, bytes(bad)))
        self.assertFalse(apps_list.verify(self.keys, self.data, sig[:-1]))

    def test_key_not_in_the_source(self):
        with self.assertRaises(ValueError):
            apps_list.write(self.out, self.data, self.key)
        self.assertFalse(self.out.exists())
        self.assertEqual(quiet(["--sequence", "8", "--out", str(self.out), "--key", str(self.key)]),
                         1)
        self.assertFalse(self.out.exists())


class Repository(unittest.TestCase):
    """A small repository with two packages and `main` on a server, which is a folder."""

    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.work = Path(work.name)
        self.server, self.root = self.work / "server.git", self.work / "main"
        self.git("init", "-q", "--bare", "-b", "main", self.server, at=self.work)
        self.git("clone", "-q", self.server, self.root, at=self.work)
        self.git("checkout", "-q", "-B", "main")
        self.versions = {}
        self.publish("level", "1.0.0")
        self.publish("radio", "1.0.0", window=True)
        self.commit("Publish two apps")
        self.list = self.root / LIST

    def git(self, *args, at=None):
        run = subprocess.run(["git", "-c", "user.name=test", "-c", "user.email=test@example.invalid",
                              *map(str, args)], cwd=at or self.root, env=CLEAN,
                             capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        return run.stdout.strip()

    def commit(self, message, at=None):
        self.git("add", "-A", at=at)
        self.git("commit", "-q", "--allow-empty", "-m", message, at=at)

    def publish(self, ident, version, window=False, at=None):
        """Writes a package and sumios.json, which has one version of each app."""
        root = at or self.root

        def file(name):
            data = f"{ident} {version} {name}".encode()
            path = root / f"store/{ident}/{version}.{name}"
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
            return {"file": str(path.relative_to(root)), "size": len(data),
                    "sha256": hashlib.sha256(data).hexdigest()}
        self.versions[ident] = {"version": version, **file("app"),
                                **({"portal": file("portal")} if window else {})}
        (root / "sumios.json").write_text(json.dumps({"format": 1, "apps": [
            {"id": i, "versions": [v]} for i, v in sorted(self.versions.items())]}))

    def entries(self):
        return apps_list.from_index(self.root / "sumios.json", self.root)

    def put(self, sequence, entries=None):
        """An unsigned list, for the tests of the numbers."""
        self.list.parent.mkdir(exist_ok=True)
        self.list.write_bytes(apps_list.render(self.entries() if entries is None else entries,
                                               sequence))


class Numbers(Repository):
    def problems(self):
        return apps_list.numbers(self.root)

    def test_none_and_first(self):
        self.assertEqual(self.problems(), [])
        self.put(1)
        self.assertEqual(self.problems(), [])
        self.commit("List 1")
        self.assertEqual(self.problems(), [])

    def test_never_lower_or_twice(self):
        self.put(7)
        self.commit("List 7")
        for number, problem in ((6, "there was a list 7 before"), (7, "had the number 7"), (8, None)):
            self.put(number, self.entries()[1:])
            with self.subTest(number):
                found = self.problems()
                self.assertEqual(len(found), int(problem is not None), found)
                if problem:
                    self.assertIn(problem, found[0])
        # Not only the list just before counts.
        self.commit("List 8")
        self.put(9)
        self.commit("List 9")
        self.put(8, self.entries()[1:])
        self.assertEqual(len(self.problems()), 1)

    def test_removed(self):
        self.put(3)
        self.commit("List 3")
        self.list.unlink()
        self.assertIn("was removed", self.problems()[0])
        self.commit("Remove it")
        self.assertIn("was removed", self.problems()[0])
        self.put(1)
        self.assertIn("a list 3 before", self.problems()[0])

    def test_merge_that_takes_the_older_side(self):
        self.put(5)
        self.commit("List 5")
        self.git("branch", "old")
        self.put(6, self.entries()[1:])
        self.commit("List 6")
        self.git("checkout", "-q", "old")
        self.commit("Something else")
        # The result is the same as `old`, so plain `git log` would not look at `main` at all.
        self.git("merge", "-q", "-s", "ours", "-m", "Merge main", "main")
        self.assertIn("a list 6 before", self.problems()[0])

    def test_an_earlier_list_that_does_not_parse(self):
        self.list.parent.mkdir()
        self.list.write_bytes(b"{}")
        self.commit("Broken")
        with self.assertRaises(ValueError):
            self.problems()
        self.put(1)
        self.assertEqual(self.problems(), [])


@unittest.skipUnless(CRYPTOGRAPHY, "needs the Python package cryptography")
class Signed(Repository):
    PASSPHRASE = "of this test"

    def setUp(self):
        super().setUp()
        self.pem, self.point = self.make_key()
        self.key = self.work / "test.pem"
        self.key.write_text(self.pem)
        os.environ["SUMIOS_KEY_PASSPHRASE"] = self.PASSPHRASE
        self.addCleanup(os.environ.pop, "SUMIOS_KEY_PASSPHRASE", None)

    def make_key(self):
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric import ec
        private = ec.generate_private_key(ec.SECP256R1())
        pem = private.private_bytes(
            serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
            serialization.BestAvailableEncryption(self.PASSPHRASE.encode()))
        return pem.decode(), private.public_key().public_bytes(
            serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)

    def files(self):
        return {p.name: p.read_bytes() for p in self.list.parent.glob("*")}


class Update(Signed):
    def update(self):
        return apps_list.update(self.list, self.key, self.root / "sumios.json", self.root,
                                [self.point])

    def refused(self, reason):
        before = self.files()
        with self.assertRaisesRegex(ValueError, reason):
            self.update()
        self.assertEqual(self.files(), before)

    def test_next_number_only_for_other_packages(self):
        sig = apps_list.signature_of(self.list)
        self.assertEqual(self.update(), [self.list, sig])
        self.assertEqual(apps_list.current(self.list, [self.point]), (1, self.entries()))
        before = self.files()
        self.assertEqual(self.update(), [])
        self.assertEqual(self.files(), before)
        self.publish("level", "1.1.0")
        self.assertEqual(self.update(), [self.list, sig])
        self.assertEqual(apps_list.current(self.list, [self.point]), (2, self.entries()))
        del self.versions["radio"]  # Withdrawn.
        self.publish("level", "1.1.0")
        self.update()
        sequence, entries = apps_list.current(self.list, [self.point])
        self.assertEqual((sequence, len(entries)), (3, 1))

    def test_every_file_must_be_there_and_right(self):
        self.update()
        self.publish("level", "1.1.0")
        for name in ("store/level/1.1.0.app", "store/radio/1.0.0.portal"):
            path = self.root / name
            data = path.read_bytes()
            path.unlink()
            with self.subTest(name):
                self.refused("is missing")
                path.write_bytes(data[:-1] + b"?")
                self.refused("is not the file sumios.json describes")
            path.write_bytes(data)
        self.assertEqual(len(self.update()), 2)

    def test_only_files_in_store(self):
        path = self.root / "store/level/1.0.0.app"
        shutil.copy(path, self.root / "level.app")
        for name in ("level.app", "store/../level.app", str(path), "https://example.com/level.app",
                     None):
            self.versions["level"]["file"] = name
            (self.root / "sumios.json").write_text(json.dumps({"format": 1, "apps": [
                {"id": "level", "versions": [self.versions["level"]]}]}))
            with self.subTest(name):
                self.refused("is not in store/")

    def test_a_list_that_is_not_right_stays(self):
        self.update()
        self.publish("level", "1.1.0")
        sig = apps_list.signature_of(self.list)
        text, signature = self.list.read_bytes(), sig.read_bytes()
        self.list.write_bytes(b"{}")
        self.refused("does not start with")
        self.list.write_bytes(text.replace(b" 1 1\n", b" 1 9\n", 1))
        self.refused("is not by a key in the source")
        self.list.write_bytes(text)
        sig.write_bytes(signature[:-1] + bytes([signature[-1] ^ 1]))
        self.refused("is not by a key in the source")
        sig.unlink()
        self.refused("not both there")
        sig.write_bytes(signature)
        self.list.unlink()
        self.refused("not both there")
        self.list.write_bytes(text)
        self.assertEqual(len(self.update()), 2)

    def test_a_wrong_signature_counts_without_a_change(self):
        self.update()
        sig = apps_list.signature_of(self.list)
        sig.write_bytes(sig.read_bytes()[:-1])
        self.refused("is not by a key in the source")

    def test_foreign_key(self):
        self.key.write_text(self.make_key()[0])
        self.refused("devices would refuse it")
        self.assertFalse(self.list.exists())

    def test_options(self):
        index = ["--index", str(self.root / "sumios.json")]
        for bad in (["--update", str(self.list)],
                    ["--update", str(self.list), "--key", str(self.key), "--sequence", "4"], []):
            with self.subTest(bad), self.assertRaises(SystemExit):
                quiet(index + bad)
        # Signing by hand wants every file too. Making a list without a key does not.
        (self.root / "store/level/1.0.0.app").unlink()
        out = ["--sequence", "4", "--out", str(self.work / "x.list")]
        self.assertEqual(quiet(index + out), 0)
        with unittest.mock.patch.object(apps_list, "source_keys", lambda: [self.point]):
            self.assertEqual(quiet(index + out + ["--key", str(self.key)]), 1)
            self.publish("level", "1.0.0")
            self.assertEqual(quiet(index + out + ["--key", str(self.key)]), 0)

    def test_published(self):
        def number(root=self.root):
            return apps_list.published(root, [self.point])
        self.assertEqual(number(), 0)
        self.update()
        self.commit("List 1")
        self.assertEqual(number(), 1)
        self.publish("level", "1.1.0")  # A pull request does not have to bring a new list.
        self.commit("Publish an app")
        self.assertEqual(number(), 1)
        first = self.files()
        self.update()
        self.commit("List 2")
        self.assertEqual(number(), 2)
        self.git("push", "-q", "origin", "main")
        self.git("clone", "-q", "--depth", "1", self.server.as_uri(), self.work / "shallow")
        with self.assertRaisesRegex(ValueError, "whole history"):
            number(self.work / "shallow")
        with self.assertRaisesRegex(ValueError, "not by a key"):
            apps_list.published(self.root, [self.make_key()[1]])
        for name, data in first.items():  # An old list with its good signature.
            (self.list.parent / name).write_bytes(data)
        with self.assertRaisesRegex(ValueError, "a list 2 before"):
            number()


def steps():
    """The `run` of each step of the workflow by its name, and whether it is given the key."""
    found = {}
    for part in WORKFLOW.read_text().split("\n      - ")[1:]:
        name = re.match(r"name: (.*)", part)
        if name:
            head, _, body = part.partition("        run: |\n")
            found[name[1]] = ("secrets." in head, re.sub(r"^ {10}", "", body, flags=re.M))
    return found


class Workflow(Signed):
    """Runs the steps of apps-list.yml as GitHub does, on the small repository."""

    CHECK, SIGN, COMMIT = "Check the packages and the list that is there", "Sign the list", \
        "Check and commit it"

    def setUp(self):
        super().setUp()
        for name in ("tools/release/apps_list.py", "tools/release/public_keys.py"):
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(ROOT / name, self.root / name)
        # The published apps have tests of their own, tests/test_publish.py.
        (self.root / "tools/apps").mkdir()
        (self.root / "tools/apps/publish.py").write_text("")
        header = self.root / apps_list.SOURCE.relative_to(ROOT)
        header.parent.mkdir(parents=True)
        header.write_text("KEYS[][65] = {\n    {" + ", ".join(map(str, self.point)) + "},\n};\n")
        self.commit("Add the tools")
        self.git("push", "-q", "origin", "main")
        # Python with this test's packages, also as the environment that the workflow makes.
        self.bin = self.work / "bin"
        self.bin.mkdir()
        self.program("python", f'exec "{sys.executable}" -B "$@"')
        self.program("pip", "exit 0")
        self.program("python3", 'if [ "$1 $2" = "-m venv" ]; then mkdir -p "$3" && '
                     f'cp -R "{self.bin}" "$3/bin"; else exec "{sys.executable}" -B "$@"; fi')
        self.runs = 0

    def program(self, name, text):
        (self.bin / name).write_text(f"#!/bin/sh\n{text}\n")
        (self.bin / name).chmod(0o755)

    def start(self):
        """A runner with a fresh checkout of the newest main."""
        self.runs += 1
        folder = self.work / f"runner-{self.runs}"
        (folder / "temp").mkdir(parents=True)
        self.git("clone", "-q", self.server.as_uri(), folder / "main", at=self.work)
        return folder

    def step(self, runner, name, code=0):
        secret, script = steps()[name]
        env = {**CLEAN, "PATH": f"{self.bin}{os.pathsep}{os.environ['PATH']}",
               "RUNNER_TEMP": str(runner / "temp"), "GITHUB_OUTPUT": str(runner / "output")}
        env.pop("SUMIOS_KEY_PASSPHRASE", None)
        if secret:
            env.update(KEY=self.pem, SUMIOS_KEY_PASSPHRASE=self.PASSPHRASE)
        run = subprocess.run(["bash", "-e", "-c", script], cwd=runner / "main", env=env,
                             capture_output=True, text=True)
        self.assertEqual(run.returncode, code, run.stdout + run.stderr)
        self.assertFalse((runner / "temp/daily.pem").exists())
        return run.stdout + run.stderr

    def signs(self, runner):
        """The first step. Says whether it wants the other two."""
        self.step(runner, self.CHECK)
        return (runner / "output").read_text() == "sign=yes\n"

    def run_all(self):
        runner = self.start()
        if self.signs(runner):
            self.step(runner, self.SIGN)
            self.step(runner, self.COMMIT)
        return runner

    def push(self, message):
        """Another commit of somebody on main."""
        self.commit(message)
        self.git("pull", "-q", "--rebase", "origin", "main")
        self.git("push", "-q", "origin", "main")

    def on_server(self):
        """The number of the list on main, after checking everything about it."""
        self.git("pull", "-q", "--rebase", "origin", "main")
        self.assertEqual(self.git("status", "--porcelain"), "")
        self.assertEqual(apps_list.check(self.list, self.root / "sumios.json", self.root), [])
        return apps_list.published(self.root, [self.point])

    def test_shape(self):
        text = WORKFLOW.read_text()
        self.assertEqual({name: secret for name, (secret, _) in steps().items()},
                         {self.CHECK: False, self.SIGN: True, self.COMMIT: False})
        self.assertEqual(text.count("if: steps.before.outputs.sign == 'yes'"), 2)
        self.assertRegex(text, r"(?m)^concurrency:\n  group: apps-list\n  cancel-in-progress: false$")
        self.assertRegex(text, r"branches: \[main\]\n    paths: \[sumios.json\]\n  workflow_dispatch:")
        self.assertRegex(text, r"ref: main\n +fetch-depth: 0\n")

    def test_first_next_and_none(self):
        self.run_all()
        self.assertEqual(self.on_server(), 1)
        self.assertEqual(self.git("show", "--format=", "--name-only", "HEAD").split(),
                         [LIST, LIST + ".sig"])
        self.assertEqual(self.git("log", "-1", "--format=%s"), "Sign list 1 of the official apps")
        tip = self.git("rev-parse", "HEAD")
        self.assertFalse(self.signs(self.start()))
        self.publish("level", "1.1.0")
        self.push("Publish an app")
        self.run_all()
        self.assertEqual(self.on_server(), 2)
        self.assertNotEqual(self.git("rev-parse", "HEAD"), tip)

    def test_main_moved(self):
        runner = self.start()
        self.assertTrue(self.signs(runner))
        self.step(runner, self.SIGN)
        (self.root / "README.md").write_text("Something else\n")
        self.push("Change something else")
        self.step(runner, self.COMMIT)
        self.assertEqual(self.on_server(), 1)
        self.assertTrue((self.root / "README.md").exists())

    def test_the_index_moved(self):
        runner = self.start()
        self.assertTrue(self.signs(runner))
        self.step(runner, self.SIGN)
        self.publish("level", "1.1.0")
        self.push("Publish an app")
        self.assertIn("sumios.json changed meanwhile", self.step(runner, self.COMMIT))
        self.git("pull", "-q", "--rebase", "origin", "main")
        self.assertFalse(self.list.exists())
        self.run_all()  # The run of that push.
        self.assertEqual(self.on_server(), 1)

    def test_two_runs_at_once(self):
        """Even without `concurrency`, only one list gets the number."""
        runners = [self.start(), self.start()]
        for runner in runners:
            self.assertTrue(self.signs(runner))
            self.step(runner, self.SIGN)
        self.step(runners[0], self.COMMIT)
        self.step(runners[1], self.COMMIT, code=1)
        self.assertEqual(self.on_server(), 1)
        self.assertEqual(len(apps_list.committed(self.root)), 1)

    def test_bad_list_or_package(self):
        self.run_all()
        self.assertEqual(self.on_server(), 1)
        self.publish("level", "1.1.0")
        (self.root / "store/level/1.1.0.app").unlink()
        self.push("Forget the package")
        runner = self.start()
        self.assertTrue(self.signs(runner))
        self.assertIn("is missing", self.step(runner, self.SIGN, code=1))
        self.publish("level", "1.1.0")
        self.list.unlink()
        apps_list.signature_of(self.list).unlink()
        self.push("Remove the list")
        self.assertIn("was removed", self.step(self.start(), self.CHECK, code=1))

    def test_an_unchecked_result_is_not_pushed(self):
        runner = self.start()
        self.assertTrue(self.signs(runner))
        self.step(runner, self.SIGN)
        sig = runner / "main" / (LIST + ".sig")
        sig.write_bytes(sig.read_bytes()[:-1] + b"?")
        self.assertIn("not by a key", self.step(runner, self.COMMIT, code=1))
        self.git("fetch", "-q", "origin")
        self.assertEqual(self.git("rev-parse", "origin/main"), self.git("rev-parse", "HEAD"))


class InTheRepository(unittest.TestCase):
    """The list in updates/, if there is one. That it names the newest packages is not demanded:
    only `main` signs, after the change to sumios.json is there."""

    def test_list(self):
        path = ROOT / LIST
        if path.exists() or apps_list.signature_of(path).exists():
            apps_list.parse(path.read_bytes())
            self.assertEqual(len(apps_list.signature_of(path).read_bytes()), 66)
            if CRYPTOGRAPHY:
                apps_list.current(path, apps_list.source_keys())

    @unittest.skipUnless((ROOT / ".git").exists() and shutil.which("git"), "needs git")
    def test_number(self):
        # A shallow copy has fewer lists to compare with. firmware.yml has them all.
        self.assertEqual(apps_list.numbers(ROOT), [])


if __name__ == "__main__":
    unittest.main()
