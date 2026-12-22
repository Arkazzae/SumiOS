"""A local web address for the Portal of net_bridge, for portal.test.cjs.

    python3 net_proxy.py build/host/net_bridge pl

Each request goes over the simulated cable. Under /test/ the test reaches past it: `code` is what
the device's screen shows, `update` puts the other version of the apps in place, and `seen` says
whether a text was in any frame from the device."""
import http.server
import json
import sys
import urllib.parse

LANGUAGE = sys.argv.pop(2)
import test_net as net

LONG = "very-long-name-of-a-server-somewhere.on-a-really-long-domain-name.example.com:8443"
SHOP = {"hosts": ["api.example.com", "{server}"], "account": "server user? token* key?* all!",
        "auth": {"header": "Authorization", "value": "Bearer {token}", "hosts": ["{server}"]}}
NEWER = {"hosts": [LONG, "{server}"], "account": "server token* key?* region?",
         "auth": {"header": "X-Token", "value": "{token}", "hosts": ["{server}"]}}
PLAIN = net.package("weather-of-15ch", "Weather", {"hosts": ["a.example.com"]})
SERVICES = [net.package(name) for name in ("mail", "nami", "news")]


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        path = urllib.parse.urlsplit(self.path)
        if path.path.startswith("/test/"):
            return self.reply(200, "application/json", json.dumps(self.control(path, body)).encode())
        kept = "".join(f"{key}: {self.headers[key]}\r\n" for key in ("Cookie", "Content-Type") if self.headers[key])
        if self.headers["Origin"]:
            kept += "Origin: http://192.168.77.1\r\n"
        answer = cable.request(self.path, body, self.command, kept)
        self.reply(answer.status, answer.getheader("Content-Type"), answer.data,
                   {key: answer.getheader(key) for key in ("Set-Cookie", "Content-Security-Policy")})

    do_POST = do_PUT = do_GET

    def control(self, path, body):
        if path.path == "/test/code":
            return cable.code.decode()
        if path.path == "/test/update":
            return bool(cable.exchange(b"xxx") or True)
        return any(body in frame for frame in cable.frames)

    def reply(self, status, kind, body, more={}):
        self.send_response(status)
        for key, value in {"Content-Type": kind, "Content-Length": len(body), **more}.items():
            if value is not None:
                self.send_header(key, value)
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


cable = net.Cable(LANGUAGE, [net.partition(net.package("shop", declares=declares), PLAIN, *SERVICES)
                             for declares in (SHOP, NEWER)])
server = http.server.HTTPServer(("127.0.0.1", 0), Handler)
print(server.server_port, flush=True)
server.serve_forever()
