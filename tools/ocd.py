#!/usr/bin/env python3
"""ocd — send commands to a running OpenOCD over its Tcl RPC port (6666).

    python3 tools/ocd.py "poll" "reg pc"
    python3 tools/ocd.py -t 120 "rtl872x_flash_write_bin /abs/deviceos.bin 0x08060000"

Each command is sent with the Tcl RPC terminator (0x1a) and its reply printed.
Prefer this to `telnet 4444` from scripts: no prompt noise, no telnet negotiation.
"""
import argparse
import socket
import sys

TERM = b"\x1a"


def run(cmds: list[str], host: str, port: int, timeout: float) -> int:
    s = socket.create_connection((host, port), timeout=timeout)
    rc = 0
    try:
        for c in cmds:
            s.sendall(c.encode() + TERM)
            buf = b""
            while not buf.endswith(TERM):
                chunk = s.recv(65536)
                if not chunk:
                    break
                buf += chunk
            out = (
                buf[:-1].decode("utf-8", "replace")
                if buf.endswith(TERM)
                else buf.decode("utf-8", "replace")
            )
            print(f"> {c}")
            if out.strip():
                print(out.rstrip())
    except socket.timeout:
        print("!! timeout waiting for OpenOCD reply", file=sys.stderr)
        rc = 2
    finally:
        s.close()
    return rc


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("cmds", nargs="+")
    ap.add_argument("--host", default="localhost")
    ap.add_argument("--port", type=int, default=6666)
    ap.add_argument("-t", "--timeout", type=float, default=15.0)
    a = ap.parse_args()
    return run(a.cmds, a.host, a.port, a.timeout)


if __name__ == "__main__":
    raise SystemExit(main())
