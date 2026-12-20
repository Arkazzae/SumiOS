"""USB Serial/JTAG on macOS and Linux. Raw 115200 8N1 with explicit DTR/RTS."""
import fcntl
import os
import select
import struct
import termios
import time


def configure(fd):
    try:
        attrs = termios.tcgetattr(fd)
        attrs[:6] = [0, 0, termios.CS8 | termios.CREAD | termios.CLOCAL, 0,
                     termios.B115200, termios.B115200]
        attrs[6][termios.VMIN] = 1
        attrs[6][termios.VTIME] = 0
        termios.tcsetattr(fd, termios.TCSANOW, attrs)
    except termios.error as error:
        raise OSError(*error.args) from error


def signal(fd, bits, asserted):
    # Modem controls are logical. USB Serial/JTAG takes care of active low.
    cmd = termios.TIOCMBIS if asserted else termios.TIOCMBIC
    fcntl.ioctl(fd, cmd, struct.pack("i", bits))


class Line:
    def __init__(self, path, write_timeout):
        self.timeout = 0.1
        self.write_timeout = write_timeout
        self.fd = os.open(path, os.O_RDWR | os.O_NONBLOCK | os.O_NOCTTY)
        try:
            configure(self.fd)
            signal(self.fd, termios.TIOCM_DTR | termios.TIOCM_RTS, False)
            self._dtr = self._rts = False
        except BaseException:
            self.close()
            raise

    def close(self):
        if self.fd is not None:
            fd, self.fd = self.fd, None
            os.close(fd)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    @property
    def dtr(self):
        return self._dtr

    @dtr.setter
    def dtr(self, value):
        signal(self.fd, termios.TIOCM_DTR, value)
        self._dtr = value

    @property
    def rts(self):
        return self._rts

    @rts.setter
    def rts(self, value):
        signal(self.fd, termios.TIOCM_RTS, value)
        self._rts = value

    @property
    def in_waiting(self):
        raw = fcntl.ioctl(self.fd, termios.FIONREAD, bytes(4))
        return struct.unpack("i", raw)[0]

    def reset_input_buffer(self):
        try:
            termios.tcflush(self.fd, termios.TCIFLUSH)
        except termios.error as error:
            raise OSError(*error.args) from error

    def flush(self):
        # tcdrain can block indefinitely when the peer stops reading.
        end = time.monotonic() + self.write_timeout
        while struct.unpack("i", fcntl.ioctl(self.fd, termios.TIOCOUTQ, bytes(4)))[0]:
            if time.monotonic() >= end:
                raise TimeoutError("USB serial output queue did not drain")
            time.sleep(0.001)

    def read(self, size):
        if size == 0:
            return b""
        if not select.select([self.fd], [], [], self.timeout)[0]:
            return b""
        try:
            chunk = os.read(self.fd, size)
        except BlockingIOError:
            return b""
        if not chunk:
            raise OSError("USB serial port disconnected")
        return chunk

    def write(self, data):
        end = time.monotonic() + self.write_timeout
        view = memoryview(data)
        while view:
            remaining = end - time.monotonic()
            if remaining <= 0 or not select.select([], [self.fd], [], remaining)[1]:
                raise TimeoutError("USB serial write timed out")
            try:
                n = os.write(self.fd, view)
            except BlockingIOError:
                continue
            if not n:
                raise OSError("USB serial port disconnected")
            view = view[n:]
        return len(data)
