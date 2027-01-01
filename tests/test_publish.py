#!/usr/bin/env python3
"""Tests of tools/apps/publish.py on invented apps. Packages are made here instead of by the
compiler, so the tests need only Python."""

import json
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "apps"))
import cover  # noqa: E402
import opens  # noqa: E402
import publish  # noqa: E402
import prepare_dev  # noqa: E402

build = publish.build
README = f"# Apps\n\n{publish.TABLE[0]}\nNothing is published yet.\n{publish.TABLE[1]}\n"


def fake_icon(lines):
    """A packed icon with a move and `lines` lines, as tools/icons/pack.py makes them."""
    icon = bytes([1 << 6 | 1, 10, 20])
    while lines:
        n = min(lines, 63)
        icon += bytes([2 << 6 | n]) + bytes(range(2 * n))
        lines -= n
    return icon + b"\0"


def fake_package(folder, api, icon=fake_icon(2), needs=1):
    """A package as tools/apps/build.py makes one, with a little code that depends on the
    sources."""
    info = json.loads((folder / "app.json").read_text(encoding="utf-8"))
    names = b"".join(f"{c}\0{n}\0".encode() for c, n in info.get("names", {}).items())
    names += b"\0" if names else b""
    section = publish.declaration.pack(info)
    endings = opens.pack(info)
    header = build.WIDEST if endings else build.WIDER if section else build.HEADER
    code = b"".join(p.read_bytes() for p in sorted(folder.glob("*.c")) if p.name != "test.c")
    head = header.size + len(names)
    image = bytearray(header.size) + names + icon + endings
    image += bytes(-len(image) % 4) + section + code
    at = [len(image) - len(code) - len(section)] if section else [0] if endings else []
    at += [head + len(icon)] if endings else []
    head = header.pack(build.MAGIC, build.FORMAT, header.size, len(image), 0, api, needs,
                             0, head if icon else 0, 0, 0, info["id"].encode(),
                             info["name"].encode(),
                             info["version"].encode(),
                             build.GROUPS.index(info.get("group", "none")),
                             header.size if names else 0, 0, *at)
    image[:header.size] = head
    struct.pack_into("<I", image, 12, zlib.crc32(image[build.CRC_END:]))
    return bytes(image)


class Publish(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.root = Path(self.dir.name)
        self.api = 3
        self.icon = fake_icon(2)
        self.built = []
        (self.root / "apps").mkdir()
        (self.root / "apps" / "README.md").write_text(README)
        (self.root / "brand" / "icons").mkdir(parents=True)
        (self.root / "brand" / "icons" / "shared.svg").write_text('<path d="M0 0"/>')
        shutil.copy(ROOT / "partitions.csv", self.root)
        self.app("snake", "1.0.0", group="games")
        self.app("fish", "2.1.0", names={"pl": "Wędkowanie"})

    def tearDown(self):
        self.dir.cleanup()

    def test_console_header_changes_only_its_two_apps(self):
        shared = self.root / "apps/common/console.h"
        shared.parent.mkdir()
        shared.write_text("/* first */")
        for name in ("sms", "pce"):
            self.app(name, "1.0.0")
            (self.root / "apps" / name / "app.c").write_text('#include "../common/console.h"')

        def digest(name):
            return publish.sources(self.root / "apps" / name, self.root)

        before = {name: digest(name) for name in ("sms", "pce", "snake")}
        shared.write_text("/* second */")
        self.assertEqual([name for name in before if before[name] != digest(name)], ["sms", "pce"])

    def test_an_app_tracks_only_its_own_component(self):
        apps = {"gameboy": "gb", "nes": "nes", "p8": "p8", "snes": "snes", "sms": "sms", "pce": "pce", "gba": "gba",
                "files": "pictures"}
        for ident in apps:
            self.app(ident, "1.0.0")

        def hashes():
            return {name: publish.sources(self.root / "apps" / name, self.root)
                    for name in (*apps, "snake")}

        before = hashes()
        for ident, core in apps.items():
            for path in (f"include/{core}/{core}.h", "src/cpu.c"):
                source = self.root / "components" / core / path
                source.parent.mkdir(parents=True, exist_ok=True)
                source.write_text("/* core */")
                after = hashes()
                self.assertEqual([app for app in before if before[app] != after[app]], [ident])
                before = after

        (self.root / "apps/p8/glow.p8").write_text("new cartridge")
        after = hashes()
        self.assertEqual([app for app in before if before[app] != after[app]], ["p8"])

    def app(self, ident, version, **more):
        folder = self.root / "apps" / ident
        (folder / "text").mkdir(parents=True, exist_ok=True)
        info = dict(id=ident, name=ident.title(), version=version, summary=f"All about {ident}",
                    icon="shared.svg", **more)
        (folder / "app.json").write_text(json.dumps(info, ensure_ascii=False), encoding="utf-8")
        (folder / "app.c").write_text(f"/* {ident} */\n")
        (folder / "text" / "en.json").write_text('{"title": "Hi"}')
        (folder / "test.c").write_text("/* test */\n")

    def version(self, ident, version):
        path = self.root / "apps" / ident / "app.json"
        info = json.loads(path.read_text(encoding="utf-8"))
        info["version"] = version
        path.write_text(json.dumps(info, ensure_ascii=False), encoding="utf-8")

    def make(self, folder, out):
        self.built.append(folder.name)
        (out / f"{folder.name}.app").write_bytes(fake_package(folder, self.api, self.icon))

    def publish(self):
        self.built = []
        return publish.publish(self.root, self.make)

    def size(self, ident):
        return len(fake_package(self.root / "apps" / ident, self.api))

    def index(self):
        return json.loads((self.root / publish.INDEX).read_text(encoding="utf-8"))

    def files(self):
        return {p.relative_to(self.root).as_posix(): p.read_bytes()
                for p in self.root.rglob("*") if p.is_file()}

    def check(self, tag=False):
        return publish.check(self.root, tag)

    def test_first_publish_writes_store_index_and_table(self):
        lines = self.publish()
        sizes = [len(fake_package(self.root / "apps" / i, 3)) for i in ("fish", "snake")]
        self.assertEqual(lines, [f"fish: new -> 2.1.0, interface 3, {sizes[0]} bytes",
                                 f"snake: new -> 1.0.0, interface 3, {sizes[1]} bytes"])
        index = self.index()
        self.assertEqual([a["id"] for a in index["apps"]], ["fish", "snake"])
        fish = index["apps"][0]
        self.assertEqual(list(fish), ["id", "name", "names", "summary", "group", "versions"])
        self.assertEqual(fish["names"], {"pl": "Wędkowanie"})
        self.assertEqual(index["apps"][1]["group"], "games")
        data = (self.root / "store" / "fish" / "2.1.0.app").read_bytes()
        self.assertEqual(fish["versions"], [{
            "version": "2.1.0", "api": 3, "needs": 1, "size": len(data),
            "sha256": publish.hashlib.sha256(data).hexdigest(), "file": "store/fish/2.1.0.app",
            "icon": [publish.base64.b64encode(fake_icon(2)).decode()],
            "sources": publish.sources(self.root / "apps" / "fish", self.root)}])
        self.assertIn("Wędkowanie", (self.root / publish.INDEX).read_text(encoding="utf-8"))
        self.assertIn("| `snake` | 1.0.0 | 3 | 0.1.0-alpha.3 |",
                      (self.root / "apps" / "README.md").read_text())
        self.assertEqual(self.check(tag=True), [])

    def shelves(self, featured, new, version="0.1.0-alpha.3"):
        (self.root / publish.SHELVES).write_text(json.dumps(
            {"featured": featured, "new": {"version": version, "apps": new}}))

    def test_categories_and_shelves_need_no_new_version(self):
        self.publish()
        fish, snake = self.index()["apps"]
        self.assertNotIn("category", fish)
        self.assertEqual(snake["category"], "games")  # From its group.
        self.assertNotIn("featured", self.index())

        packages = {k: v for k, v in self.files().items() if k.startswith("store/")}
        self.app("fish", "2.1.0", names={"pl": "Wędkowanie"}, category="daily")
        self.shelves(["snake", "fish"], ["fish"])
        self.assertEqual(len(self.check()), 2)  # The index has neither yet.
        self.assertIn("the category in sumios.json is not", " ".join(self.check()))
        self.assertIn("does not have the shelves", " ".join(self.check()))
        self.assertEqual(self.publish(), ["sumios.json has the categories and shelves of now"])
        self.assertEqual(self.built, [])
        index = self.index()
        self.assertEqual(list(index), ["format", "name", "featured", "new", "apps"])
        self.assertEqual(index["featured"], ["snake", "fish"])
        self.assertEqual(index["new"], {"version": "0.1.0-alpha.3", "apps": ["fish"]})
        self.assertEqual(index["apps"][0]["category"], "daily")
        self.assertEqual({k: v for k, v in self.files().items() if k.startswith("store/")}, packages)
        self.assertEqual(self.check(tag=True), [])
        self.assertEqual(self.publish(), [])

        # An app may be on a shelf from its first version on, and leaves it as easily.
        self.app("timer", "1.0.0", category="tools")
        self.shelves(["timer"], [])
        self.publish()
        self.assertEqual((self.index()["featured"], self.index()["new"]["apps"]), (["timer"], []))
        (self.root / publish.SHELVES).unlink()
        self.app("timer", "1.0.0")
        self.publish()
        self.assertNotIn("featured", self.index())
        self.assertNotIn("category", self.index()["apps"][2])
        self.assertEqual(self.check(tag=True), [])

    def test_bad_categories_and_shelves(self):
        self.publish()
        self.app("fish", "2.1.0", names={"pl": "Wędkowanie"}, category="fun")
        self.assertIn("fish: the category is one of games, ", " ".join(self.check()))
        with self.assertRaisesRegex(publish.Refused, "fish: the category is one of"):
            self.publish()
        self.app("fish", "2.1.0", names={"pl": "Wędkowanie"})
        for said, why in (((["snake", "snake"], []), "names an app twice in featured"),
                          (([], ["cow"]), "names cow, which is not published"),
                          (([], [], "ten"), "no version such as")):
            self.shelves(*said)
            with self.assertRaisesRegex(publish.Refused, why):
                self.publish()

    def test_every_app_of_the_project_has_its_shelf(self):
        of = {}
        for folder in publish.apps(ROOT):
            info = publish.read_json(folder / "app.json")
            of[info["id"]] = publish.category(info)
        self.assertEqual([i for i, shelf in of.items() if not shelf], [])
        self.assertEqual(set(of.values()), set(publish.CATEGORIES))  # And no shelf is empty.

    def test_the_backdrops_are_those_of_the_icons(self):
        """components/ui/src/skies.h is what skies.py makes of the colour icons."""
        run = subprocess.run([sys.executable, "-B", str(ROOT / "components/ui/icons/skies.py"), "--check"],
                             capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_every_app_of_the_project_has_its_pictures(self):
        """apps/showcase.json names the pictures of apps/<id> that the Portal's Store shows."""
        shown = publish.read_json(ROOT / "apps/showcase.json")
        languages = publish.read_json(ROOT / "components/portal/text/languages.json")
        apps = {publish.read_json(f / "app.json")["id"]: f for f in publish.apps(ROOT)}
        self.assertEqual(sorted(shown), sorted(apps))
        for ident, lists in shown.items():
            self.assertTrue(lists["en"], ident)
            for language, names in lists.items():
                if language == "game":  # What the pictures of an emulator show.
                    self.assertIsInstance(names, str)
                    continue
                self.assertIn(language, languages, ident)
                for name in names:
                    self.assertRegex(name, r"^(pictures/)?[a-z0-9-]+\.png$")
                    head = (apps[ident] / name).read_bytes()[:24]
                    self.assertEqual(head[:8] + head[16:], b"\x89PNG\r\n\x1a\n" + struct.pack(">II", 240, 135), name)

    def test_a_second_run_changes_nothing(self):
        self.publish()
        before = self.files()
        self.assertEqual(self.publish(), [])
        self.assertEqual(self.built, [])
        self.assertEqual(self.files(), before)

    def test_dev_builds_only_changed_apps_once(self):
        self.publish()
        folder = self.root / "apps" / "fish"
        original = (folder / "app.json").read_text()
        (folder / "app.c").write_text("/* changed */")
        (self.root / "apps/snake/test.c").write_text("/* only a test */")
        self.assertEqual(prepare_dev.prepare(self.root), ["fish"])
        self.assertEqual((folder / "app.json").read_text(), original.replace("2.1.0", "2.1.1"))
        self.publish()
        self.assertEqual(self.built, ["fish"])
        before = self.files()
        self.assertEqual(prepare_dev.prepare(self.root), [])
        self.assertEqual(self.files(), before)
        self.assertEqual(self.check(tag=True), [])

    def test_dev_new_app_manual_version_and_portal(self):
        self.publish()
        self.app("timer", "1.0.0")
        self.version("fish", "3.0.0")
        self.window("snake")
        self.assertEqual(prepare_dev.prepare(self.root), ["fish", "snake", "timer"])
        self.publish()
        for name in ("timer/1.0.0.app", "fish/3.0.0.app", "snake/1.0.1.app", "snake/1.0.1.portal"):
            self.assertTrue((self.root / "store" / name).is_file())
        self.assertEqual(self.check(tag=True), [])

    def test_dev_shared_inputs_and_refusals(self):
        self.publish()
        (self.root / "brand/icons/shared.svg").write_text("<svg/>")
        self.version("snake", "0.9.9")
        before = self.files()
        with self.assertRaisesRegex(publish.Refused, "lower than"):
            prepare_dev.prepare(self.root)
        self.assertEqual(self.files(), before)
        self.version("snake", "1.0.0")
        self.assertEqual(prepare_dev.prepare(self.root), ["fish", "snake"])
        self.publish()
        self.assertEqual(self.built, ["fish", "snake"])
        self.assertEqual(self.check(tag=True), [])

    def test_dev_does_not_promote_a_prerelease_to_stable(self):
        for old, new in (("1.2.9", "1.2.10"), ("1.0.0-beta", "1.0.0-beta.1"),
                         ("1.0.0-rc.9", "1.0.0-rc.10"), ("1.0.0-1", "1.0.0-2")):
            self.assertEqual(prepare_dev.next_version(old), new)
            self.assertGreater(publish.compare(new, old), 0)

    def test_changed_sources_need_a_higher_version(self):
        self.publish()
        (self.root / "apps" / "snake" / "app.c").write_text("/* faster */\n")
        before = self.files()
        with self.assertRaisesRegex(publish.Refused, "snake: its sources changed since 1.0.0"):
            self.publish()
        self.assertEqual(self.files(), before)
        self.assertEqual(self.check(), ["snake: its sources changed since 1.0.0 was published, "
                                        "so the version goes up"])
        self.version("snake", "1.0.1")
        self.assertEqual(self.check(), [])
        self.assertEqual(self.check(tag=True), ["snake 1.0.1 is not published"])

    def test_what_counts_as_sources(self):
        folder = self.root / "apps" / "fish"
        hashes = [publish.sources(folder, self.root)]

        def changed(change):
            change()
            hashes.append(publish.sources(folder, self.root))
            return hashes[-1] != hashes[-2]

        self.assertFalse(changed(lambda: (folder / "test.c").write_text("/* more */\n")))
        self.assertFalse(changed(lambda: (folder / "pictures").mkdir()))
        self.assertFalse(changed(lambda: self.version("fish", "9.0.0")))
        info = (folder / "app.json").read_text(encoding="utf-8")
        self.assertFalse(changed(lambda: (folder / "app.json").write_text(
            json.dumps(json.loads(info), indent=4, ensure_ascii=False), encoding="utf-8")))
        self.assertTrue(changed(lambda: (folder / "fish.h").write_text("#pragma once\n")))
        self.assertTrue(changed(lambda: (folder / "text" / "pl.json").write_text("{}")))
        self.assertTrue(changed(lambda: (folder / "stations.m3u").write_text("#EXTM3U")))
        self.assertTrue(changed(lambda: (folder / "stations.m3u").write_text("http://radio.example/")))
        self.assertTrue(changed(lambda: (self.root / "brand" / "icons" / "shared.svg")
                                .write_text('<path d="M1 1"/>')))
        self.assertTrue(changed(lambda: (folder / "shared.svg").write_text('<path d="M2 2"/>')))
        self.assertTrue(changed(lambda: (folder / "app.json").write_text(
            info.replace("All about", "Everything about"), encoding="utf-8")))
        shutil.copy(ROOT / "apps" / "fishing" / "cover.png", folder)
        self.assertFalse(changed(lambda: None))
        info = json.loads((folder / "app.json").read_text(encoding="utf-8"))
        self.assertTrue(changed(lambda: (folder / "app.json").write_text(
            json.dumps(dict(info, cover="cover.png")), encoding="utf-8")))
        self.assertTrue(changed(lambda: (folder / "cover.png").write_bytes(
            (ROOT / "apps" / "snake" / "cover.png").read_bytes())))
        (folder / "portal").mkdir()
        self.assertFalse(changed(lambda: (folder / "portal" / ".DS_Store").write_text("x")))
        self.assertTrue(changed(lambda: (folder / "portal" / "app.js").write_text("1\n")))
        self.assertTrue(changed(lambda: (folder / "portal" / "app.js").write_text("2\n")))

    def window(self, ident, **more):
        """A Portal window for the app: its portal/ folder and its "portal" key."""
        folder = self.root / "apps" / ident
        (folder / "portal").mkdir(exist_ok=True)
        (folder / "portal" / "index.html").write_text("<!doctype html><script src=app.js></script>")
        (folder / "portal" / "app.js").write_text("sumi.ready()\n")
        path = folder / "app.json"
        info = json.loads(path.read_text(encoding="utf-8"))
        info["portal"] = dict({"service": ["list"]}, **more)
        path.write_text(json.dumps(info, ensure_ascii=False), encoding="utf-8")

    def test_a_portal_window_is_published_next_to_its_package(self):
        self.publish()
        before = (self.root / publish.INDEX).read_bytes()
        self.window("snake")
        self.assertEqual(self.check(), ["snake: its sources changed since 1.0.0 was published, "
                                        "so the version goes up"])
        self.version("snake", "1.1.0")
        self.publish()
        data = (self.root / "store" / "snake" / "1.1.0.portal").read_bytes()
        self.assertEqual(data, publish.extension.pack(self.root / "apps" / "snake"))
        snake = self.index()["apps"][1]["versions"][0]
        self.assertEqual(snake["portal"], {"file": "store/snake/1.1.0.portal", "size": len(data),
                                           "sha256": publish.hashlib.sha256(data).hexdigest()})
        self.assertEqual(list(snake)[-1], "portal")
        fish = self.index()["apps"][0]["versions"][0]
        self.assertNotIn("portal", fish)
        self.assertIn(b'"fish"', before)
        self.assertEqual(self.check(tag=True), [])
        sys.path.insert(0, str(ROOT / "tools" / "release"))
        import apps_list
        with patch.object(apps_list, "API_MIN", 3):  # The interface of these apps.
            entries = apps_list.from_index(self.root / publish.INDEX, self.root)
        self.assertIn(("portal", "snake", "1.1.0", len(data),
                       publish.hashlib.sha256(data).hexdigest()), entries)
        self.assertEqual([e[0] for e in entries].count("portal"), 1)

    def test_a_published_portal_window_never_changes(self):
        self.window("snake")
        self.publish()
        window = self.root / "store" / "snake" / "1.0.0.portal"
        (self.root / "apps" / "snake" / "portal" / "app.js").write_text("sumi.account()\n")
        window.write_bytes(publish.extension.pack(self.root / "apps" / "snake"))
        failed = self.check()
        self.assertEqual(len(failed), 1, failed)
        self.assertIn("is not the one that was published", failed[0])
        window.write_bytes(b"SUPX" + bytes(60))
        self.assertIn("no header of extension format 1", self.check()[0])
        window.unlink()
        self.assertEqual(self.check(), ["store/snake/1.0.0.portal is missing"])

    def test_a_stray_portal_window_is_refused(self):
        self.publish()
        (self.root / "store" / "fish" / "2.1.0.portal").write_bytes(b"x")
        self.assertEqual(self.check(), ["store/ has files the index does not name: "
                                        "store/fish/2.1.0.portal"])

    def test_a_broken_portal_window_publishes_nothing(self):
        self.window("snake", service=["save"])
        with self.assertRaisesRegex(publish.Refused, "snake: its Portal window: only the Portal "
                                                     "makes the calls save"):
            self.publish()
        self.assertFalse((self.root / "store").exists())

    def test_packages_with_and_without_a_cover_are_read(self):
        folder = self.root / "apps" / "fish"
        data = bytearray(fake_package(folder, 3))
        self.assertEqual(publish.package(bytes(data), "it")["id"], "fish")
        # One from before covers: the same header without its last field.
        older = data[:build.NAMED.size] + data[build.HEADER.size:]
        struct.pack_into("<HI", older, 6, build.NAMED.size, len(older))
        # The icon, the code and the names move up with what follows the header.
        for field in (24, 28, build.NAMED.size - 4):
            at = struct.unpack_from("<I", older, field)[0]
            struct.pack_into("<I", older, field, at - 4 if at else 0)
        struct.pack_into("<I", older, 12, zlib.crc32(older[build.CRC_END:]))
        self.assertEqual(publish.package(bytes(older), "it")["icon"], fake_icon(2))
        # A cover has to lie before the code.
        struct.pack_into("<I", data, build.HEADER.size - 4, build.HEADER.size)
        struct.pack_into("<I", data, 12, zlib.crc32(data[build.CRC_END:]))
        with self.assertRaisesRegex(publish.Refused, "it has a cover outside its place"):
            publish.package(bytes(data), "it")

    def test_web_access_in_the_index(self):
        self.app("fish", "1.0.0", network={"web": True})
        self.publish()
        versions = {a["id"]: a["versions"][0] for a in self.index()["apps"]}
        self.assertEqual(versions["fish"]["network"], {"web": True})
        self.assertEqual(self.check(), [])

    def test_hosts_and_fields_are_in_the_index(self):
        network = {"hosts": ["api.example.com", "{server}"], "account": "server token* all!",
                   "auth": {"header": "X-Key", "value": "{token}", "hosts": ["{server}"]}}
        self.app("fish", "2.2.0", network=network)
        self.app("snail", "1.0.0", network={"hosts": ["a.example.com"]})
        self.publish()
        versions = {a["id"]: a["versions"][0] for a in self.index()["apps"]}
        self.assertEqual(versions["fish"]["network"], {"hosts": ["api.example.com", "{server}"],
                                                       "account": "server token* all!"})
        self.assertEqual(versions["snail"]["network"], {"hosts": ["a.example.com"]})
        self.assertNotIn("network", versions["snake"])
        self.assertEqual(self.check(), [])
        # The index and the package have to say the same.
        path = self.root / "sumios.json"
        good = path.read_text(encoding="utf-8")
        for old, new in (("api.example.com", "api.example.org"), ("token*", "token"),
                         ('"a.example.com"', '"a.example.com", "b.example.com"')):
            self.assertIn(old, good)
            path.write_text(good.replace(old, new, 1), encoding="utf-8")
            self.assertIn("is not what", self.check()[0])
        wrong = json.loads(good)
        next(a for a in wrong["apps"] if a["id"] == "snail")["versions"][0].pop("network")
        path.write_text(publish.text(wrong), encoding="utf-8")
        self.assertIn("is not what", self.check()[0])

    def test_a_package_that_opens_files(self):
        """Its header is longer, and it may have a network section or a 0 in that field."""
        self.app("fish", "2.2.0", opens=["txt"])
        self.app("snail", "1.0.0", opens=["txt"], network={"hosts": ["a.example.com"]})
        self.publish()
        versions = {a["id"]: a["versions"][-1] for a in self.index()["apps"]}
        self.assertNotIn("network", versions["fish"])
        self.assertEqual(versions["snail"]["network"], {"hosts": ["a.example.com"]})
        self.assertEqual(self.check(), [])

    def test_a_network_section_no_device_can_use_is_refused(self):
        self.app("fish", "2.2.0", network={"hosts": ["a.example.com"], "account": "user token*"})
        data = fake_package(self.root / "apps" / "fish", 3)
        self.assertEqual(publish.package(data, "it")["network"],
                         {"hosts": ["a.example.com"], "account": "user token*"})
        def broken(change):
            image = bytearray(data)
            change(image)
            struct.pack_into("<I", image, 12, zlib.crc32(image[build.CRC_END:]))
            with self.assertRaises(publish.Refused) as why:
                publish.package(bytes(image), "it")
            return str(why.exception)
        at = data.index(b"fuser\0")
        field = build.WIDER.size - 4
        broken(lambda b: b.__setitem__(slice(at, at + 5), b"fUser"))
        broken(lambda b: b.__setitem__(slice(at + 6, at + 13), b"ftoken\0"))
        broken(lambda b: struct.pack_into("<I", b, field, 4))
        broken(lambda b: struct.pack_into("<I", b, field, len(b) + 9))
        long = ".".join(["a" * 60] * 4) + ".example"  # 251, and 257 with the port.
        self.app("fish", "2.2.0", network={"hosts": [long + ":65535"]})
        data = fake_package(self.root / "apps" / "fish", 3)
        self.assertIn("takes 255", broken(lambda b: None))

    def test_a_lower_or_broken_version_is_refused(self):
        self.publish()
        self.version("snake", "0.9.0")
        with self.assertRaisesRegex(publish.Refused, "0.9.0 is lower than the published 1.0.0"):
            self.publish()
        self.version("snake", "1.0.0-rc.1")
        with self.assertRaisesRegex(publish.Refused, "lower than the published 1.0.0"):
            self.publish()
        self.version("snake", "1.1")
        self.assertIn("snake: '1.1' is not a version", self.check()[0])

    def test_a_new_version_replaces_the_one_for_its_interface(self):
        self.publish()
        self.version("snake", "1.1.0")
        self.assertEqual(self.publish(),
                         [f"snake: 1.0.0 -> 1.1.0, interface 3, {self.size('snake')} bytes",
                          "store/snake/1.0.0.app is left out: a newer version has its interface"])
        self.assertEqual(self.built, ["snake"])
        self.assertEqual([v["version"] for v in self.index()["apps"][1]["versions"]], ["1.1.0"])
        self.assertFalse((self.root / "store" / "snake" / "1.0.0.app").exists())
        self.assertEqual(self.check(tag=True), [])

    def test_a_longer_sdk_keeps_the_previous_compatible_package(self):
        self.publish()
        def longer(folder, out):
            (out / f"{folder.name}.app").write_bytes(fake_package(folder, self.api, self.icon, 3))
        for version in ("1.1.0", "1.2.0"):
            self.version("snake", version)
            publish.publish(self.root, longer)
        versions = self.index()["apps"][1]["versions"]
        self.assertEqual([(v["version"], v["needs"]) for v in versions], [("1.2.0", 3), ("1.0.0", 1)])
        self.assertEqual(self.check(tag=True), [])

    def test_since_tracks_the_service_table_within_one_interface(self):
        for slots, release in ((0, 7), (140, 7), (141, 9), (142, 9), (143, 10), (150, 10), (151, 12), (152, 12)):
            with self.subTest(slots=slots):
                self.assertEqual(publish.since(4, slots), f"0.1.0-alpha.{release}")
        self.assertEqual(publish.SINCE[build.API][-1][0], len(build.EXPORTS))

    def test_every_package_has_its_own_first_release_in_both_lists(self):
        def make(folder, out):
            image = fake_package(folder, 4, needs=slots)
            (out / f"{folder.name}.app").write_bytes(image)

        for slots, version in ((140, "1.0.0"), (142, "1.1.0"), (150, "1.2.0")):
            self.version("snake", version)
            publish.publish(self.root, make)
        table = (self.root / "apps" / "README.md").read_text()
        listing = [line.split() for line in publish.listing(self.root) if line.startswith("snake ")]
        self.assertEqual(len(listing), 3)
        for row, (version, release) in zip(listing, (("1.2.0", 10), ("1.1.0", 9), ("1.0.0", 7))):
            self.assertIn(f"| `snake` | {version} | 4 | 0.1.0-alpha.{release} |", table)
            self.assertEqual(row[:4], ["snake", version, "4", f"0.1.0-alpha.{release}"])

    def test_unknown_service_count_is_refused_before_writing_packages(self):
        def make(folder, out):
            image = fake_package(folder, build.API, needs=len(build.EXPORTS) + 1)
            (out / f"{folder.name}.app").write_bytes(image)

        before = self.files()
        with self.assertRaisesRegex(publish.Refused, "no release in SINCE"):
            publish.publish(self.root, make)
        self.assertEqual(self.files(), before)

    def test_a_new_interface_keeps_the_old_package(self):
        self.api = 2
        self.publish()
        self.api = 3
        self.version("snake", "1.1.0")
        self.publish()
        versions = self.index()["apps"][1]["versions"]
        self.assertEqual([(v["version"], v["api"]) for v in versions], [("1.1.0", 3), ("1.0.0", 2)])
        self.assertTrue((self.root / "store" / "snake" / "1.0.0.app").exists())
        table = (self.root / "apps" / "README.md").read_text()
        self.assertIn("| `snake` | 1.0.0 | 2 | 0.1.0-alpha.2 |", table)

    def test_an_interface_without_its_first_sumios_is_refused(self):
        self.api = 9
        with self.assertRaisesRegex(publish.Refused, "interface 9 is not in SINCE"):
            self.publish()
        self.assertFalse((self.root / "store").exists())

    def test_a_name_comes_from_the_newest_package(self):
        self.publish()
        path = self.root / "apps" / "fish" / "app.json"
        path.write_text(path.read_text(encoding="utf-8").replace('"Fish"', '"Pond"')
                        .replace("2.1.0", "2.2.0"), encoding="utf-8")
        self.publish()
        self.assertEqual(self.index()["apps"][0]["name"], "Pond")

    def test_the_summary_has_a_limit(self):
        path = self.root / "apps" / "fish" / "app.json"
        path.write_text(path.read_text(encoding="utf-8").replace("All about fish", "x" * 128),
                        encoding="utf-8")
        with self.assertRaisesRegex(publish.Refused, "more than 127 bytes"):
            self.publish()
        self.assertEqual(self.built, [])
        self.assertFalse((self.root / "store").exists())

    def test_the_author_is_in_the_index_only_when_an_app_has_one(self):
        longest = "Ż" * 15 + "y"
        self.app("snake", "1.0.0", author="KikyTokamuro")
        self.app("tiles", "1.0.0", author=longest)
        self.publish()
        fish, snake, tiles = self.index()["apps"]
        self.assertNotIn("author", fish)
        self.assertEqual(list(snake), ["id", "name", "names", "summary", "author", "group", "versions"])
        self.assertEqual((snake["author"], tiles["author"]), ("KikyTokamuro", longest))
        self.assertEqual(self.check(tag=True), [])

        path = self.root / publish.INDEX
        good = path.read_text(encoding="utf-8")
        for bad in (good.replace("KikyTokamuro", "Somebody"),
                    good.replace('      "author": "KikyTokamuro",\n', "")):
            path.write_text(bad, encoding="utf-8")
            self.assertEqual(self.check(), ["snake: the author in sumios.json is not the one in app.json"])
        path.write_text(good, encoding="utf-8")

        # It is part of the sources, so a change goes out with a higher version.
        self.app("snake", "1.0.0")
        self.assertIn("so the version goes up", self.check()[0])
        self.app("snake", "1.0.1")
        self.publish()
        self.assertNotIn("author", self.index()["apps"][1])

    def test_an_author_that_nobody_can_be_is_refused(self):
        for author, why in (("", "1 to 31 bytes"), ("  ", "1 to 31 bytes"), ("x" * 32, "1 to 31 bytes"),
                            ("数", "characters the fonts do not have"), (None, "a text in quotes"),
                            (["Ola"], "a text in quotes"), ("Official", "pass for the project"),
                            (" oFFicial ", "pass for the project"), ("OFICJALNA", "pass for the project"),
                            ("официальное", "pass for the project"), ("sumios", "pass for the project"),
                            ("arkazzae ", "pass for the project")):
            with self.subTest(author):
                self.app("fish", "2.1.0", author=author)
                self.assertRegex(self.check()[0], f"^fish: .*{why}")
                with self.assertRaisesRegex(publish.Refused, why):
                    self.publish()
                self.assertEqual(self.built, [])
        self.assertFalse((self.root / "store").exists())

    def test_icons_travel_in_pieces_a_device_reads_whole(self):
        self.icon = fake_icon(150)
        self.publish()
        pieces = self.index()["apps"][0]["versions"][0]["icon"]
        self.assertEqual([len(p) for p in pieces], [252, 160])  # 307 bytes
        self.assertEqual(b"".join(publish.base64.b64decode(p) for p in pieces), self.icon)
        self.assertEqual(self.check(), [])

    def test_no_icon_is_an_empty_list(self):
        self.icon = b""
        self.publish()
        self.assertEqual(self.index()["apps"][0]["versions"][0]["icon"], [])

    def test_an_icon_too_large_or_broken_is_refused(self):
        self.icon = fake_icon(300)
        with self.assertRaisesRegex(publish.Refused, "an icon of 609 bytes, the most is 512"):
            self.publish()
        self.icon = fake_icon(2)[:-1]
        with self.assertRaisesRegex(publish.Refused, "has a broken icon"):
            self.publish()
        self.assertFalse((self.root / "store").exists())

    def test_a_failed_build_publishes_nothing(self):
        def broken(folder, out):
            if folder.name == "snake":
                raise build.Refused("there is no code")
            self.make(folder, out)

        with self.assertRaisesRegex(publish.Refused, "snake: there is no code"):
            publish.publish(self.root, broken)
        self.assertFalse((self.root / "store").exists())
        self.assertFalse((self.root / publish.INDEX).exists())

    def test_the_check_finds_every_difference(self):
        self.publish()
        path = self.root / publish.INDEX
        good = path.read_text(encoding="utf-8")
        package = self.root / "store" / "snake" / "1.0.0.app"
        data = package.read_bytes()

        def fails(why):
            failed = self.check()
            self.assertEqual(len(failed), 1, failed)
            self.assertIn(why, failed[0])

        size = f'"size": {len(data)}'
        path.write_text(good.replace(size, size + "0"), encoding="utf-8")
        fails(f"{publish.INDEX} is not what")
        path.write_text(good.replace("\n", "\r\n"), encoding="utf-8")
        fails(f"{publish.INDEX} is not what")
        path.write_text(good, encoding="utf-8")
        package.write_bytes(data[:-1] + b"!")
        fails("does not match the size or the checksum")
        package.write_bytes(b"CAPP")
        fails("too short")
        package.unlink()
        fails("store/snake/1.0.0.app is missing")
        package.write_bytes(data)
        (self.root / "store" / "snake" / "0.1.0.app").write_bytes(data)
        fails("store/ has files the index does not name: store/snake/0.1.0.app")
        (self.root / "store" / "snake" / "0.1.0.app").unlink()
        path.write_text(good.replace("All about snake", "Snakes"), encoding="utf-8")
        fails("snake: the summary in")
        path.write_text(good, encoding="utf-8")
        readme = self.root / "apps" / "README.md"
        readme.write_text(readme.read_text().replace("1.0.0 | 3", "1.0.0 | 2"))
        fails("the table in apps/README.md")
        readme.write_text(README)
        fails("the table in apps/README.md")

    def test_a_published_package_never_changes(self):
        self.publish()
        (self.root / "apps" / "snake" / "app.c").write_text("/* another snake */\n")
        package = self.root / "store" / "snake" / "1.0.0.app"
        package.write_bytes(fake_package(self.root / "apps" / "snake", self.api))
        failed = self.check()
        self.assertEqual(len(failed), 1, failed)
        self.assertIn("is not the snake 1.0.0 that was published", failed[0])
        with self.assertRaisesRegex(publish.Refused, "a published version never changes"):
            self.publish()

    def test_catalog_checks_do_not_require_build_tools_or_ci_files(self):
        with patch.object(build, "run", side_effect=AssertionError):
            self.assertEqual(self.check(), [])

    def test_an_index_with_a_package_somewhere_else_is_refused(self):
        self.publish()
        path = self.root / publish.INDEX
        path.write_text(path.read_text(encoding="utf-8").replace(
            '"store/snake/1.0.0.app"', '"https://example.com/snake.app"'), encoding="utf-8")
        self.assertIn("has to be in store/snake/1.0.0.app", self.check()[0])

    def test_no_store_and_no_index_is_nothing_published(self):
        self.assertEqual(self.check(), [])
        self.assertEqual(self.check(tag=True), ["fish 2.1.0 is not published",
                                                "snake 1.0.0 is not published"])
        self.assertEqual(publish.listing(self.root)[0], "Devices read https://raw."
                         f"githubusercontent.com/{publish.REPOSITORY}/HEAD/{publish.INDEX}")
        self.assertEqual(publish.listing(self.root)[2:], ["fish 2.1.0 waits to be published",
                                                         "snake 1.0.0 waits to be published"])

    def test_optional_packages_stay_in_the_index_only(self):
        self.publish()
        out = self.root / "build"
        chosen = self.root / "apps/preinstalled.txt"
        chosen.write_text("snake\n")
        self.assertEqual(len(publish.image(self.root, out, tag=True)), 2)
        snake = (self.root / "store/snake/1.0.0.app").read_bytes()
        raw = (out / "apps.bin").read_bytes()
        self.assertEqual(raw, snake.ljust(len(raw), b"\xff"))
        fish = (self.root / "store/fish/2.1.0.app").read_bytes()
        with zipfile.ZipFile(out / "optional-sd.zip") as archive:
            name = f"apps/sumi-fish-{zlib.crc32(fish[16:]):08x}.app"
            self.assertEqual(archive.namelist(), [name])
            self.assertEqual(archive.read(name), fish)
        for bad in ("", "snake missing", "snake snake"):
            chosen.write_text(bad)
            with self.assertRaises(build.Refused):
                publish.image(self.root, out, tag=True)

    def test_published_image_needs_no_previous_build(self):
        self.publish()
        out = self.root / "build" / "apps"
        (self.root / "apps/preinstalled.txt").write_text("fish\nsnake\n")
        self.assertEqual(publish.image(self.root, out, tag=True),
                         ["fish 2.1.0 from store/", "snake 1.0.0 from store/"])
        self.assertTrue((out / "apps.bin").is_file())

    def test_the_image_takes_published_packages_from_the_store(self):
        self.publish()
        out = self.root / "build"
        out.mkdir()
        self.version("snake", "1.1.0")
        self.make(self.root / "apps" / "snake", out)
        (self.root / "apps/preinstalled.txt").write_text("fish\nsnake\n")
        self.assertEqual(publish.image(self.root, out, tag=False),
                         ["fish 2.1.0 from store/", "snake 1.1.0 built now, not published"])
        image = (out / "apps.bin").read_bytes()
        fish = (self.root / "store" / "fish" / "2.1.0.app").read_bytes()
        self.assertEqual(image[:len(fish)], fish)
        snake = (out / "snake.app").read_bytes()
        self.assertEqual(image[build.PAGE:build.PAGE + len(snake)], snake)
        with self.assertRaisesRegex(publish.Refused, "snake 1.1.0 is not published"):
            publish.image(self.root, out, tag=True)
        self.version("snake", "1.2.0")
        with self.assertRaisesRegex(publish.Refused, "is not 1.2.0: build it again"):
            publish.image(self.root, out, tag=False)

    def test_versions_are_ordered_as_on_the_device(self):
        order = ["0.9.9", "1.0.0-alpha.1", "1.0.0-alpha.2", "1.0.0-alpha.10", "1.0.0-beta.1",
                 "1.0.0-rc.1",
                 "1.0.0", "1.0.1", "1.2.0", "1.10.0", "10.0.0"]
        for i, a in enumerate(order):
            for j, b in enumerate(order):
                self.assertEqual(publish.compare(a, b), (i > j) - (i < j), (a, b))

    def test_publishing_checks_the_actual_compiler_and_binutils(self):
        gcc = f"xtensa-esp-elf-gcc (crosstool-NG {publish.TOOLCHAIN}) 15.2.0\n"
        dump = f"GNU objdump (crosstool-NG {publish.TOOLCHAIN}) 2.45\n"
        with patch.object(build, "run", side_effect=[gcc, dump]) as run:
            publish.check_toolchain()
            self.assertEqual([call.args[0] for call in run.call_args_list],
                             [[build.CC, "--version"], [build.OBJDUMP, "--version"]])
        for versions in (["gcc 15.2.0"], [gcc, "GNU objdump (crosstool-NG other) 2.45"]):
            with patch.object(build, "run", side_effect=versions), self.assertRaisesRegex(
                    publish.Refused, "expected xtensa"):
                publish.check_toolchain()
        with patch.object(build, "run", side_effect=FileNotFoundError), self.assertRaisesRegex(
                publish.Refused, "on PATH"):
            publish.check_toolchain()

    def test_the_repository_passes_the_check(self):
        self.assertEqual(publish.check(ROOT, tag=False), [])

    def test_the_command_runs_in_the_c_locale(self):
        done = subprocess.run([sys.executable, str(ROOT / "tools" / "apps" / "publish.py"),
                               "--check"], env={"LC_ALL": "C", "PATH": "/usr/bin:/bin"},
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        self.assertEqual((done.returncode, done.stdout), (0, ""))


class Cover(unittest.TestCase):
    """The bytes of a cover, which sdk/package.h describes, and what is refused."""

    def png(self, width, height, rows, colour=2, palette=b""):
        """A PNG file of 8-bit RGB pixels, or of palette indexes with colour 3."""
        def chunk(kind, body):
            return (struct.pack(">I", len(body)) + kind + body +
                    struct.pack(">I", zlib.crc32(kind + body)))
        raw = b"".join(b"\0" + bytes(v for p in row for v in (p if colour == 2 else (p,)))
                       for row in rows)
        head = struct.pack(">IIBBBBB", width, height, 8, colour, 0, 0, 0)
        more = chunk(b"PLTE", palette) if palette else b""
        return (cover.SIGNATURE + chunk(b"IHDR", head) + more + chunk(b"IDAT", zlib.compress(raw))
                + chunk(b"IEND", b""))

    def test_the_layout(self):
        # Left half red, right half blue, the top row green.
        rows = [[(0, 255, 0)] * 240] + [[(255, 0, 0)] * 120 + [(0, 0, 255)] * 120] * 134
        data = cover.blob(self.png(240, 135, rows))
        self.assertEqual(len(data), cover.BYTES)
        self.assertEqual(cover.BYTES, 19880)
        palette = struct.unpack_from("<16H", data)
        self.assertEqual(palette[:3], (0x001F, 0x07E0, 0xF800))
        self.assertEqual(palette[3:], (0,) * 13)
        picture = data[32:32 + 120 * 135]
        self.assertEqual(picture[:120], bytes([0x11]) * 120)
        self.assertEqual(picture[120:240], bytes([0x22]) * 60 + bytes([0x00]) * 60)
        small = struct.unpack_from(f"<{57 * 32}H", data, 32 + 120 * 135)
        # Column 28 covers 4.21 pixels from 117.9 on, half red and half blue.
        self.assertEqual(small[57 + 28], cover.rgb565(128, 0, 128))
        self.assertEqual(small[57], 0xF800)
        self.assertEqual(small[57 + 56], 0x001F)
        # The first row covers 135 / 32 rows of the picture, one of them green.
        self.assertEqual(small[0], cover.rgb565(195, 60, 0))

    def test_the_covers_of_the_games(self):
        for game in ("fishing", "snake", "gameboy", "nes", "p8", "snes", "sms", "pce", "gba"):
            png = (ROOT / "apps" / game / "cover.png").read_bytes()
            self.assertEqual(len(cover.blob(png)), cover.BYTES)
            self.assertEqual(cover.blob(png), cover.blob(png))

    def test_a_palette_and_rgb_give_the_same_bytes(self):
        colours = [(10 * i, 255 - 10 * i, 3 * i) for i in range(16)]
        indexes = [[(x // 15 + y) % 16 for x in range(240)] for y in range(135)]
        palette = b"".join(bytes(c) for c in reversed(colours))
        by_palette = self.png(240, 135, [[15 - i for i in row] for row in indexes], 3, palette)
        by_rgb = self.png(240, 135, [[colours[i] for i in row] for row in indexes])
        self.assertEqual(cover.blob(by_palette), cover.blob(by_rgb))

    def test_what_is_refused(self):
        def refused(data, why):
            with self.assertRaisesRegex(cover.Refused, why):
                cover.blob(data)
        refused(b"GIF89a", "it is not a PNG file")
        refused(self.png(240, 134, [[(0, 0, 0)] * 240] * 134), "it is 240 x 134 pixels")
        sixteen = [[(x * 8, 0, 0) for x in range(16) for _ in range(15)]] * 135
        self.assertEqual(len(cover.blob(self.png(240, 135, sixteen))), cover.BYTES)
        many = [[(min(x // 14, 16) * 8, 0, 0) for x in range(240)]] * 135
        refused(self.png(240, 135, many), "it has 17 colours on the screen, a cover has at most 16")


if __name__ == "__main__":
    unittest.main()
