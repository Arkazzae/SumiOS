#!/usr/bin/env python3
"""Tests of tools/apps/network.py, which packs the hosts and the account of app.json, and of the
reader on the device's side, targets/s3/svc/rules.c, on the same sections. Needs a C compiler."""

import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "apps"))
import network  # noqa: E402

READER = r"""
#include <stdio.h>
#include "%s"
/* Prints the size of each section, 0 for a broken one. */
int main(int n, char **files)
{
    for (int i = 1; i < n; ++i) {
        char bytes[8192];
        FILE *f = fopen(files[i], "rb");
        size_t size = fread(bytes, 1, sizeof bytes, f);
        fclose(f);
        printf("%%zu\n", rules_section(bytes, size));
    }
}
""" % (ROOT / "targets" / "s3" / "svc" / "rules.c")

FULL = {"hosts": ["api.example.com", "books.example.com:8443", "{server}"],
        "account": "server user? token*",
        "auth": {"header": "Authorization", "value": "Bearer {token}",
                 "hosts": ["api.example.com", "{server}"]}}
GOOD = [
    FULL,
    {"hosts": ["a.example"]},
    {"hosts": ["nas"]},
    {"hosts": ["xn--bcher-kva.example", "a-b.example:1", "a.example:65535"]},
    {"hosts": ["a.example"] + [f"{'h' * 63}.{'g' * 63}.{'f' * 63}.x{i}{'e' * 50}" for i in range(7)]},
    {"hosts": ["a.example"], "account": "a b c d e f g h"},
    {"hosts": ["a.example"], "account": "password token? all!"},
    {"hosts": ["a.example"], "account": "key*?", "auth": {"header": "X-Api-Key", "value": "{key}"}},
    {"hosts": ["a.example"], "account": "user password",
     "auth": {"header": "Authorization", "value": "Basic {user,password:basic}"}},
    {"hosts": ["a.example"], "account": "key*",
     "auth": {"header": "X", "value": "{key}" + "x" * (network.AUTH_TEXT - 8)}},
]

WEB = [{"web": True}, {"web": True, "send": True}]


def auth(**change):
    return dict(FULL, auth=dict(FULL["auth"], **change))


BAD = {
    "has to be an object in": ["a.example"],
    "unknown keys: host": {"hosts": ["a.example"], "host": "b"},
    "\"hosts\" is a list of at least one host": {},
    "\"hosts\" is a list of at least": {"hosts": "a.example"},
    "\"hosts\" is a list of at least one": {"hosts": []},
    "list of texts": {"hosts": [1]},
    "has 9 hosts": {"hosts": [f"a{i}.example" for i in range(9)]},
    "has a host twice": {"hosts": ["a.example", "a.example"]},
    "needs a field \"server\"": {"hosts": ["{server}"]},
    "cannot be a secret or a yes": {"hosts": ["{key}"], "account": "key*"},
    "cannot be a secret or": {"hosts": ["{all}"], "account": "all!"},
    "\"account\" is a field list": {"hosts": ["a.example"], "account": ["user"]},
    "\"User\" is not a field": {"hosts": ["a.example"], "account": "User"},
    "\"\" is not a field": {"hosts": ["a.example"], "account": "user  key"},
    "\"a\\?!\" is not a field": {"hosts": ["a.example"], "account": "a?!"},
    "cannot be called \"keep\"": {"hosts": ["a.example"], "account": "keep"},
    "\"user\" is there twice": {"hosts": ["a.example"], "account": "user user?"},
    "always a secret": {"hosts": ["a.example"], "account": "token!"},
    "has 9 fields": {"hosts": ["a.example"], "account": "a b c d e f g h i"},
    "\"auth\" has to be an object": dict(FULL, auth="Bearer"),
    "\"auth\" has unknown keys: name": auth(name="x"),
    "is the name of a header": auth(header="X Key"),
    "is the name of a": auth(header=None),
    "cannot set the header Cookie": auth(header="Cookie"),
    "cannot set the header Proxy-X": auth(header="Proxy-X"),
    "is a text such as \"Bearer": auth(value="Bearer {token}\r\nX: y"),
    "is a text such as": auth(value=" {token}"),
    "needs fields as": auth(value="Bearer abc"),
    "needs fields": auth(value="Bearer {token"),
    "needs fields as {token} or": auth(value="Basic {user,token}"),
    "uses the field \"key\"": auth(value="{key}"),
    "takes 193 bytes": auth(header="X", value="{token}" + "x" * 183),
    "\"hosts\" of \"auth\" is a list": auth(hosts=[]),
    "names the host \"c.example\"": auth(hosts=["c.example"]),
}
HOSTS = ["https://a.example", "a.example/x", "*.example", "A.example", "a..example", ".example",
         "a.example.", "-a.example", "a-.example", "10.0.0.1", "0x7f000001", "a.1", "[::1]", "a:0",
         "a:65536", "a:080", "a:", "u@a.example", "", "{server}:80", "a.example\n", "h" * 64,
         ".".join(["h" * 63] * 4), "ą.example"]


class Network(unittest.TestCase):
    def test_web(self):
        manifest = {"web": True}
        self.assertEqual(network.pack({"network": manifest}), b"h*\0\0")
        self.assertEqual(network.unpack(b"h*\0\0"), manifest)
        for obj in ({"web": False}, {"web": 1}, {"hosts": ["*"]},
                    {"web": True, "account": "token"}, {"web": True, "hosts": ["a.example"]},
                    {"send": True}, {"web": True, "send": False}, {"web": True, "send": 1},
                    {"web": False, "send": True}, {"hosts": ["a.example"], "send": True},
                    {"web": True, "send": True, "hosts": ["a.example"]}):
            with self.assertRaises(network.Refused):
                network.pack({"network": obj})

    def test_send_is_a_word_of_its_own(self):
        manifest = {"web": True, "send": True}
        self.assertEqual(network.pack({"network": manifest}), b"h*\0h+\0\0")
        self.assertEqual(network.unpack(b"h*\0h+\0\0code"), manifest)
        # The device asks again when the section changes, so the two are never the same.
        self.assertNotEqual(network.pack({"network": manifest}), network.pack({"network": {"web": True}}))
        for section in (b"h+\0\0", b"h*\0h+", b"h*\0h+\0", b"h*\0h+\0ha\0\0", b"h*\0H+\0\0"):
            with self.subTest(section), self.assertRaises(network.Refused):
                network.unpack(section)

    def test_the_section(self):
        self.assertEqual(network.pack({"id": "x"}), b"")
        self.assertEqual(network.pack({"network": FULL}),
                         b"fserver\0fuser?\0ftoken*\0Hapi.example.com\0hbooks.example.com:8443\0"
                         b"H{server}\0aAuthorization: Bearer {token}\0\0")
        # Without hosts of its own the header goes to all of them, and passwords are secrets.
        self.assertEqual(network.pack({"network": GOOD[8]}),
                         b"fuser\0fpassword*\0Ha.example\0"
                         b"aAuthorization: Basic {user,password:basic}\0\0")

    def test_what_is_refused(self):
        for pattern, value in BAD.items():
            with self.subTest(pattern), self.assertRaisesRegex(network.Refused, pattern):
                network.pack({"network": value})
        for host in HOSTS:
            with self.subTest(host), self.assertRaisesRegex(network.Refused, "is not a host such as"):
                network.pack({"network": {"hosts": [host], "account": "server"}})

    def test_the_device_reads_what_is_packed(self):
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            (work / "reader.c").write_text(READER)
            subprocess.run([os.environ.get("CC", "cc"), "-std=c17", "-D_DEFAULT_SOURCE",
                            f"-I{ROOT / 'sdk' / 'include'}", "-o", str(work / "reader"),
                            str(work / "reader.c")], check=True)
            sections = [network.pack({"network": value}) for value in GOOD + WEB]
            # The same hosts by hand, past the builder: the device refuses them by itself.
            sections += [b"fserver\0h" + host.encode() + b"\0\0" for host in HOSTS if host != "A.example"]
            files = []
            for i, section in enumerate(sections):
                files.append(work / str(i))
                files[-1].write_bytes(section)
            sizes = subprocess.run([str(work / "reader"), *map(str, files)], check=True, text=True,
                                   stdout=subprocess.PIPE).stdout.split()
            for i, section in enumerate(sections):
                self.assertEqual(int(sizes[i]), len(section) if i < len(GOOD + WEB) else 0, section)

    def test_the_c_array(self):
        self.assertEqual(network.c_array(b"ha\0\0"),
                         "static const char app_network[] = {104, 97, 0, 0};\n")
        self.assertEqual(network.c_array(b""), "static const char app_network[] = {0};\n")


if __name__ == "__main__":
    unittest.main()
