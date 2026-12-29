"""Keys for the SSH part of the QEMU service test, made for each build.

Writes into OUT/ssh: Ed25519, ECDSA and RSA host keys for the runner's
sshd, a login key whose public half goes to authorized_keys, and
OUT/ssh_test.h with the user, the Ed25519 host key's pin, another pin and
the login key for the image, as the device keeps and names it. It is read from the
unencrypted key file ssh-keygen writes (openssh-key-v1). Without
ssh-keygen the header gets stand-ins and run.py skips the SSH checks.

Usage: ssh_keys.py OUT
"""
import base64
import getpass
import os
import shutil
import struct
import subprocess
import sys


def strings(data, at, count):
    out = []
    for _ in range(count):
        (n,) = struct.unpack(">I", data[at:at + 4])
        out.append(data[at + 4:at + 4 + n])
        at += 4 + n
    return out, at


def key_of(path):
    lines = open(path).read().split("\n")
    body = base64.b64decode("".join(line for line in lines if line and not line.startswith("-----")))
    magic = b"openssh-key-v1\0"
    if not body.startswith(magic):
        raise RuntimeError("not an openssh-key-v1 file")
    (cipher, kdf, _), at = strings(body, len(magic), 3)
    if cipher != b"none" or kdf != b"none":
        raise RuntimeError("the login key is encrypted")
    at += 4  # one key
    (_, private), _ = strings(body, at, 2)
    # Two check words, the type, the public key, then seed and public key.
    (kind, public, secret), _ = strings(private, 8, 3)
    if kind != b"ssh-ed25519" or len(secret) != 64 or secret[32:] != public:
        raise RuntimeError("unexpected login key")
    return secret


def main():
    out = sys.argv[1]
    folder = os.path.join(out, "ssh")
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(folder)
    keygen = shutil.which("ssh-keygen")
    user, pin, other, key = "nobody", "SHA256:" + "A" * 43, "SHA256:" + "B" * 43, bytes(64)
    if keygen:
        pins = {}
        for kind, bits in (("ed25519", []), ("ecdsa", ["-b", "256"]), ("rsa", ["-b", "3072"]), ("login", [])):
            path = os.path.join(folder, kind)
            subprocess.run([keygen, "-q", "-t", "ed25519" if kind == "login" else kind, *bits, "-N", "",
                            "-C", "test", "-f", path], check=True, stdin=subprocess.DEVNULL)
            line = subprocess.run([keygen, "-lf", path + ".pub"], check=True, capture_output=True, text=True)
            pins[kind] = line.stdout.split()[1]
        shutil.copy(os.path.join(folder, "login.pub"), os.path.join(folder, "authorized_keys"))
        key = key_of(os.path.join(folder, "login"))
        os.remove(os.path.join(folder, "login"))
        user, pin, other = getpass.getuser(), pins["ed25519"], pins["ecdsa"]
    with open(os.path.join(out, "ssh_test.h"), "w") as f:
        f.write("/* Made by ssh_keys.py for this build only. */\n")
        f.write(f'#define SSH_TEST_USER "{user}"\n#define SSH_TEST_PIN "{pin}"\n')
        f.write(f'#define SSH_TEST_OTHER_PIN "{other}"\n')
        f.write("#define SSH_TEST_KEY {" + ", ".join(str(b) for b in key) + "}\n")
        blob = b"\0\0\0\x0bssh-ed25519\0\0\0\x20" + key[32:]
        f.write(f'#define SSH_TEST_NAME "1 {base64.b64encode(blob).decode()[25:]}"\n')
        f.write(f"#define SSH_TEST_READY {1 if keygen else 0}\n")


if __name__ == "__main__":
    main()
