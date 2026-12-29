#!/usr/bin/env python3
"""The SSH client against OpenSSH's sshd on 127.0.0.1.

sshd runs unprivileged from its own config in the build directory, with
fresh Ed25519, ECDSA P-256 and RSA 3072 host keys. An unprivileged sshd
can only log in the user who runs it, and cannot check passwords: PAM
needs root, and without PAM no password matches. So logins that must
succeed use a key: one seed as the device makes it, and one file that
ssh-keygen made and the client imported. Both are made for this run, and
their lines are in an authorized_keys file in the build directory. The
password path is checked against the same sshd as a refusal. Nothing
in the user's own SSH files is read or changed: the user's rc and
environment files are off, and no agent is used.

Usage: ssh_interop.py SSH_TRY OUT_DIR. Skips without sshd and ssh-keygen.
"""
import getpass
import os
import secrets
import shutil
import socket
import subprocess
import sys
import time

AUTH, PIN = 12, 11
KEX = {1: "curve25519-sha256", 2: "curve25519-sha256@libssh.org", 4: "ecdh-sha2-nistp256"}
HOST = {1: ("ed25519", "ssh-ed25519"), 2: ("ecdsa", "ecdsa-sha2-nistp256"),
        4: ("rsa", "rsa-sha2-512"), 8: ("rsa", "rsa-sha2-256")}
CIPHER = {1: "chacha20-poly1305@openssh.com", 2: "aes128-gcm@openssh.com", 4: "aes256-gcm@openssh.com"}


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def main():
    tool, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    sshd = os.environ.get("SSHD", "/usr/sbin/sshd")
    keygen = shutil.which("ssh-keygen")
    if not os.access(sshd, os.X_OK) or not keygen:
        print("skip  SSH interop: no sshd or ssh-keygen")
        return 0
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    pins = {}
    for kind, bits in (("ed25519", []), ("ecdsa", ["-b", "256"]), ("rsa", ["-b", "3072"])):
        path = os.path.join(out, "host_" + kind)
        subprocess.run([keygen, "-q", "-t", kind, *bits, "-N", "", "-C", "test", "-f", path],
                       check=True, stdin=subprocess.DEVNULL)
        line = subprocess.run([keygen, "-lf", path + ".pub"], check=True, capture_output=True, text=True)
        pins[kind] = line.stdout.split()[1]
    seed = secrets.token_hex(32)
    failures = []

    def check(name, ok, detail=""):
        if not ok:
            failures.append(f"{name} {detail}")

    def public(key):
        return subprocess.run([tool, "public", key], check=True, capture_output=True, text=True).stdout

    # ssh-keygen's own files: Ed25519 comes in as the same key, the rest is
    # refused with its reason (SSH_KEY_* in ssh/key.h).
    imported = os.path.join(out, "user_ed25519")
    locked, rsa, ecdsa = 2, 3, 4
    for name, options, why in (("ed25519", ["ed25519"], 0), ("ed25519_locked", ["ed25519"], locked),
                               ("rsa", ["rsa", "-b", "2048"], rsa), ("rsa_locked", ["rsa", "-b", "2048"], rsa),
                               ("rsa_pem", ["rsa", "-b", "2048", "-m", "PEM"], rsa),
                               ("ecdsa", ["ecdsa"], ecdsa), ("ecdsa_pem", ["ecdsa", "-m", "PEM"], ecdsa)):
        path = os.path.join(out, "user_" + name)
        subprocess.run([keygen, "-q", "-t", *options, "-N", "a password" if "locked" in name else "",
                        "-C", "somebody", "-f", path], check=True, stdin=subprocess.DEVNULL)
        got = public(path)
        if why:
            check(f"import of {name}", got == f"refused {why}\n", got)
        else:
            with open(path + ".pub") as f:
                check(f"import of {name}", got.split()[:2] == f.read().split()[:2] and
                      got.endswith(" cardputer\n"), got)
    with open(os.path.join(out, "authorized_keys"), "w") as f:
        f.write(public(seed) + public(imported))
    # ssh-keygen reads the line that the device shows.
    lines = subprocess.run([keygen, "-lf", os.path.join(out, "authorized_keys")], capture_output=True, text=True).stdout
    check("authorized_keys", lines.count("cardputer (ED25519)") == 2, lines)
    with open(os.path.join(out, "banner"), "w") as f:
        f.write("Test server: authorized use only.\n")
    port = free_port()
    config = os.path.join(out, "sshd_config")
    with open(config, "w") as f:
        f.write(f"""Port {port}
ListenAddress 127.0.0.1
HostKey {out}/host_ed25519
HostKey {out}/host_ecdsa
HostKey {out}/host_rsa
PidFile {out}/sshd.pid
AuthorizedKeysFile {out}/authorized_keys
Banner {out}/banner
StrictModes no
UsePAM no
PasswordAuthentication yes
KbdInteractiveAuthentication no
PubkeyAuthentication yes
PermitUserRC no
PermitUserEnvironment no
PermitTTY no
AllowAgentForwarding no
AllowTcpForwarding no
X11Forwarding no
LogLevel VERBOSE
""")
    log_path = os.path.join(out, "sshd.log")
    log = open(log_path, "w")
    server = subprocess.Popen([sshd, "-f", config, "-D", "-e"], stdout=log, stderr=log)
    user = getpass.getuser()
    rows = []

    def log_text():
        with open(log_path) as f:
            return f.read()

    def run(pin, secret, kex=0, host=0, cipher=0, limit=4096, command="echo hello; echo there"):
        result = subprocess.run([tool, str(port), pin, user if secret != "nobody" else "sumi-nobody",
                                 "password:wrong" if secret in ("wrong", "nobody") else
                                 "key:" + (seed if secret == "key" else secret),
                                 str(kex), str(host), str(cipher), str(limit), command],
                                capture_output=True, timeout=60)
        head, _, body = result.stdout.partition(b"\n")
        fields = head.decode().split()
        values = dict(zip(fields[0::2], fields[1::2]))
        if result.returncode or "result" not in values:
            raise RuntimeError(f"ssh_try failed: {result.stdout!r} {result.stderr!r}")
        return {k: (v if k == "fingerprint" else int(v)) for k, v in values.items()}, body

    try:
        for _ in range(100):
            try:
                socket.create_connection(("127.0.0.1", port), timeout=0.2).close()
                break
            except OSError:
                time.sleep(0.05)
        # Every host key with every cipher, X25519 kex.
        for host, (kind, name) in HOST.items():
            for cipher, cipher_name in CIPHER.items():
                start = time.monotonic()
                got, body = run(pins[kind], "key", 1, host, cipher)
                ok = got["result"] == 0 and body == b"hello\nthere\n" and got["host"] == host and \
                    got["cipher"] == cipher and got["fingerprint"] == pins[kind]
                check(f"{name} {cipher_name}", ok, f"{got} {body!r}")
                rows.append((name, cipher_name, "pass" if ok else "fail", time.monotonic() - start))
        # The other two kex methods, and everything offered.
        for kex, name in KEX.items():
            got, body = run(pins["ed25519"], "key", kex)
            check(name, got["result"] == 0 and got["kex"] == kex and body == b"hello\nthere\n", f"{got}")
        got, body = run(pins["ed25519"], "key")
        check("defaults", got["result"] == 0 and got["kex"] == 1 and got["host"] == 1 and got["cipher"] == 1,
              f"{got}")
        # A wrong pin: denied before any login is tried.
        before = len(log_text())
        got, _ = run(pins["ecdsa"], "key", host=1)
        time.sleep(0.3)
        seen = log_text()[before:]
        check("wrong pin", got["result"] == -2 and got["error"] == PIN and "Accepted" not in seen and
              "Failed" not in seen and "Postponed" not in seen, f"{got} {seen!r}")
        # A wrong password, and a user that does not exist.
        before = len(log_text())
        got, _ = run(pins["ed25519"], "wrong")
        time.sleep(0.3)
        check("wrong password", got["result"] == -2 and got["error"] == AUTH and
              "Failed password" in log_text()[before:], f"{got}")
        got, _ = run(pins["ed25519"], "nobody")
        check("unknown user", got["result"] == -2 and got["error"] == AUTH, f"{got}")
        # The imported file logs in.
        got, body = run(pins["ed25519"], imported)
        check("imported key", got["result"] == 0 and body == b"hello\nthere\n", f"{got} {body!r}")
        # Output past the answer limit, from both streams.
        got, body = run(pins["ed25519"], "key", limit=4096, command="head -c 30000 /dev/zero | tr '\\0' x")
        check("over the limit", got["result"] == 0 and got["used"] == 4096 and body == b"x" * 4096, f"{got}")
        got, body = run(pins["rsa"], "key", host=4, limit=20480,
                        command="head -c 100000 /dev/zero | tr '\\0' y 1>&2")
        check("stderr over the limit", got["result"] == 0 and body == b"y" * 20480, f"{got}")
        # A command that fails: its output, and the release's result 0.
        got, body = run(pins["ecdsa"], "key", host=2, command="echo out; echo err 1>&2; exit 3")
        check("exit 3", got["result"] == 0 and sorted(body.split()) == [b"err", b"out"], f"{got} {body!r}")
        got, body = run(pins["ed25519"], "key", command="kill -9 $$")
        check("killed", got["result"] == 0 and body == b"", f"{got} {body!r}")
        # A key the server does not have is refused, and no password follows
        # it. Last, as sshd turns an address away after a few refusals.
        before = len(log_text())
        got, _ = run(pins["ed25519"], secrets.token_hex(32))
        time.sleep(0.3)
        seen = log_text()[before:]
        check("unknown key", got["result"] == -2 and got["error"] == AUTH and "Failed publickey" in seen and
              "password" not in seen, f"{got} {seen!r}")
    finally:
        server.terminate()
        server.wait(timeout=10)
        log.close()
    for name, cipher, verdict, seconds in rows:
        print(f"  {name:20} {cipher:30} {verdict} {seconds * 1000:5.0f} ms")
    if failures:
        print("SSH interop failures:\n  " + "\n  ".join(failures))
        return 1
    print(f"SSH interop with {subprocess.run([sshd, '-V'], capture_output=True, text=True).stderr.split(',')[0]}"
          f": 12 host key and cipher pairs, 3 kex, pin, keys, imports, password, limits and exit codes pass")
    return 0


if __name__ == "__main__":
    sys.exit(main())
