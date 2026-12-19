"""Loopback HTTP with simulated system profiles and TLS."""
from http.client import HTTPConnection
import json
from pathlib import Path
import tempfile
from threading import Thread
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from opencode import Bridge

UUID = "12345678-9ABC-DEF0-1234-56789ABCDEF0"
LIST = f'''* (Disconnected) {UUID} VPN (IKEv2) "Work" [VPN:IKEv2]
* (Connected) 11111111-2222-3333-4444-555555555555 VPN (io.tailscale.ipn.macos) "Tailscale" [VPN:io.tailscale.ipn.macos]
(Disconnected) 12345678-2222-3333-4444-555555555555 IPSec "Inactive" [IPSec]
'''


class VPNTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        home = Path(tmp.name)
        args = SimpleNamespace(vpn_only=True, desktop=home / "index.html", port=0)
        args.desktop.write_text("<html></html>")
        self.bridge = Bridge(args, home)
        self.addCleanup(self.bridge.server_close)
        Thread(target=self.bridge.serve_forever, args=(.01,), daemon=True).start()
        self.addCleanup(self.bridge.shutdown)
        fake = patch("vpn.run", return_value=LIST)
        self.run_cmd = fake.start()
        self.addCleanup(fake.stop)
        cli = patch("vpn.tail_state", return_value=None)
        cli.start()
        self.addCleanup(cli.stop)
        self.headers = {"Origin": "http://" + self.bridge.authority,
                        "Content-Type": "application/json", "X-VPN-Token": self.bridge.vpn.token}

    def call(self, path, status, body=None, **headers):
        client = HTTPConnection("127.0.0.1", self.bridge.server_port, timeout=2)
        self.addCleanup(client.close)
        client.request("GET" if body is None else "POST", path,
                       None if body is None else json.dumps(body), self.headers | headers)
        res = client.getresponse()
        self.assertEqual(res.status, status)
        return json.loads(res.read() or "null")

    def test_scope(self):
        data = self.call("/vpn/status", 200)
        self.assertNotIn(UUID, str(data))
        self.assertFalse(data["probe"])
        self.assertFalse(data["control"])
        self.assertEqual(data["profiles"][0]["state"], "connected")
        self.assertFalse(any(p["actions"] for p in data["profiles"]))
        self.call("/vpn/action", 403, {"action": "open", "id": "tailscale"})
        self.call("/vpn/probe", 400, {})
        self.call("/v1/chat/completions", 404, {})
        self.call("/vpn/status", 404, Host="example.test")
        self.run_cmd.assert_called_once_with("/usr/sbin/scutil", "--nc", "list")

    def test_control(self):
        self.bridge.vpn.control = True
        profiles = self.call("/vpn/status", 200)["profiles"]
        self.assertEqual(profiles[2]["actions"], [])
        body = {"id": profiles[1]["id"], "action": "connect"}
        self.call("/vpn/action", 403, body, Origin="null")
        self.call("/vpn/action", 403, body, **{"X-VPN-Token": "bad"})
        self.call("/vpn/action", 400, body | {"args": "--user"})
        self.call("/vpn/action", 409, body | {"id": UUID})
        self.call("/vpn/action", 409, body | {"action": "disconnect"})
        self.assertTrue(all(c.args[-1] == "list" for c in self.run_cmd.call_args_list))
        self.call("/vpn/action", 200, body)
        self.run_cmd.assert_called_with("/usr/sbin/scutil", "--nc", "start", UUID)
        self.run_cmd.return_value = LIST.replace("Disconnected", "Connected")
        self.call("/vpn/action", 409, body)
        self.call("/vpn/action", 200, body | {"action": "disconnect"})
        self.run_cmd.assert_called_with("/usr/sbin/scutil", "--nc", "stop", UUID)

    @patch("vpn.ssl.create_default_context")
    @patch("vpn.create_connection")
    def test_tls(self, connect, context):
        self.bridge.vpn.endpoint = ("fixture.test", 443)
        self.call("/vpn/probe", 400, {"url": "https://example.test"})
        connect.assert_not_called()
        self.assertEqual(self.call("/vpn/probe", 200, {}), {"ok": True})
        connect.assert_called_once_with(("fixture.test", 443), timeout=5)
        context.return_value.wrap_socket.assert_called_once_with(
            connect.return_value.__enter__.return_value, server_hostname="fixture.test")
        connect.side_effect = OSError()
        self.assertEqual(self.call("/vpn/probe", 200, {}), {"ok": False})


if __name__ == "__main__":
    unittest.main()
