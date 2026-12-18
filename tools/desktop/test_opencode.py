"""Loopback browser requests, fake HTTPS client and temporary profile files only."""

from email.message import Message
from http.client import HTTPConnection
from io import BytesIO
from pathlib import Path
import ssl
import tempfile
from threading import Thread
from types import SimpleNamespace
import unittest
from unittest.mock import patch

from opencode import Bridge, Profile, encode


class Response(BytesIO):
    def __init__(self, data, status=200, mime="application/json"):
        super().__init__(data)
        self.status = status
        self.headers = Message()
        self.headers["Content-Type"] = mime


class TestBridge(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        home = self.home = Path(directory.name)
        self.args = SimpleNamespace(provider="fixture", model="model", port=0,
                                    desktop=home / "demo.html", no_thinking=True, key_file=None,
                                    upstream="https://example.test/service/v1")
        self.args.desktop.write_bytes(b"<html>fixture</html>")
        self.config = home / ".config/opencode/opencode.jsonc"
        self.config.parent.mkdir(parents=True)
        self.config.write_bytes(encode({"provider": {"fixture": {
            "options": {"baseURL": self.args.upstream}, "models": {"model": {}}}}}))
        self.auth = home / ".local/share/opencode/auth.json"
        self.auth.parent.mkdir(parents=True)
        self.bridge = Bridge(self.args, home)
        self.addCleanup(self.bridge.server_close)
        self.auth.write_bytes(encode({"fixture": {"type": "api", "key": "dummy-only"}}))
        fake = patch("opencode.http.client.HTTPSConnection")
        self.https = fake.start()
        self.addCleanup(fake.stop)
        self.client = self.https.return_value
        self.data = {"model": "model", "stream": True,
                     "messages": [{"role": "user", "content": "Hello"}]}
        self.headers = {"Origin": "http://" + self.bridge.authority,
                        "Content-Type": "application/json"}
        Thread(target=self.bridge.serve_forever, args=(0.01,), daemon=True).start()
        self.addCleanup(self.bridge.shutdown)

    def call(self, method="POST", path="/v1/chat/completions", headers=None, raw=None):
        client = HTTPConnection("127.0.0.1", self.bridge.server_port, timeout=3)
        try:
            client.request(method, path, raw if raw is not None else encode(self.data),
                           self.headers if headers is None else headers)
            with client.getresponse() as response:
                self.assertNotIn("Access-Control-Allow-Origin", response.headers)
                return response.status, response.read()
        finally:
            client.close()

    def test_scope(self):
        for path in ("/", "/SumiOS-Desktop.html"):
            self.assertEqual(self.call("GET", path), (200, self.args.desktop.read_bytes()))
        for path in ("/auth.json", "//SumiOS-Desktop.html", "/?x", "/opencode.jsonc"):
            self.assertEqual(self.call("GET", path), (404, b""))
        for k, v in (("Host", "localhost"), ("Origin", "null"),
                     ("Origin", "https://example.test"), ("Authorization", "Bearer other"),
                     ("Content-Type", "text/plain")):
            self.assertGreaterEqual(self.call(headers={**self.headers, k: v})[0], 400)
        self.assertEqual(self.call(headers={"Content-Type": "application/json"})[0], 403)
        self.assertEqual(self.call(path="/v1/chat/completions?x")[0], 403)
        self.assertEqual(self.call(raw=b"x" * 262145)[0], 413)
        for changes in ({"model": "other"}, {"stream": 1}, {"tools": []}, {"messages": []},
                        {"messages": [{"role": "system", "content": "text"}]},
                        {"messages": [{"role": "user", "content": ["text"]}]}):
            self.assertEqual(self.call(raw=encode({**self.data, **changes}))[0], 400)
        self.https.assert_not_called()

    def test_binding(self):
        for url in ("http://example.test/v1", "https://example.test@other.test/v1",
                    "https://example.test/v1?", "https://example.test/v1#",
                    "https://other.test/v1", "https://example.test/../v1"):
            with self.assertRaises(ValueError):
                Profile(SimpleNamespace(**{**vars(self.args), "upstream": url}), self.home)
        self.config.write_bytes(b"{}")
        self.assertEqual(self.call(), (502, b""))
        self.https.assert_not_called()

    def test_json(self):
        self.client.getresponse.return_value = Response(
            b'{"choices":[{"message":{"content":"hi"}}],"debug":"dummy-only"}')
        status, data = self.call(headers={**self.headers, "Cookie": "unused"})
        self.assertEqual(status, 200)
        self.assertEqual(data, b'{"choices":[{"message":{"content":"hi"}}]}')
        self.assertEqual(self.https.call_args.args, ("example.test", 443))
        context = self.https.call_args.kwargs["context"]
        self.assertTrue(context.check_hostname)
        self.assertEqual(context.verify_mode, ssl.CERT_REQUIRED)
        self.client.request.assert_called_once_with(
            "POST", "/service/v1/chat/completions",
            encode({**self.data, "chat_template_kwargs": {"enable_thinking": False}}),
            {"Content-Type": "application/json", "Authorization": "Bearer dummy-only"})

    def test_stream(self):
        data = ('data: {"choices":[{"delta":{"content":"Cześć","extra":"hidden"}}]}\r\n\r\n'
                'data: {"choices":[]}\n\ndata: [DONE]\n\n')
        self.client.getresponse.return_value = Response(data.encode(), mime="text/event-stream")
        status, body = self.call()
        self.assertEqual(status, 200)
        self.assertIn("Cześć".encode(), body)
        self.assertNotIn(b"hidden", body)
        self.assertTrue(body.endswith(b"data: [DONE]\n\n"))
        self.client.getresponse.return_value = Response(
            b'data: {"error":"dummy-only"}\n\n', mime="text/event-stream")
        self.assertEqual(self.call(), (200, b'data: {"error":true}\n\n'))

    def test_private_token(self):
        token = self.home / "token"
        self.args.key_file = token
        self.bridge.profile = Profile(self.args, self.home)
        # A valid fixture in auth must not serve as fallback.
        self.assertEqual(self.call(), (502, b""))
        token.write_bytes(b"separate\n")
        token.chmod(0o644)
        self.assertEqual(self.call(), (502, b""))
        token.chmod(0o600)
        for raw in (b"", b"two\nlines", b"key\rheader", b"a" * 4097, b"space here"):
            token.write_bytes(raw)
            self.assertEqual(self.call(), (502, b""))
        token.unlink()
        token.symlink_to(self.auth)
        self.assertEqual(self.call(), (502, b""))
        self.https.assert_not_called()
        token.unlink()
        token.write_bytes(b"separate\r\n")
        token.chmod(0o600)
        self.client.getresponse.return_value = Response(b'{"choices":[{"message":{"content":"ok"}}]}')
        from opencode import read_json
        with patch("opencode.read_json", wraps=read_json) as read:
            self.assertEqual(self.call()[0], 200)
            read.assert_called_once_with(self.config)
        self.assertEqual(self.client.request.call_args.args[3]["Authorization"], "Bearer separate")
        self.config.write_bytes(b"{}")
        self.assertEqual(self.call(), (502, b""))
        self.assertEqual(self.https.call_count, 1)

    def test_errors(self):
        for status in (301, 307, 401, 403, 429, 500):
            response = Response(b"dummy-only", status)
            response.headers["Location"] = "https://other.test/"
            self.client.getresponse.return_value = response
            expected = status if status in (401, 403, 429) else 502
            self.assertEqual(self.call(), (expected, b""))
        self.assertEqual(self.https.call_count, 6)
        self.auth.write_bytes(b"{}")
        self.assertEqual(self.call(), (502, b""))
        self.assertEqual(self.https.call_count, 6)


if __name__ == "__main__":
    unittest.main()
