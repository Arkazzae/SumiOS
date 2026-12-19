"""Loopback-only bridge from one trusted desktop export to one OpenCode profile."""

import argparse
import http.client
import importlib.util
import json
import os
from pathlib import Path
import re
import ssl
import stat
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit

# The isolated launcher uses runpy and omits the script directory from sys.path.
if sys.flags.isolated or __name__ == "__main__":
    spec = importlib.util.spec_from_file_location("vpn", Path(__file__).resolve().with_name("vpn.py"))
    vpn = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(vpn)
    VPN = vpn.VPN
else:
    from vpn import VPN


LIMIT = 256 * 1024
RESPONSE_LIMIT = 4_000_000


def require(condition):
    if not condition:
        raise ValueError()


def decode(raw):
    def unique(items):
        result = dict(items)
        require(len(items) == len(result))
        return result

    return json.loads(raw.decode("utf-8"), object_pairs_hook=unique)


def read_json(path):
    with path.open("rb") as file:
        raw = file.read(RESPONSE_LIMIT + 1)
    require(len(raw) <= RESPONSE_LIMIT)
    return decode(raw)


def encode(value):
    return json.dumps(value, ensure_ascii=False, separators=(",", ":")).encode("utf-8")


def private_key(path):
    # Check the opened descriptor so a replacement cannot race the permission check.
    flags = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK
    with os.fdopen(os.open(path, flags), "rb") as file:
        info = os.fstat(file.fileno())
        require(stat.S_ISREG(info.st_mode) and info.st_uid == os.geteuid())
        require(not info.st_mode & 0o077 and 0 < info.st_size <= 4096)
        raw = file.read(4097)
    require(len(raw) <= 4096 and re.fullmatch(rb"[!-~]+(?:\r?\n)?", raw))
    return raw.rstrip(b"\r\n").decode("ascii")


class Profile:
    def __init__(self, args, home):
        self.provider = args.provider
        self.model = args.model
        self.no_thinking = args.no_thinking
        self.config = home / ".config/opencode/opencode.jsonc"
        self.key_file = args.key_file
        self.auth = home / ".local/share/opencode/auth.json"
        self.base = args.upstream
        require(re.fullmatch(r"https://[A-Za-z0-9.-]+(?::[0-9]{1,5})?(?:/[A-Za-z0-9_.~-]+)*/v1", self.base))
        url = urlsplit(self.base)
        require(url.port != 0 and not any(p in (".", "..") for p in url.path.split("/")))
        require(all(re.fullmatch(r"[a-z0-9](?:[a-z0-9-]*[a-z0-9])?", p)
                    for p in url.hostname.split(".")))
        self.host, self.port = url.hostname, url.port or 443
        self.path = url.path + "/chat/completions"
        self.check()

    def check(self):
        provider = read_json(self.config)["provider"][self.provider]
        require(provider["options"]["baseURL"] == self.base)
        require(isinstance(provider["models"][self.model], dict))

    def key(self):
        # Recheck the binding on each request, including after a configuration edit.
        self.check()
        if self.key_file is not None:
            return private_key(self.key_file)
        auth = read_json(self.auth)[self.provider]
        require(auth["type"] == "api" and re.fullmatch(r"[!-~]{1,4096}", auth["key"]))
        return auth["key"]

    def body(self, data):
        require(isinstance(data, dict) and set(data) == {"model", "stream", "messages"})
        require(data["model"] == self.model and data["stream"] is True)
        messages = data["messages"]
        require(isinstance(messages, list) and 1 <= len(messages) <= 256)
        for message in messages:
            require(isinstance(message, dict) and set(message) == {"role", "content"})
            require(message["role"] in ("user", "assistant"))
            require(isinstance(message["content"], str) and message["content"].strip())
        require(messages[-1]["role"] == "user")
        if self.no_thinking:
            data["reasoning_effort"] = "none"
        return encode(data)


def choice(raw):
    data = decode(raw)
    require("error" not in data)
    return data["choices"][0]


def events(response, deadline):
    remaining = RESPONSE_LIMIT
    parts = []
    while time.monotonic() < deadline:
        line = response.readline(min(remaining + 1, LIMIT + 1))
        require(len(line) <= min(remaining, LIMIT))
        remaining -= len(line)
        if line.startswith(b"data:"):
            parts.append(line[5:].strip())
        if not line.strip() and parts:
            yield b"\n".join(parts)
            parts.clear()
        if not line:
            return
    raise TimeoutError()


class Handler(BaseHTTPRequestHandler):
    timeout = 15

    def log_message(self, *args):
        pass

    def send_error(self, code, *args):
        self.respond(code)

    def respond(self, code, body=b"", mime="text/plain"):
        self.close_connection = True
        self.send_response_only(code)
        self.send_header("Content-Type", mime)
        self.send_header("Connection", "close")
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("X-Frame-Options", "DENY")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        if body is not None:
            self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if body:
            self.wfile.write(body)

    def matches(self, paths):
        # BaseHTTPRequestHandler normalises leading double slashes.
        return (self.headers.get_all("Host") == [self.server.authority] and
                self.requestline.split()[1] in paths and self.path in paths)

    def do_GET(self):
        if self.matches(("/vpn/status",)):
            if self.headers.get_all("Origin", []) not in ([], ["http://" + self.server.authority]):
                return self.respond(403)
            return self.vpn_request(self.server.vpn.status)
        if not self.matches(("/", "/SumiOS-Desktop.html")):
            return self.respond(404)
        self.respond(200, self.server.desktop, "text/html; charset=utf-8")

    def do_POST(self):
        if (not self.matches(("/v1/chat/completions", "/vpn/action", "/vpn/probe")) or
                self.headers.get_all("Origin") != ["http://" + self.server.authority] or
                "Authorization" in self.headers or "Proxy-Authorization" in self.headers):
            return self.respond(403)
        if ("Transfer-Encoding" in self.headers or
                self.headers.get_all("Content-Type") != ["application/json"] or
                len(self.headers.get_all("Content-Length", [])) != 1):
            return self.respond(400)
        profile = self.server.profile
        vpn = self.server.vpn
        is_vpn = self.path.startswith("/vpn/")
        if is_vpn:
            if self.headers.get_all("X-VPN-Token") != [vpn.token]:
                return self.respond(403)
        elif profile is None:
            return self.respond(404)
        try:
            length = int(self.headers["Content-Length"])
            if not 0 < length <= (512 if is_vpn else LIMIT):
                return self.respond(413)
            raw = self.rfile.read(length)
            require(len(raw) == length)
            data = decode(raw)
            if is_vpn:
                if self.path == "/vpn/probe":
                    require(data == {} and vpn.endpoint)
                    return self.vpn_request(lambda: {"ok": vpn.probe()})
                if not vpn.control:
                    return self.respond(403)
                require(isinstance(data, dict) and set(data) == {"id", "action"}
                        and all(isinstance(v, str) for v in data.values()))
                return self.vpn_request(lambda: {"ok": True} if vpn.act(data["id"], data["action"]) else None)
            payload = profile.body(data)
        except Exception:
            return self.respond(400)
        if not self.server.slot.acquire(blocking=False):
            return self.respond(429)
        self.streaming = False
        try:
            self.forward(profile, payload)
        except Exception:
            if self.streaming:
                self.wfile.write(b'data: {"error":true}\n\n')
            else:
                self.respond(502)
        finally:
            self.server.slot.release()

    def vpn_request(self, operation):
        lock = self.server.vpn.lock
        if not lock.acquire(blocking=False):
            return self.respond(429)
        try:
            result = operation()
            if result is None:
                return self.respond(409)
            self.respond(200, encode(result), "application/json")
        except Exception:
            self.respond(502)
        finally:
            lock.release()

    def forward(self, profile, payload):
        key = profile.key()
        # One direct verified connection. No proxy discovery or redirect handling.
        client = http.client.HTTPSConnection(profile.host, profile.port, timeout=60,
                                             context=ssl.create_default_context())
        try:
            client.request("POST", profile.path, payload, {
                "Content-Type": "application/json", "Authorization": "Bearer " + key,
            })
            with client.getresponse() as response:
                if response.status != 200:
                    return self.respond(response.status if response.status in (401, 403, 429) else 502)
                mime = response.headers.get_content_type()
                if mime == "application/json":
                    raw = response.read(RESPONSE_LIMIT + 1)
                    require(len(raw) <= RESPONSE_LIMIT)
                    text = choice(raw)["message"]["content"]
                    require(isinstance(text, str) and key not in text)
                    return self.respond(200, encode({"choices": [{"message": {"content": text}}]}),
                                        "application/json")
                require(mime == "text/event-stream")
                self.stream(response, key)
        finally:
            client.close()

    def stream(self, response, key):
        self.streaming = True
        self.respond(200, None, "text/event-stream")
        finished = False
        tail = ""
        for raw in events(response, time.monotonic() + 300):
            if raw == b"[DONE]":
                finished = True
                break
            event = decode(raw)
            require("error" not in event)
            if event.get("choices") == []:
                continue
            first = event["choices"][0]
            text = first.get("delta", {}).get("content")
            if text:
                require(isinstance(text, str) and key not in tail + text)
                tail = (tail + text)[-len(key):]
                chunk = encode({"choices": [{"delta": {"content": text}}]})
                self.wfile.write(b"data: " + chunk + b"\n\n")
                self.wfile.flush()
            if first.get("finish_reason"):
                finished = True
        require(finished)
        self.wfile.write(b"data: [DONE]\n\n")


class Bridge(ThreadingHTTPServer):
    def __init__(self, args, home):
        self.profile = None if getattr(args, "vpn_only", False) else Profile(args, home)
        endpoint = (self.profile.host, self.profile.port) if self.profile else None
        self.vpn = VPN(getattr(args, "vpn_control", False), endpoint)
        self.desktop = args.desktop.read_bytes()
        require(b"<html" in self.desktop.lower())
        self.slot = threading.Lock()
        super().__init__(("127.0.0.1", args.port), Handler)
        self.authority = "127.0.0.1:" + str(self.server_port)

    def handle_error(self, *args):
        # No request lines, upstream diagnostics or tracebacks in terminal logs.
        pass


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--vpn-only", action="store_true", help="disable chat and OpenCode configuration")
    parser.add_argument("--vpn-control", action="store_true", help="allow local VPN actions")
    parser.add_argument("--provider")
    parser.add_argument("--model")
    parser.add_argument("--desktop", type=Path, required=True)
    parser.add_argument("--port", type=int, default=49841)
    parser.add_argument("--upstream")
    parser.add_argument("--key-file", type=Path, help="private one-line token file instead of stored credentials")
    parser.add_argument("--no-thinking", action="store_true")
    args = parser.parse_args()
    if args.vpn_only:
        if any((args.provider, args.model, args.upstream, args.key_file, args.no_thinking)):
            parser.error("--vpn-only excludes chat options")
    elif not all((args.provider, args.model, args.upstream)):
        parser.error("provide --provider, --model and --upstream or use --vpn-only")
    try:
        require(0 < args.port <= 65535)
        with Bridge(args, Path.home()) as server:
            page = "vpn" if args.vpn_only else "chat"
            print("http://" + server.authority + "/SumiOS-Desktop.html#" + page, flush=True)
            server.serve_forever()
    except KeyboardInterrupt:
        pass
    except Exception:
        sys.exit("Cannot start bridge. Check desktop, profile, model, base URL and port.")


if __name__ == "__main__":
    main()
