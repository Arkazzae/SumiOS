"""Scripted IMAP, SMTP and FTP servers for the QEMU service test.

Each listens on 127.0.0.1 and is reached through its own guestfwd port.
IMAP and SMTP use implicit TLS. FTP starts in plain text and upgrades with
AUTH TLS, and its passive data connections come through one more
guestfwd port that EPSV names. TLS stays at 1.2, as for the HTTPS server.
The accounts and passwords are made up for this test.
"""
import base64
import socket
import ssl
import threading

MAIL_USER, MAIL_PASSWORD = "reader@example.test", "letter-box"
FTP_USER, FTP_PASSWORD = "files", "file-box"
DATA_PORT = 50000  # what EPSV names, forwarded to the data listener
VALIDITY = 777
MESSAGES = [
    (41, r"\Seen", b"From: =?UTF-8?Q?Ola_Mazur?= <ola@example.test>\r\nSubject: =?UTF-8?B?UGxhbg==?=\r\n"
                   b"Date: Fri, 18 Dec 2026 11:21:49 +0100\r\n\r\n"),
    (42, "", b"From: \"Team\" <team@example.test>\r\nReply-To: <replies@example.test>\r\n"
             b"Subject: Lunch\r\nDate: Sat, 19 Dec 2026 08:05:00 +0000\r\n\r\n"),
    (43, r"\Seen \Flagged", b"From: plain@example.test\r\nSubject: =?utf-8?q?a_b=3F?=\r\n\r\n"),
]
MAIL_LIST = ("plain@example.test|a b?||*|plain@example.test|777:43/"
             "Team|Lunch|08:05|u|replies@example.test|777:42/"
             "Ola Mazur|Plan|11:21||ola@example.test|777:41/")
MESSAGE_ID = "<m43@example.test>"
LEAF = "Lunch at noon=2C fine=3F"
MAIL_TEXT = "Lunch at noon, fine?/"
REPLY = "See you at ten."
REPORT = bytes((i * 7 + i // 251) & 255 for i in range(6000))
LISTING = (b"type=cdir; .\r\ntype=dir; docs\r\ntype=file;size=6000; report.txt\r\n"
           b"type=file;size=1; ../escape\r\ntype=file;size=6000; cut.bin\r\n")
FTP_LIST = "docs|dir|0/report.txt|file|6000/cut.bin|file|6000/"


def nested(levels, leaf):
    """Multipart inside multipart, the quoted-printable text at depth 4. The
    deepest multipart starts with one more multipart, whose text at depth 5
    mail.c never reads: the deepest recursion, for the stack peak."""
    text = (b"Content-Type: text/plain\r\nContent-Transfer-Encoding: quoted-printable\r\n\r\n" +
            leaf.encode() + b"\r\n")
    hidden = (b"Content-Type: multipart/mixed; boundary=\"deep\"\r\n\r\n--deep\r\n"
              b"Content-Type: text/plain\r\n\r\ntoo deep\r\n--deep--\r\n")
    inner = None
    for i in range(levels, 0, -1):
        b = b"b%d" % i
        parts = hidden + b"--" + b + b"\r\n" + text if inner is None else inner
        inner = (b"Content-Type: multipart/mixed; boundary=\"" + b + b"\"\r\n\r\npreamble\r\n--" + b + b"\r\n" +
                 parts + b"--" + b + b"--\r\n")
    return inner


BODY = nested(4, LEAF)


def fnv(data):
    h = 2166136261
    for byte in data:
        h = ((h ^ byte) * 16777619) & 0xffffffff
    return h


class Stream:
    """Lines over a plain or TLS socket, read a byte at a time so that an
    upgrade never finds bytes already buffered."""

    def __init__(self, sock):
        self.sock = sock

    def line(self):
        out = bytearray()
        while True:
            c = self.sock.recv(1)
            if not c:
                return None
            if c == b"\n":
                return out.rstrip(b"\r").decode("utf-8", "replace")
            out += c

    def say(self, text):
        self.sock.sendall(text.encode() if isinstance(text, str) else text)


class Server(threading.Thread):
    """One connection at a time, as the guest makes them."""

    def __init__(self, context):
        super().__init__(daemon=True)
        self.context = context
        self.server = socket.socket()
        self.server.bind(("127.0.0.1", 0))
        self.server.listen(4)
        self.port = self.server.getsockname()[1]
        self.log = []
        self.notified = []
        self.error = None

    def run(self):
        try:
            self.server.settimeout(120)
            while True:
                conn, _ = self.server.accept()
                conn.settimeout(60)
                try:
                    self.session(conn)
                finally:
                    conn.close()
        except socket.timeout:
            pass
        except Exception as error:  # Reported by the main thread.
            self.error = error

    def finish(self, tls):
        """The client ends with close_notify, then we answer it."""
        try:
            tls.settimeout(30)
            self.notified.append(tls.recv(1) == b"")
            tls.unwrap()
        except (ssl.SSLError, OSError):
            self.notified.append(False)


class Imap(Server):
    def session(self, conn):
        tls = self.context.wrap_socket(conn, server_side=True, suppress_ragged_eofs=False)
        s = Stream(tls)
        s.say("* OK IMAP4rev1 test ready\r\n")
        while True:
            line = s.line()
            if line is None or line == "":
                break
            self.log.append(line)
            if line.startswith("A LOGIN "):
                ok = line == f'A LOGIN "{MAIL_USER}" "{MAIL_PASSWORD}"'
                s.say("A OK LOGIN done\r\n" if ok else "A NO bad\r\n")
            elif line == "A SELECT INBOX":
                s.say(f"* {len(MESSAGES)} EXISTS\r\n* OK [UIDVALIDITY {VALIDITY}] ok\r\nA OK [READ-WRITE] done\r\n")
            elif line.startswith("A FETCH 1:* "):
                for i, (uid, flags, head) in enumerate(MESSAGES):
                    s.say(f"* {i + 1} FETCH (UID {uid} FLAGS ({flags}) BODY[HEADER.FIELDS "
                          f"(FROM REPLY-TO SUBJECT DATE)] {{{len(head)}}}\r\n".encode() + head + b")\r\n")
                s.say("A OK FETCH done\r\n")
            elif line == "A UID FETCH 42 (UID BODY[]<0.12288>)":
                s.say(b"* 2 FETCH (UID 42 BODY[]<0> {%d}\r\n" % len(BODY) + BODY + b")\r\nA OK done\r\n")
            elif line == "A UID FETCH 43 (UID BODY.PEEK[HEADER.FIELDS (MESSAGE-ID)])":
                head = f"Message-ID: {MESSAGE_ID}\r\n\r\n".encode()
                s.say(b"* 3 FETCH (UID 43 BODY[HEADER.FIELDS (MESSAGE-ID)] {%d}\r\n" % len(head) + head +
                      b")\r\nA OK done\r\n")
            elif line.startswith("A UID STORE "):
                s.say("A OK STORE done\r\n")
            else:
                s.say("A BAD unknown\r\n")
                break
        self.finish(tls)


class Smtp(Server):
    def __init__(self, context):
        super().__init__(context)
        self.data = []

    def session(self, conn):
        tls = self.context.wrap_socket(conn, server_side=True, suppress_ragged_eofs=False)
        s = Stream(tls)
        s.say("220 smtp.example.test ESMTP test\r\n")
        while True:
            line = s.line()
            if line is None:
                break
            self.log.append(line)
            if line.startswith("EHLO "):
                s.say("250-smtp.example.test\r\n250 AUTH LOGIN\r\n")
            elif line == "AUTH LOGIN":
                s.say("334 VXNlcm5hbWU6\r\n")
                user = base64.b64decode(s.line() or "").decode()
                s.say("334 UGFzc3dvcmQ6\r\n")
                password = base64.b64decode(s.line() or "").decode()
                self.log.append(f"auth {user} {password}")
                ok = (user, password) == (MAIL_USER, MAIL_PASSWORD)
                s.say("235 ok\r\n" if ok else "535 bad\r\n")
            elif line.startswith(("MAIL FROM:", "RCPT TO:")):
                s.say("250 ok\r\n")
            elif line == "DATA":
                s.say("354 go\r\n")
                while (line := s.line()) not in (None, "."):
                    self.data.append(line)
                s.say("250 queued\r\n")
                break
            else:
                s.say("502 no\r\n")
                break
        self.finish(tls)

    def body(self):
        at = self.data.index("")
        return base64.b64decode("".join(self.data[at + 1:])).decode()


class Ftp(Server):
    def __init__(self, context):
        super().__init__(context)
        self.data = socket.socket()
        self.data.bind(("127.0.0.1", 0))
        self.data.listen(2)
        self.data.settimeout(30)
        self.data_port = self.data.getsockname()[1]
        self.files = {"report.txt": REPORT, "cut.bin": REPORT}
        self.stored = {}
        self.data_notified = []

    def transfer(self, s, send=None, cut=False):
        """150, then the data connection under TLS: send, or receive into the result."""
        s.say("150 opening\r\n")
        conn, _ = self.data.accept()
        conn.settimeout(30)
        tls = self.context.wrap_socket(conn, server_side=True, suppress_ragged_eofs=False)
        received = b""
        try:
            if send is not None:
                if cut:
                    tls.sendall(send[:len(send) // 2])
                    return None
                tls.sendall(send)
                tls = tls.unwrap()
                self.data_notified.append(True)
            else:
                while chunk := tls.recv(4096):
                    received += chunk
                tls = tls.unwrap()
                self.data_notified.append(True)
        finally:
            tls.close()
        return received

    def session(self, conn):
        s = Stream(conn)
        s.say("220 test FTP ready\r\n")
        renamed = None
        while True:
            line = s.line()
            if line is None:
                break
            self.log.append(line)
            word, _, arg = line.partition(" ")
            if line == "AUTH TLS":
                s.say("234 go\r\n")
                s = Stream(self.context.wrap_socket(conn, server_side=True, suppress_ragged_eofs=False))
            elif word == "USER":
                s.say("331 password\r\n")
            elif word == "PASS":
                s.say("230 in\r\n" if (self.log[-2], arg) == (f"USER {FTP_USER}", FTP_PASSWORD) else "530 no\r\n")
            elif line in ("PBSZ 0", "PROT P", "TYPE I"):
                s.say("200 ok\r\n")
            elif word == "CWD":
                s.say("250 ok\r\n" if arg == "/pub" else "550 no\r\n")
            elif word == "SIZE":
                s.say(f"213 {len(self.files[arg])}\r\n" if arg in self.files else "550 missing\r\n")
            elif line == "EPSV":
                s.say(f"229 Extended Passive Mode (|||{DATA_PORT}|)\r\n")
            elif line == "MLSD":
                self.transfer(s, LISTING)
                s.say("226 done\r\n")
            elif word == "RETR":
                cut = arg == "cut.bin"
                self.transfer(s, self.files[arg], cut)
                s.say("426 cut\r\n" if cut else "226 done\r\n")
            elif word == "STOR":
                self.stored[arg] = self.transfer(s)
                s.say("226 stored\r\n")
            elif word == "RNFR":
                renamed = arg
                s.say("350 ready\r\n" if arg in self.stored else "550 no\r\n")
            elif word == "RNTO" and renamed:
                self.files[arg] = self.stored.pop(renamed)
                s.say("250 renamed\r\n")
            else:
                s.say("502 no\r\n")
        if isinstance(s.sock, ssl.SSLSocket):
            self.finish(s.sock)
