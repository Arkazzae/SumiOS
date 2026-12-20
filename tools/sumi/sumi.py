#!/usr/bin/env python3
"""The command line for the SumiOS web portal: pair with a device, move files and, in developer
mode, send it a new system and read its log, all over the home network.

    sumi pair 192.168.1.20
    sumi ls /notes
    sumi put photo.png /drawings/
    sumi push --log

It follows the portal's HTTP contract, version 1. Python 3.9 or newer, standard library only.
"""

import argparse
import base64
import hashlib
import http.client
import json
import os
import re
import select
import socket
import struct
import sys
import time
from pathlib import Path
from urllib.parse import urlencode

ROOT = Path(__file__).resolve().parents[2]
CONFIG = Path.home() / ".config" / "sumi" / "devices.json"
CHUNK = 64 * 1024
TIMEOUT = 15
# The device waits up to 60 s for Enter or Esc before it answers a pushed system.
PUSH_TIMEOUT = 90
WS_GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

OK, NO, USAGE, NETWORK = 0, 1, 2, 3


def version():
    try:
        return (ROOT / "version.txt").read_text().strip()
    except OSError:
        return "0"


USER_AGENT = f"sumi/{version()}"


class Failure(Exception):
    """Ends the command with a sentence for the person and an exit code."""

    def __init__(self, message, code=NO):
        super().__init__(message)
        self.code = code


# --- Words the device answers with ---

# What each error word means, as one plain sentence. A few depend on the status or the command.
WORDS = {
    "host": "The device answers only to its IP address or the .local name on its screen. Use one of those.",
    "origin": "The device refused the request as coming from another page.",
    "code": "Wrong code. Check the six digits on the device's screen.",
    "path": "That is not a path the card accepts.",
    "missing": "There is no such file or folder on the card.",
    "exists": "Something with that name is already there.",
    "changed": "The file on the card changed in the meantime.",
    "not_empty": "The folder is not empty. Remove what is in it first.",
    "full": "There is not enough room on the card.",
    "card": "There is no card in the device.",
    "busy": "The device is already taking another system. Try again when it is done.",
    "too_large": "The image is too large for a system slot.",
    "declined": "The install was declined on the device, with Esc or by waiting 60 s.",
    "dev_off": "Developer mode is off. Turn it on in Settings on the device.",
    "bad_request": "The device did not understand the request.",
    "internal": "Something went wrong inside the device. Its log may say what.",
}


def plural(n, word):
    return f"{n} {word}" + ("" if n == 1 else "s")


def wait_words(seconds):
    minutes, seconds = divmod(max(int(seconds), 1), 60)
    parts = [plural(minutes, "minute")] if minutes else []
    if seconds or not minutes:
        parts.append(plural(seconds, "second"))
    return " and ".join(parts)


def size_words(n):
    for unit in ("bytes", "KB", "MB", "GB"):
        if n < 1024 or unit == "GB":
            return f"{n} {unit}" if unit == "bytes" else f"{n:.1f} {unit}"
        n /= 1024


class Refused(Failure):
    """The device answered with an error word."""

    def __init__(self, status, body, address, says=None):
        self.status, self.body = status, body
        self.word = body.get("error", "") if isinstance(body, dict) else ""
        says = says or {}
        if self.word == "auth":
            message = f"This computer is not paired with {address} any more. Run: sumi pair {address}"
        elif self.word == "wait":
            message = f"Too many wrong codes. Try again in {wait_words(body.get('wait', 30))}."
        elif self.word == "path" and status == 403:
            message = "The system keeps that folder for itself. It can be read but not changed."
        else:
            message = says.get(self.word) or WORDS.get(self.word) or f"The device answered {status}."
        super().__init__(message, NO)


# --- Devices and their tokens ---


def address_of(text):
    """The device's address as the Host header carries it: host and maybe a port, no scheme."""
    a = re.sub(r"^[a-z]+://", "", text.strip(), flags=re.I).rstrip("/").lower()
    if not a or "/" in a or not re.fullmatch(r"[a-z0-9.\-]+(:\d+)?", a):
        raise Failure(f"Not a device address: {text}. Give its IP address or sumi.local.", USAGE)
    return a[:-3] if a.endswith(":80") else a


def load():
    try:
        data = json.loads(CONFIG.read_text())
    except FileNotFoundError:
        return {"default": None, "devices": {}}
    except (OSError, ValueError) as e:
        raise Failure(f"Cannot read {CONFIG}: {e}", USAGE)
    data.setdefault("default", None)
    data.setdefault("devices", {})
    return data


def save(data):
    """Writes the file through a new one made with mode 0600, so a token is never readable by
    others, not even for a moment."""
    CONFIG.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    temporary = CONFIG.with_name(f".devices.{os.getpid()}.json")
    fd = os.open(temporary, os.O_CREAT | os.O_WRONLY | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump(data, f, indent=2)
        f.write("\n")
    os.replace(temporary, CONFIG)


def chosen(args):
    """The address the command is for: --device, then SUMI_DEVICE, then the last paired."""
    data = load()
    given = getattr(args, "device", None) or os.environ.get("SUMI_DEVICE")
    if given:
        return address_of(given)
    if data["default"]:
        return data["default"]
    raise Failure("No device yet. Pair with one: sumi pair <address>", USAGE)


def token_of(address):
    device = load()["devices"].get(address)
    if not device:
        raise Failure(f"Not paired with {address}. Run: sumi pair {address}", NO)
    return device["token"]


# --- HTTP ---


class Device:
    def __init__(self, address, token=None):
        self.address, self.token = address, token
        host, _, port = address.partition(":")
        self.host, self.port = host, int(port or 80)

    def headers(self, extra=None):
        h = {"User-Agent": USER_AGENT, "Accept": "application/json"}
        if self.token:
            h["Authorization"] = f"Bearer {self.token}"
        h.update(extra or {})
        return h

    def unreachable(self, e):
        reason = "no answer in time" if isinstance(e, socket.timeout) else "it closed the connection" if isinstance(
            e, Closed) else (
            getattr(e, "strerror", None) or str(e) or type(e).__name__)
        return Failure(f"Cannot reach the device at {self.address}: {reason}.", NETWORK)

    def open(self, method, path, query=None, body=None, length=None, timeout=TIMEOUT, progress=None,
             kind="application/octet-stream"):
        """Sends a request and returns the response with its status and headers read. `body` is
        bytes or a file; a file is sent in pieces with `progress` called after each, then with
        None once all of it is sent, or False when the device stopped taking it."""
        url = path + ("?" + urlencode(query) if query else "")
        conn = http.client.HTTPConnection(self.host, self.port, timeout=timeout)
        self.conn = conn
        try:
            conn.putrequest(method, url, skip_accept_encoding=True)
            extra = {}
            if body is not None:
                extra["Content-Length"] = str(len(body) if length is None else length)
                extra["Content-Type"] = kind
            for k, v in self.headers(extra).items():
                conn.putheader(k, v)
            conn.endheaders()
            whole = True
            try:
                if isinstance(body, (bytes, bytearray)):
                    conn.send(body)
                elif body is not None:
                    sent = 0
                    while True:
                        piece = body.read(CHUNK)
                        if not piece:
                            break
                        conn.send(piece)
                        sent += len(piece)
                        if progress:
                            progress(sent)
            except (BrokenPipeError, ConnectionResetError):
                # The device may refuse before it reads the body and then stop reading; its
                # answer is still there to read.
                whole = False
            if progress:
                progress(None if whole else False)
            return conn, conn.getresponse()
        except (OSError, http.client.HTTPException) as e:
            conn.close()
            raise self.unreachable(e)

    def call(self, method, path, query=None, says=None, **kw):
        """A request whose answer is JSON: returns it, or raises Refused."""
        conn, res = self.open(method, path, query, **kw)
        try:
            data = res.read()
        except (OSError, http.client.HTTPException) as e:
            raise self.unreachable(e)
        finally:
            conn.close()
        try:
            body = json.loads(data.decode("utf-8")) if data else {}
        except ValueError:
            body = {}
        if res.status != 200:
            raise Refused(res.status, body, self.address, says)
        return body


def connect(args):
    address = chosen(args)
    return Device(address, token_of(address))


# --- Progress on a terminal ---


class Progress:
    """One line on stderr that rewrites itself, only when stderr is a terminal."""

    def __init__(self, verb, total):
        self.verb, self.total = verb, total
        self.shown = None  # When the line was last drawn; the clock may start near zero.
        self.on = sys.stderr.isatty()

    def __call__(self, done):
        if not self.on:
            return
        if done is None or done is False:
            sys.stderr.write("\r\033[K")
            sys.stderr.flush()
            return
        now = time.monotonic()
        if self.shown is not None and now - self.shown < 0.1 and done < self.total:
            return
        self.shown = now
        percent = done * 100 // self.total if self.total else 100
        sys.stderr.write(f"\r\033[K{self.verb} {percent:3d}%  {size_words(done)} of {size_words(self.total)}")
        sys.stderr.flush()


# --- Card paths ---


def card_path(text, name=None):
    """An absolute card path as the contract wants it. A trailing / means "into this folder",
    with `name` as the name."""
    if not text.startswith("/"):
        raise Failure(f"Card paths are absolute, such as /notes/{text}", USAGE)
    if text.endswith("/") and name is not None:
        text = text + name
    if text != "/":
        text = text.rstrip("/")
    parts = [p for p in text.split("/")[1:]] if text != "/" else []
    if any(p in ("", ".", "..") for p in parts) or "\\" in text or re.search(r"[\x00-\x1f\x7f]", text):
        raise Failure(f"Not a card path: {text}", USAGE)
    if len(text.encode("utf-8")) > 255:
        raise Failure("Card paths are at most 255 bytes.", USAGE)
    return text


def base_name(path):
    return path.rstrip("/").rsplit("/", 1)[-1]


# --- Commands ---


def cmd_pair(args):
    address = address_of(args.address)
    device = Device(address)
    # Asking first shows a wrong address before anybody types a code.
    hello = device.call("GET", "/api/hello")
    if hello.get("name") != "SumiOS":
        raise Failure(f"{address} does not look like a SumiOS device.", NO)
    print(f"{hello['name']} {hello.get('version', '')} at {address}")
    try:
        code = input("Code on the device's screen: ").strip().replace(" ", "")
    except EOFError:
        raise Failure("No code given.", USAGE)
    # The device counts anything but six digits as a wrong code, and wrong codes lock it.
    if not re.fullmatch(r"\d{6}", code):
        raise Failure("The code is six digits.", USAGE)
    body = json.dumps({"code": code}).encode()
    conn, res = device.open("POST", "/api/pair", body=body, kind="application/json")
    try:
        data = res.read()
    finally:
        conn.close()
    try:
        answer = json.loads(data.decode("utf-8"))
    except ValueError:
        answer = {}
    if res.status != 200:
        raise Refused(res.status, answer, address)
    token = answer.get("token", "")
    if not re.fullmatch(r"[0-9a-f]{32}", token):
        raise Failure("The device answered with no token.", NO)
    saved = load()
    saved["devices"][address] = {"token": token, "paired": time.strftime("%Y-%m-%d")}
    saved["default"] = address
    save(saved)
    print(f"Paired. {address} is now the default device.")


def cmd_status(args):
    device = connect(args)
    s = device.call("GET", "/api/status")
    local = time.gmtime(s.get("time", 0) + s.get("zone", 0) * 60)
    battery = s.get("battery") or {}
    wifi = s.get("wifi") or {}
    app = s.get("app")
    rows = [
        ("device", device.address),
        ("system", f"SumiOS {s.get('version', '?')}, {s.get('language', '?')}"),
        ("time", time.strftime("%Y-%m-%d %H:%M", local)),
        ("battery", f"{battery.get('percent', '?')}%" + (", charging" if battery.get("charging") else "")),
        ("wifi", f"{wifi.get('name', '?')}, {plural(wifi.get('bars', 0), 'bar')}"),
        ("app", f"{app.get('name')} ({app.get('id')})" if app else "none, home screen"),
        ("dev mode", "on" if s.get("dev") else "off"),
    ]
    for k, v in rows:
        print(f"{k:<9} {v}")


def cmd_ls(args):
    device = connect(args)
    path = card_path(args.path)
    query = {"path": path}
    while True:
        listing = device.call("GET", "/api/files", query, says={
            "path": "That is a file, not a folder.", "missing": f"There is no folder {path} on the card."})
        for e in listing.get("entries", []):
            # The card stores local time as if it were UTC.
            when = time.strftime("%Y-%m-%d %H:%M", time.gmtime(e["time"])) if e.get("time") else " " * 16
            size = "" if e.get("dir") else size_words(e.get("size", 0))
            print(f"{size:>10}  {when}  {e['name']}{'/' if e.get('dir') else ''}")
        if "next" not in listing:
            break
        after = listing["next"]
        if type(after) is not int or not query.get("after", 0) < after <= 0xffffffff:
            raise Failure("The device returned an invalid folder position.")
        query["after"] = after
    if "free" in listing:
        print(f"{size_words(listing['free'])} free of {size_words(listing.get('total', 0))}")


def cmd_get(args):
    device = connect(args)
    path = card_path(args.path)
    if path == "/":
        raise Failure("Give a file, not the card's root.", USAGE)
    local = args.local or base_name(path)
    if local != "-" and os.path.isdir(local):
        local = os.path.join(local, base_name(path))
    conn, res = device.open("GET", "/api/file", {"path": path})
    try:
        if res.status != 200:
            try:
                body = json.loads(res.read().decode("utf-8"))
            except ValueError:
                body = {}
            raise Refused(res.status, body, device.address, {"path": "That is a folder, not a file."})
        total = int(res.getheader("Content-Length") or 0)
        progress = Progress("get", total)
        if local == "-":
            out, temporary = sys.stdout.buffer, None
        else:
            # Into a name next to it, so a cut transfer does not leave half a file.
            temporary = f"{local}.sumi-part"
            try:
                out = open(temporary, "wb")
            except OSError as e:
                raise Failure(f"Cannot write {local}: {e.strerror}.", USAGE)
        try:
            got = 0
            while True:
                try:
                    piece = res.read(CHUNK)
                except (OSError, http.client.HTTPException) as e:
                    raise device.unreachable(e)
                if not piece:
                    break
                try:
                    out.write(piece)
                except BrokenPipeError:
                    # Whoever read stdout has had enough, as `sumi get ... - | head` does.
                    raise Failure("", OK)
                except OSError as e:
                    raise Failure(f"Cannot write {local}: {e.strerror}.", USAGE)
                got += len(piece)
                progress(got)
            progress(None)
            if total and got != total:
                raise Failure(f"The transfer was cut after {size_words(got)}.", NETWORK)
            if temporary:
                try:
                    out.close()
                    os.replace(temporary, local)
                except OSError as e:
                    raise Failure(f"Cannot write {local}: {e.strerror}.", USAGE)
                temporary = None
        finally:
            if temporary:
                out.close()
                try:
                    os.unlink(temporary)
                except OSError:
                    pass
    finally:
        conn.close()
    if local != "-":
        print(f"{path} -> {local}, {size_words(got)}")


def cmd_put(args):
    device = connect(args)
    try:
        f = open(args.local, "rb")
    except OSError as e:
        raise Failure(f"Cannot read {args.local}: {e.strerror}.", USAGE)
    with f:
        size = os.fstat(f.fileno()).st_size
        path = card_path(args.path, os.path.basename(args.local))
        if path == "/":
            raise Failure("Give a file name, or end the folder with /.", USAGE)
        entry = device.call("PUT", "/api/file", {"path": path}, body=f, length=size,
                            progress=Progress("put", size), timeout=60, says={
                                "missing": "The folder to put it in does not exist. Make it with sumi mkdir.",
                                "exists": "That name is already in use. Choose a new name or end a folder path with /."})
    print(f"{args.local} -> {path}, {size_words(entry.get('size', size))}")


def cmd_rm(args):
    device = connect(args)
    path = card_path(args.path)
    device.call("DELETE", "/api/file", {"path": path})
    print(f"Removed {path}")


def cmd_mkdir(args):
    device = connect(args)
    path = card_path(args.path)
    device.call("POST", "/api/folder", {"path": path}, body=b"", says={
        "missing": "The folder above it does not exist. Make that one first."})
    print(f"Made {path}")


def cmd_mv(args):
    device = connect(args)
    source = card_path(args.source)
    target = card_path(args.target, base_name(source))
    device.call("POST", "/api/move", {"from": source, "to": target}, body=b"", says={
        "missing": "The file, or the folder to move it to, does not exist.",
        "path": "That move is not possible, such as a folder into itself."})
    print(f"{source} -> {target}")


def repository_image():
    """build/sumios.bin of the repository the command runs in."""
    here = Path.cwd().resolve()
    for folder in [here, *here.parents]:
        if (folder / ".git").exists():
            return folder / "build" / "sumios.bin"
    raise Failure("Not in a repository. Give the image: sumi push build/sumios.bin", USAGE)


def answered(conn, wait=0.3):
    return bool(conn.sock and select.select([conn.sock], [], [], wait)[0])


def cmd_push(args):
    device = connect(args)
    image = Path(args.image) if args.image else repository_image()
    try:
        f = open(image, "rb")
    except OSError as e:
        raise Failure(f"Cannot read {image}: {e.strerror}. Build the system first.", USAGE)
    # Asking first saves sending megabytes to a device that would refuse them.
    if not device.call("GET", "/api/dev").get("on"):
        raise Failure(WORDS["dev_off"], NO)
    with f:
        size = os.fstat(f.fileno()).st_size
        bar = Progress("push", size)

        def progress(done):
            bar(done)
            # A device that refuses the image answers at once; only one that waits for a key
            # stays silent.
            if done is None and not answered(device.conn):
                print(f"Sent {image.name}, {size_words(size)}. The device asks on its screen:"
                      " press Enter there to install it, or Esc to cancel (60 s).", flush=True)

        device.call("POST", "/api/dev/system", body=f, length=size, progress=progress,
                    timeout=PUSH_TIMEOUT)
    print("Installed. The device restarts now and keeps the new system only if it runs for 20 s;"
          " otherwise it goes back to the old one.", flush=True)
    if args.log:
        follow(device, restarting=True)


# --- The log over a WebSocket ---


class Closed(Exception):
    def __init__(self, code):
        super().__init__(code)
        self.code = code


class LogSocket:
    """The least of a WebSocket client (RFC 6455) the log needs: the handshake, text frames in
    pieces or whole, ping, pong and close. What the client sends is masked, as the protocol wants."""

    def __init__(self, device):
        self.device = device
        self.sock = socket.create_connection((device.host, device.port), timeout=TIMEOUT)
        # Everything read and not yet used. The device sends the start of the log right behind its
        # answer to the handshake, and a read that times out must not lose half a frame.
        self.buffer = bytearray()
        self.parts, self.kind = [], None
        key = base64.b64encode(os.urandom(16)).decode()
        host = device.host if device.port == 80 else f"{device.host}:{device.port}"
        lines = ["GET /api/log HTTP/1.1", f"Host: {host}", "Upgrade: websocket", "Connection: Upgrade",
                 f"Sec-WebSocket-Key: {key}", "Sec-WebSocket-Version: 13"]
        lines += [f"{k}: {v}" for k, v in device.headers().items()]
        self.sock.sendall(("\r\n".join(lines) + "\r\n\r\n").encode())
        while b"\r\n\r\n" not in self.buffer:
            if len(self.buffer) > 16384:
                raise ConnectionError("the device's answer is too long")
            self.fill(len(self.buffer) + 1)
        end = self.buffer.index(b"\r\n\r\n")
        head = self.buffer[:end].decode("latin-1").split("\r\n")
        del self.buffer[:end + 4]
        words = head[0].split()
        status = int(words[1]) if len(words) > 1 and words[1].isdigit() else 0
        headers = {}
        for line in head[1:]:
            k, _, v = line.partition(":")
            headers[k.strip().lower()] = v.strip()
        if status != 101:
            body = {}
            try:
                length = int(headers.get("content-length") or 0)
                self.fill(length)
                body = json.loads(bytes(self.buffer[:length]).decode("utf-8"))
            except (ValueError, OSError, Closed):
                pass
            self.close()
            raise Refused(status, body, device.address)
        expected = base64.b64encode(hashlib.sha1((key + WS_GUID).encode()).digest()).decode()
        if headers.get("sec-websocket-accept") != expected:
            self.close()
            raise ConnectionError("the device's WebSocket answer does not match")

    def fill(self, n):
        """Reads until at least n bytes wait in the buffer."""
        while len(self.buffer) < n:
            data = self.sock.recv(max(n - len(self.buffer), CHUNK))
            if not data:
                raise Closed(1006)
            self.buffer += data

    def send(self, opcode, payload=b""):
        mask = os.urandom(4)
        n = len(payload)
        head = bytes([0x80 | opcode])
        if n < 126:
            head += bytes([0x80 | n])
        elif n < 65536:
            head += bytes([0x80 | 126]) + struct.pack(">H", n)
        else:
            head += bytes([0x80 | 127]) + struct.pack(">Q", n)
        body = bytes(b ^ mask[i & 3] for i, b in enumerate(payload))
        self.sock.sendall(head + mask + body)

    def frame(self):
        """One whole frame. Nothing is taken from the buffer until all of it is there, so a read
        that times out can simply be tried again."""
        self.fill(2)
        a, b = self.buffer[0], self.buffer[1]
        n, at = b & 127, 2
        if n == 126:
            self.fill(4)
            n, at = struct.unpack(">H", self.buffer[2:4])[0], 4
        elif n == 127:
            self.fill(10)
            n, at = struct.unpack(">Q", self.buffer[2:10])[0], 10
        if n > 1 << 24:
            raise Closed(1009)
        mask = None
        if b & 0x80:
            self.fill(at + 4)
            mask, at = bytes(self.buffer[at:at + 4]), at + 4
        self.fill(at + n)
        payload = bytes(self.buffer[at:at + n])
        del self.buffer[:at + n]
        if mask:
            payload = bytes(c ^ mask[i & 3] for i, c in enumerate(payload))
        return bool(a & 0x80), a & 15, payload

    def message(self):
        """The next text message, or None after a frame that was not the end of one. Raises
        Closed when the device closes or goes away."""
        fin, opcode, payload = self.frame()
        if opcode == 8:
            code = struct.unpack(">H", payload[:2])[0] if len(payload) >= 2 else 1005
            try:
                self.send(8, payload[:2])
            except OSError:
                pass
            raise Closed(code)
        if opcode == 9:
            self.send(10, payload)
            return None
        if opcode == 10:
            return None
        if opcode in (1, 2):
            self.kind = opcode
        self.parts.append(payload)
        if not fin:
            return None
        message, self.parts = b"".join(self.parts), []
        return message.decode("utf-8", "replace") if self.kind == 1 else None

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


# Set while the log is followed, when Ctrl-C is the normal way to stop.
following = False


def follow(device, restarting=False):
    """Prints the log until Ctrl-C, and connects again when the device restarts or drops off.
    Unless the device was just told to restart, a first connection that fails is an error, so a
    wrong address does not wait forever."""
    global following
    following = True
    delay, said, first = 0.5, False, not restarting
    while True:
        try:
            ws = LogSocket(device)
        except (OSError, Closed, http.client.HTTPException) as e:
            if first:
                raise device.unreachable(e)
            if not said:
                print(f"(waiting for {device.address})", file=sys.stderr, flush=True)
                said = True
            time.sleep(delay)
            delay = min(delay * 2, 5)
            continue
        if said:
            print(f"(connected to {device.address} again)", file=sys.stderr, flush=True)
        delay, said, idle, first = 0.5, False, 0, False
        try:
            # A device that restarts may vanish without closing; a ping now and then finds that out.
            ws.sock.settimeout(5)
            while True:
                try:
                    line = ws.message()
                except socket.timeout:
                    idle += 1
                    if idle > 2:
                        break
                    ws.send(9, b"sumi")
                    continue
                idle = 0
                if line is not None:
                    try:
                        print(line, flush=True)
                    except BrokenPipeError:
                        # Whoever read the log, such as `sumi log | head`, has had enough.
                        raise Failure("", OK)
        except Closed as e:
            # 1008 is the device ending this session: pairing again is the only way back.
            if e.code == 1008:
                raise Failure(f"The device ended this session. Run: sumi pair {device.address}", NO)
        except OSError:
            pass
        finally:
            ws.close()
        print("(connection lost, connecting again)", file=sys.stderr, flush=True)
        said = True
        time.sleep(delay)


def cmd_log(args):
    follow(connect(args))


def cmd_logout(args):
    address = chosen(args)
    data = load()
    device = data["devices"].get(address)
    if not device:
        raise Failure(f"Not paired with {address}.", NO)
    try:
        Device(address, device["token"]).call("POST", "/api/logout-all" if args.all else "/api/logout", body=b"")
        done = "Every session on the device has ended." if args.all else "Logged out."
    except Refused as e:
        # A session the device no longer knows is as good as ended; only the token here is left.
        if e.word != "auth":
            raise
        done = "The device had already ended this session."
    del data["devices"][address]
    if data["default"] == address:
        data["default"] = next(iter(data["devices"]), None)
    save(data)
    print(f"{done} {address} is forgotten here.")


# --- The command line ---


def parser():
    device = argparse.ArgumentParser(add_help=False)
    device.add_argument("-d", "--device", metavar="ADDRESS", default=argparse.SUPPRESS,
                        help="a device other than the default; SUMI_DEVICE does the same")
    p = argparse.ArgumentParser(prog="sumi", description="The command line for the SumiOS web portal.",
                                parents=[device])
    p.add_argument("--version", action="version", version=USER_AGENT)
    sub = p.add_subparsers(dest="command", metavar="command")
    sub.required = True

    def command(name, f, text):
        c = sub.add_parser(name, help=text, description=text, parents=[device])
        c.set_defaults(run=f)
        return c

    command("pair", cmd_pair, "pair with a device using the code on its screen").add_argument("address")
    command("status", cmd_status, "battery, Wi-Fi, the app on screen and more")
    command("ls", cmd_ls, "list a folder on the card").add_argument("path", nargs="?", default="/")
    c = command("get", cmd_get, "copy a file from the card; - writes it to stdout")
    c.add_argument("path")
    c.add_argument("local", nargs="?")
    c = command("put", cmd_put, "copy a file to the card; a path ending in / keeps its name")
    c.add_argument("local")
    c.add_argument("path")
    command("rm", cmd_rm, "remove a file or an empty folder").add_argument("path")
    command("mkdir", cmd_mkdir, "make a folder").add_argument("path")
    c = command("mv", cmd_mv, "rename or move; a target ending in / keeps the name")
    c.add_argument("source")
    c.add_argument("target")
    c = command("push", cmd_push, "install a system image, in developer mode")
    c.add_argument("image", nargs="?", help="build/sumios.bin of this repository unless given")
    c.add_argument("--log", action="store_true", help="follow the log afterwards")
    command("log", cmd_log, "follow the device's log until Ctrl-C")
    command("logout", cmd_logout, "end this computer's session").add_argument(
        "--all", action="store_true", help="end every session on the device, browsers too")
    return p


def main(argv=None):
    args = parser().parse_args(argv)
    try:
        args.run(args)
    except Failure as e:
        if str(e):
            print(f"sumi: {e}", file=sys.stderr)
        if e.code == OK:
            # Stdout is gone; pointing it at nothing keeps Python from complaining as it exits.
            os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
        return e.code
    except KeyboardInterrupt:
        # Ctrl-C is how the log ends, so it is no failure there.
        print(file=sys.stderr)
        return OK if following else 130
    return OK


if __name__ == "__main__":
    sys.exit(main())
