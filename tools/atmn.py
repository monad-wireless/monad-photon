#!/usr/bin/env python3
"""atmn — talk to the monad-photon ATMN console over the Debug Probe UART.

Stdlib only (termios), because the bench Macs have no pyserial. One command per
call, output captured until the verb's own end marker or a timeout.

    python3 tools/atmn.py PORT "ATMN=?"                    # print reply
    python3 tools/atmn.py PORT "ATMN=cap,0x0,4096" -o f.txt --end "CAP end" -t 30

The board terminates lines with \\n\\r. Lines are normalised to \\n on output.
"""
import argparse
import os
import select
import sys
import termios
import time


def open_port(path: str, baud: int = 115200) -> int:
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    attrs = termios.tcgetattr(fd)
    speed = getattr(termios, f"B{baud}")
    attrs[0] = 0  # iflag: raw
    attrs[1] = 0  # oflag
    attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL  # cflag
    attrs[3] = 0  # lflag: raw
    attrs[4] = speed
    attrs[5] = speed
    attrs[6][termios.VMIN] = 0
    attrs[6][termios.VTIME] = 0
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    termios.tcflush(fd, termios.TCIOFLUSH)
    return fd


def talk(fd: int, cmd: str, end: str | None, timeout: float, quiet: float) -> str:
    """Send cmd, collect until `end` appears, or until `quiet` s of silence
    after at least one byte, or until `timeout` s overall."""
    if cmd:
        os.write(fd, (cmd + "\r\n").encode())
    buf = bytearray()
    t0 = time.monotonic()
    last = t0
    while True:
        now = time.monotonic()
        if now - t0 > timeout:
            break
        r, _, _ = select.select([fd], [], [], 0.05)
        if r:
            try:
                chunk = os.read(fd, 65536)
            except BlockingIOError:
                chunk = b""
            if chunk:
                buf += chunk
                last = now
                if end and end.encode() in buf:
                    # drain the trailing newline
                    time.sleep(0.05)
                    try:
                        buf += os.read(fd, 65536)
                    except BlockingIOError:
                        pass
                    break
        elif buf and now - last > quiet:
            break
    return (
        buf.decode("utf-8", "replace")
        .replace("\n\r", "\n")
        .replace("\r\n", "\n")
        .replace("\r", "\n")
    )


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("cmd", nargs="?", default="")
    ap.add_argument("-o", "--out")
    ap.add_argument("--end", help="end marker substring (e.g. 'CAP end')")
    ap.add_argument("-t", "--timeout", type=float, default=10.0)
    ap.add_argument(
        "-q",
        "--quiet",
        type=float,
        default=1.0,
        help="stop after this many seconds of silence",
    )
    ap.add_argument("--baud", type=int, default=115200)
    a = ap.parse_args()

    fd = open_port(a.port, a.baud)
    try:
        text = talk(fd, a.cmd, a.end, a.timeout, a.quiet)
    finally:
        os.close(fd)
    if a.out:
        with open(a.out, "w") as f:
            f.write(text)
        print(f"{len(text)} bytes -> {a.out}", file=sys.stderr)
        print("\n".join(text.splitlines()[:12]))
        if len(text.splitlines()) > 12:
            print(f"... ({len(text.splitlines())} lines)")
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
