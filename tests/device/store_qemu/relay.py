"""One guestfwd connection: QEMU runs this for each and talks on stdin and stdout.

Usage: relay.py PORT. Copies bytes both ways to 127.0.0.1:PORT, nothing else.
"""
import os
import selectors
import socket
import sys


def main():
    peer = socket.create_connection(("127.0.0.1", int(sys.argv[1])))
    stdin, stdout = sys.stdin.fileno(), sys.stdout.fileno()
    with selectors.DefaultSelector() as selector:
        selector.register(stdin, selectors.EVENT_READ)
        selector.register(peer, selectors.EVENT_READ)
        open_ends = 2
        while open_ends:
            for key, _ in selector.select():
                if key.fileobj == stdin:
                    data = os.read(stdin, 65536)
                    if not data:
                        peer.shutdown(socket.SHUT_WR)
                        selector.unregister(stdin)
                        open_ends -= 1
                    else:
                        peer.sendall(data)
                else:
                    data = peer.recv(65536)
                    if not data:
                        selector.unregister(peer)
                        open_ends -= 1
                        os.close(stdout)
                    else:
                        while data:
                            data = data[os.write(stdout, data):]


if __name__ == "__main__":
    main()
