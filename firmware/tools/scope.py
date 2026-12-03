#!/usr/bin/env python3
"""Talk to the fosscope USB shell.

  scope.py stat               run one command, print the reply
  scope.py                    interactive, one command per line
  scope.py speed [kbytes]     measure host-side throughput with spew
  scope.py shot [file.png]    save the screen, default fosscope-<time>.png
  scope.py --port /dev/ttyACM1 ...

Exit status is 1 when the scope answers "err". Standard library only.
"""
import argparse
import glob
import os
import select
import struct
import sys
import termios
import time
import zlib

VID, PID = "1209", "0001"
PRODUCT = "DSO-152 fosscope"
REPLY_TIMEOUT = 10.0


def find_port():
    for tty in sorted(glob.glob("/sys/class/tty/ttyACM*")):
        dev = os.path.realpath(os.path.join(tty, "device", ".."))
        try:
            ids = [open(os.path.join(dev, f)).read().strip() for f in ("idVendor", "idProduct", "product")]
        except OSError:
            continue
        if ids == [VID, PID, PRODUCT]:
            return "/dev/" + os.path.basename(tty)
    return None


class Scope:
    def __init__(self, port):
        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
        attrs = termios.tcgetattr(self.fd)
        attrs[0] = 0                                   # iflag
        attrs[1] = 0                                   # oflag
        attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL | termios.HUPCL
        attrs[3] = 0                                   # lflag, raw
        attrs[6][termios.VMIN] = 0
        attrs[6][termios.VTIME] = 0
        termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        self.buf = b""
        self.drain()

    def drain(self):
        while select.select([self.fd], [], [], 0.05)[0]:
            if not os.read(self.fd, 4096):
                break
        self.buf = b""

    def readline(self, timeout=REPLY_TIMEOUT):
        deadline = time.monotonic() + timeout
        while b"\n" not in self.buf:
            left = deadline - time.monotonic()
            if left <= 0 or not select.select([self.fd], [], [], left)[0]:
                raise TimeoutError("no reply from the scope")
            self.buf += os.read(self.fd, 65536)
        line, self.buf = self.buf.split(b"\n", 1)
        return line.rstrip(b"\r").decode(errors="replace")

    def command(self, text, echo=print):
        """Send one command line and return (ok, error text)."""
        os.write(self.fd, text.encode() + b"\n")
        while True:
            line = self.readline()
            if line == "ok":
                return True, None
            if line.startswith("err"):
                return False, line[4:]
            echo(line)


def speed(scope, kbytes):
    os.write(scope.fd, f"spew {kbytes}\n".encode())
    want = kbytes * 1024
    got = 0
    t0 = time.monotonic()
    deadline = t0 + 60
    while got < want and time.monotonic() < deadline:
        if select.select([scope.fd], [], [], 1.0)[0]:
            got += len(os.read(scope.fd, 65536))
    dt = time.monotonic() - t0
    scope.drain()
    print(f"{got} bytes in {dt:.3f} s, {got / dt / 1024:.0f} KiB/s")


def write_png(path, w, h, rgb565):
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        for (c,) in struct.iter_unpack("<H", rgb565[y * w * 2:(y + 1) * w * 2]):
            r, g, b = c >> 11, (c >> 5) & 63, c & 31
            rows += bytes((r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2))

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(bytes(rows), 9)))
        f.write(chunk(b"IEND", b""))


def shot(scope, path):
    os.write(scope.fd, b"shot\n")
    head = scope.readline().split()
    if head[:1] != ["shot"]:
        sys.exit(f"unexpected reply: {' '.join(head)}")
    w, h, n = (int(v) for v in head[1:4])
    deadline = time.monotonic() + REPLY_TIMEOUT
    while len(scope.buf) < n:
        if time.monotonic() > deadline or not select.select([scope.fd], [], [], 1.0)[0]:
            sys.exit("screenshot timed out")
        scope.buf += os.read(scope.fd, 65536)
    pixels, scope.buf = scope.buf[:n], scope.buf[n:]
    if scope.readline() != "ok":
        sys.exit("screenshot did not end with ok")
    path = path or time.strftime("fosscope-%Y%m%d-%H%M%S.png")
    write_png(path, w, h, pixels)
    print(path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port", help="serial device, found by USB ID if omitted")
    ap.add_argument("words", nargs="*", help="command and arguments")
    a = ap.parse_args()

    port = a.port or find_port()
    if not port:
        sys.exit("no fosscope serial port found, is the scope on and plugged in?")
    scope = Scope(port)

    if a.words[:1] == ["shot"]:
        shot(scope, a.words[1] if len(a.words) > 1 else None)
        return
    if a.words[:1] == ["speed"]:
        speed(scope, int(a.words[1]) if len(a.words) > 1 else 1024)
        return
    if a.words:
        ok, err = scope.command(" ".join(a.words))
        if not ok:
            sys.exit(f"err {err}")
        return

    print(f"connected on {port}, Ctrl-D to quit")
    for line in sys.stdin:
        if not line.strip():
            continue
        ok, err = scope.command(line.strip())
        print("ok" if ok else f"err {err}")


if __name__ == "__main__":
    main()
