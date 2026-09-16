#!/usr/bin/env python3
"""bench — host collector for the one-board Photon 2 before/after benchmark.

Protocol: publications/photon2-csi-medium/NEXT-DATA.md (monad-knowledge).
Stdlib only, like atmn.py. Every command's raw bytes are saved with the host
monotonic arrival time of each chunk BEFORE anything is parsed, so the derived
numbers can be recomputed from the raw files with no board attached.

    python3 tools/bench.py PORT identify  --out DIR
    python3 tools/bench.py PORT timebase  --out DIR [--n 31 --ms 1000]
    python3 tools/bench.py PORT bench1    --out DIR --session s1 --seed 20260916
                                          [--pairs 10 --n 4096 --index 0x0
                                           --workload quiet]
    python3 tools/bench.py PORT track     --out DIR --verb phytrack --n 27 --ms 2200
                                          --label still-1
    python3 tools/bench.py -  summarize   --out DIR      (no port needed)

Files written under DIR/<session>/:
    <k>-<name>.raw        raw bytes as received (immutable evidence)
    <k>-<name>.chunks     one line per read(): "<t_mono>\t<nbytes>"
    <k>-<name>.txt        decoded transcript, one board line per line,
                          prefixed with the host arrival time of its last byte
    <k>-<name>.json       parsed result for that command
    session.json          identity, seed, order, UTC anchor, failures

Host time is time.monotonic() (seconds). A UTC anchor pairs one monotonic
reading with time.time() at session start.
"""
from __future__ import annotations

import argparse
import bisect
import hashlib
import json
import os
import random
import re
import select
import statistics
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent))
from atmn import open_port  # noqa: E402

RESET_MARKERS = (b"[monad] Device OS", b"monad-photon on RTL8721DM")
PROMPT = b"\n\r> "


# ----------------------------------------------------------------- transport
class Console:
    def __init__(self, port: str, baud: int = 115200):
        self.port = port
        self.baud = baud
        self.fd = open_port(port, baud)

    def close(self) -> None:
        os.close(self.fd)

    def drain(self, quiet: float = 0.3) -> bytes:
        """Swallow anything pending (a late prompt, boot noise)."""
        buf = bytearray()
        last = time.monotonic()
        while time.monotonic() - last < quiet:
            r, _, _ = select.select([self.fd], [], [], 0.05)
            if r:
                try:
                    chunk = os.read(self.fd, 65536)
                except BlockingIOError:
                    chunk = b""
                if chunk:
                    buf += chunk
                    last = time.monotonic()
        return bytes(buf)

    def run(
        self, cmd: str, end: bytes, timeout: float, quiet: float = 3.0
    ) -> dict[str, Any]:
        """Send cmd, collect until `end` is seen and the prompt follows, or
        until timeout / silence. Returns raw bytes and per-chunk timestamps."""
        chunks: list[tuple[float, int]] = []
        buf = bytearray()
        t_send = time.monotonic()
        os.write(self.fd, (cmd + "\r\n").encode())
        t_end_marker = None
        last = t_send
        timed_out = False
        while True:
            now = time.monotonic()
            if now - t_send > timeout:
                timed_out = True
                break
            r, _, _ = select.select([self.fd], [], [], 0.02)
            if r:
                try:
                    chunk = os.read(self.fd, 65536)
                except BlockingIOError:
                    chunk = b""
                if chunk:
                    t = time.monotonic()
                    buf += chunk
                    chunks.append((t, len(chunk)))
                    last = t
                    if t_end_marker is None and end in buf:
                        t_end_marker = t
                    if t_end_marker is not None and buf.endswith(PROMPT):
                        break
            elif buf and now - last > quiet:
                break
        return {
            "cmd": cmd,
            "t_send": t_send,
            "t_last_byte": last if buf else None,
            "t_end_marker": t_end_marker,
            "timed_out": timed_out,
            "raw": bytes(buf),
            "chunks": chunks,
        }


def lines_with_times(
    raw: bytes, chunks: list[tuple[float, int]]
) -> list[tuple[float | None, str]]:
    """Split the board output into lines and stamp each with the arrival time
    of the chunk that carried its last content byte."""
    offsets: list[int] = []
    times: list[float] = []
    acc = 0
    for t, n in chunks:
        acc += n
        offsets.append(acc)  # first offset NOT in this chunk
        times.append(t)
    out: list[tuple[float | None, str]] = []
    pos = 0
    text = raw.replace(b"\r\n", b"\n").replace(b"\n\r", b"\n")
    # map positions in `text` back to `raw` is lossy after the replace, so
    # walk raw directly instead.
    i = 0
    n = len(raw)
    start = 0
    while i < n:
        c = raw[i]
        if c in (0x0A, 0x0D):
            if i > start:
                last_byte = i - 1
                k = bisect.bisect_right(offsets, last_byte)
                out.append(
                    (
                        times[k] if k < len(times) else None,
                        raw[start:i].decode("utf-8", "replace"),
                    )
                )
            start = i + 1
        i += 1
    if start < n:
        k = bisect.bisect_right(offsets, n - 1)
        out.append(
            (
                times[k] if k < len(times) else None,
                raw[start:n].decode("utf-8", "replace"),
            )
        )
    del text, pos
    return out


def save(result: dict[str, Any], outdir: Path, name: str) -> Path:
    outdir.mkdir(parents=True, exist_ok=True)
    (outdir / f"{name}.raw").write_bytes(result["raw"])
    with (outdir / f"{name}.chunks").open("w") as f:
        for t, n in result["chunks"]:
            f.write(f"{t:.6f}\t{n}\n")
    lines = lines_with_times(result["raw"], result["chunks"])
    with (outdir / f"{name}.txt").open("w") as f:
        f.write(f"# cmd={result['cmd']} t_send={result['t_send']:.6f}\n")
        for t, s in lines:
            f.write(f"{'' if t is None else f'{t:.6f}'}\t{s}\n")
    return outdir / name


# --------------------------------------------------------------- parsing
KV = re.compile(r"(\w+)=(0x[0-9a-fA-F]+|-?\d+)")
ROW = re.compile(r"^C (\d+) ([0-9a-fA-F]{8})$")
RATE_LINE = re.compile(r"\[monad\] rate = (\d+) Hz")


def parse_capture(result: dict[str, Any], expected_n: int) -> dict[str, Any]:
    lines = lines_with_times(result["raw"], result["chunks"])
    header: dict[str, Any] | None = None
    t_header = None
    rows: dict[int, str] = {}
    dup = 0
    malformed = 0
    rate_line = None
    end_seen = False
    t_end = None
    reset = any(m in result["raw"] for m in RESET_MARKERS)
    for t, s in lines:
        if s.startswith("[monad] CAP") and "index=" in s:
            header = {
                k: (int(v, 16) if v.startswith("0x") else int(v))
                for k, v in KV.findall(s)
            }
            header["path"] = "direct" if s.startswith("[monad] CAPD") else "hal"
            t_header = t
            continue
        m = RATE_LINE.match(s)
        if m:
            rate_line = int(m.group(1))
            continue
        if s.endswith(" end") and s.startswith("[monad] CAP"):
            end_seen = True
            t_end = t
            continue
        if s.startswith("C "):
            m = ROW.match(s)
            if not m:
                malformed += 1
                continue
            idx = int(m.group(1))
            if idx in rows:
                dup += 1
            rows[idx] = m.group(2)
            continue
        if s.strip() in ("", ">") or s.startswith("ATMN="):
            continue
        # anything else is unexpected output
        malformed += 0  # counted separately below
    missing = [i for i in range(expected_n) if i not in rows]
    extra = [i for i in rows if i >= expected_n]
    if header and "rate" not in header and rate_line is not None:
        header["rate"] = rate_line
    out = {
        "cmd": result["cmd"],
        "header": header,
        "t_send": result["t_send"],
        "t_header": t_header,
        "t_end_marker": result["t_end_marker"],
        "t_end_line": t_end,
        "t_last_byte": result["t_last_byte"],
        "timed_out": result["timed_out"],
        "end_marker_seen": end_seen,
        "rows_valid": len(rows),
        "rows_expected": expected_n,
        "missing_count": len(missing),
        "missing_first": missing[:10],
        "duplicate_count": dup,
        "extra_count": len(extra),
        "malformed_count": malformed,
        "reset_banner_seen": reset,
        "raw_bytes": len(result["raw"]),
        "raw_sha256": hashlib.sha256(result["raw"]).hexdigest(),
    }
    ok = (
        header is not None
        and end_seen
        and not missing
        and not dup
        and not malformed
        and not reset
        and not result["timed_out"]
    )
    out["complete"] = ok
    if header and header.get("coreclk"):
        acq_s = header["cycles"] / header["coreclk"]
        out["acquisition_time_s"] = acq_s
        out["acquisition_rate_hz"] = header["n"] / acq_s if acq_s > 0 else None
        out["reported_rate_hz"] = header.get("rate")
    if result["t_end_marker"] is not None:
        out["complete_delivery_s"] = result["t_end_marker"] - result["t_send"]
        out["delivered_throughput_rows_per_s"] = len(rows) / out["complete_delivery_s"]
        if t_header is not None:
            out["export_interval_s"] = result["t_end_marker"] - t_header
    return out


# ---------------------------------------------------------------- commands
def usb_identity() -> dict[str, Any]:
    """Particle + Debug Probe USB identity from ioreg (macOS). Best effort."""
    try:
        txt = subprocess.run(
            ["ioreg", "-p", "IOUSB", "-l", "-w0"],
            capture_output=True,
            text=True,
            timeout=10,
        ).stdout
    except Exception as exc:  # noqa: BLE001
        return {"error": str(exc)}
    out: dict[str, Any] = {}
    # crude: find product/serial pairs
    prods = re.findall(r'"USB Product Name" = "([^"]+)"', txt)
    serials = re.findall(r'"USB Serial Number" = "([^"]+)"', txt)
    out["products"] = prods
    out["serials"] = serials
    for p, s in zip(prods, serials):
        if "Photon" in p:
            out["photon2_serial"] = s
        if "Debug Probe" in p:
            out["debug_probe_serial"] = s
    return out


def cmd_identify(con: Console, outdir: Path) -> dict[str, Any]:
    ident: dict[str, Any] = {
        "port": con.port,
        "baud": con.baud,
        "usb": usb_identity(),
        "utc": time.time(),
        "mono": time.monotonic(),
    }
    con.drain()
    for k, (verb, end) in enumerate(
        [
            ("ATMN=?", b"> "),
            ("ATMN=ip", b"> "),
            ("ATMN=dm", b"> "),
            ("ATMN=efuse", b"EFUSE end"),
        ]
    ):
        r = con.run(verb, end, timeout=10, quiet=1.5)
        save(
            r, outdir, f"id{k}-{verb.split('=')[1].split(',')[0].replace('?', 'help')}"
        )
        ident[verb] = [
            s
            for _, s in lines_with_times(r["raw"], r["chunks"])
            if s.strip() not in ("", ">")
        ]
    (outdir / "identity.json").write_text(json.dumps(ident, indent=2) + "\n")
    return ident


def cmd_timebase(con: Console, outdir: Path, n: int, ms: int) -> dict[str, Any]:
    """ATMN=ts prints the RTOS tick in ms per row at a requested period.
    Host arrival times give an independent elapsed-time reference. The slope
    of device ms against host s checks the tick-to-ms conversion; it does NOT
    check SysTick->LOAD against SystemCoreClock (that needs the `clk` verb)."""
    con.drain()
    r = con.run(
        f"ATMN=ts,0x560,0x564,{ms},{n}", b"TS end", timeout=n * ms / 1000 + 15, quiet=5
    )
    save(r, outdir, "timebase-ts")
    pts: list[tuple[float, int]] = []
    for t, s in lines_with_times(r["raw"], r["chunks"]):
        m = re.match(r"^T (\d+) ([0-9a-f]{8}) ([0-9a-f]{8})$", s)
        if m and t is not None:
            pts.append((t, int(m.group(1))))
    out: dict[str, Any] = {
        "cmd": r["cmd"],
        "rows": len(pts),
        "requested_n": n,
        "period_ms": ms,
        "raw_sha256": hashlib.sha256(r["raw"]).hexdigest(),
    }
    if len(pts) >= 3:
        hs = [p[0] for p in pts]
        ds = [p[1] for p in pts]
        h0, d0 = hs[0], ds[0]
        xs = [h - h0 for h in hs]
        ys = [d - d0 for d in ds]
        # least squares slope, device ms per host s
        mx = sum(xs) / len(xs)
        my = sum(ys) / len(ys)
        sxx = sum((x - mx) ** 2 for x in xs)
        slope: float | None = (
            sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx if sxx else None
        )
        resid: list[float] = (
            [y - (my + slope * (x - mx)) for x, y in zip(xs, ys)]
            if slope is not None
            else []
        )
        out.update(
            {
                "host_span_s": xs[-1],
                "device_span_ms": ys[-1],
                "slope_device_ms_per_host_s": slope,
                "ratio_endpoints": ys[-1] / xs[-1] if xs[-1] else None,
                "residual_ms_max_abs": max(abs(v) for v in resid) if resid else None,
                "device_intervals_ms": [ds[i + 1] - ds[i] for i in range(len(ds) - 1)],
            }
        )
    (outdir / "timebase.json").write_text(json.dumps(out, indent=2) + "\n")
    return out


def cmd_bench1(
    con: Console,
    outdir: Path,
    session: str,
    seed: int,
    pairs: int,
    n: int,
    index: str,
    workload: str,
    traffic: tuple[int, int] | None = None,
) -> dict[str, Any]:
    """Randomised HAL/direct pairs. `traffic=(count, period_ms)` starts the
    firmware's background gateway pinger (ATMN=bgping) before the warm-ups,
    reads its ledger after every pair, and stops it at the end; the ledger
    lines are the delivered-traffic evidence for the 'traffic' workload."""
    rng = random.Random(seed)
    order = [rng.choice([("hal", "direct"), ("direct", "hal")]) for _ in range(pairs)]
    verbs = {"hal": f"ATMN=cap,{index},{n}", "direct": f"ATMN=capd,{index},{n}"}
    ends = {"hal": b"CAP end", "direct": b"CAPD end"}
    trials: list[dict[str, Any]] = []
    warmups: list[dict[str, Any]] = []
    sess: dict[str, Any] = {
        "session": session,
        "seed": seed,
        "pairs": pairs,
        "n": n,
        "index": index,
        "workload": workload,
        "port": con.port,
        "baud": con.baud,
        "utc_anchor": time.time(),
        "mono_anchor": time.monotonic(),
        "order": order,
        "usb": usb_identity(),
        "trials": trials,
        "warmups": warmups,
    }
    con.drain()
    ip = con.run("ATMN=ip", b"> ", timeout=10, quiet=1.5)
    save(ip, outdir, "00-ip-before")
    sess["ip_before"] = [
        s
        for _, s in lines_with_times(ip["raw"], ip["chunks"])
        if s.startswith("[monad]")
    ]
    k = 1
    bg_lines: list[dict[str, Any]] = []
    sess["traffic"] = (
        {"count": traffic[0], "period_ms": traffic[1]} if traffic else None
    )
    sess["bgping"] = bg_lines
    if traffic:
        r = con.run(
            f"ATMN=bgping,{traffic[0]},{traffic[1]}", b"> ", timeout=10, quiet=1.5
        )
        save(r, outdir, f"{k:02d}-bgping-start")
        bg_lines.append(
            {
                "file": f"{k:02d}-bgping-start",
                "t": r["t_send"],
                "lines": [
                    s
                    for _, s in lines_with_times(r["raw"], r["chunks"])
                    if s.startswith("[monad]")
                ],
            }
        )
        k += 1
    # one unscored warm-up per mode, predeclared
    for mode in ("hal", "direct"):
        r = con.run(verbs[mode], ends[mode], timeout=90, quiet=5)
        name = f"{k:02d}-warmup-{mode}"
        save(r, outdir, name)
        p = parse_capture(r, n)
        p["file"] = name
        p["scored"] = False
        warmups.append(p)
        (outdir / f"{name}.json").write_text(json.dumps(p, indent=2) + "\n")
        k += 1
        con.drain(0.5)
    for pair_no, (first, second) in enumerate(order, start=1):
        for mode in (first, second):
            r = con.run(verbs[mode], ends[mode], timeout=90, quiet=5)
            name = f"{k:02d}-p{pair_no:02d}-{mode}"
            save(r, outdir, name)
            p = parse_capture(r, n)
            p.update(
                {
                    "file": name,
                    "pair": pair_no,
                    "mode": mode,
                    "scored": True,
                    "workload": workload,
                }
            )
            trials.append(p)
            (outdir / f"{name}.json").write_text(json.dumps(p, indent=2) + "\n")
            print(
                f"{name}: complete={p['complete']} acq={p.get('acquisition_time_s')} "
                f"deliv={p.get('complete_delivery_s')} rows={p['rows_valid']}",
                file=sys.stderr,
            )
            k += 1
            con.drain(0.5)
        if traffic:
            r = con.run("ATMN=bgping,stat", b"> ", timeout=10, quiet=1.5)
            save(r, outdir, f"{k:02d}-p{pair_no:02d}-bgping-stat")
            bg_lines.append(
                {
                    "file": f"{k:02d}-p{pair_no:02d}-bgping-stat",
                    "pair": pair_no,
                    "t": r["t_send"],
                    "lines": [
                        s
                        for _, s in lines_with_times(r["raw"], r["chunks"])
                        if s.startswith("[monad]")
                    ],
                }
            )
            k += 1
    if traffic:
        r = con.run("ATMN=bgping,stop", b"> ", timeout=10, quiet=1.5)
        save(r, outdir, f"{k:02d}-bgping-stop")
        k += 1
        time.sleep(1.0)
        r = con.run("ATMN=bgping,stat", b"> ", timeout=10, quiet=1.5)
        save(r, outdir, f"{k:02d}-bgping-final")
        bg_lines.append(
            {
                "file": f"{k:02d}-bgping-final",
                "t": r["t_send"],
                "lines": [
                    s
                    for _, s in lines_with_times(r["raw"], r["chunks"])
                    if s.startswith("[monad]")
                ],
            }
        )
        k += 1
    ip2 = con.run("ATMN=ip", b"> ", timeout=10, quiet=1.5)
    save(ip2, outdir, f"{k:02d}-ip-after")
    sess["ip_after"] = [
        s
        for _, s in lines_with_times(ip2["raw"], ip2["chunks"])
        if s.startswith("[monad]")
    ]
    sess["attempted"] = 2 + 2 * pairs
    sess["failures"] = sum(1 for t in trials if not t["complete"])
    (outdir / "session.json").write_text(json.dumps(sess, indent=2) + "\n")
    return sess


def cmd_clk(con: Console, outdir: Path, ms: int, repeats: int) -> dict[str, Any]:
    """ATMN=clk stamps cycles+ticks, sleeps, stamps again. The host gap between
    the two K lines is the independent reference for delta_cycles/coreclk."""
    con.drain()
    runs: list[dict[str, Any]] = []
    for i in range(repeats):
        r = con.run(
            f"ATMN=clk,{ms}", b"CLK delta_cycles", timeout=ms / 1000 + 15, quiet=3
        )
        name = f"clk-{i:02d}"
        save(r, outdir, name)
        lines = lines_with_times(r["raw"], r["chunks"])
        hdr = next((s for _, s in lines if s.startswith("[monad] CLK coreclk")), None)
        ks = [(t, s) for t, s in lines if s.startswith("K ")]
        endl = next((s for _, s in lines if s.startswith("[monad] CLK delta")), None)
        one: dict[str, Any] = {
            "file": name,
            "header": hdr,
            "end": endl,
            "raw_sha256": hashlib.sha256(r["raw"]).hexdigest(),
        }
        if hdr and len(ks) == 2 and ks[0][0] is not None and ks[1][0] is not None:
            consts = {k: int(v) for k, v in KV.findall(hdr)}
            c0, t0 = int(ks[0][1].split()[2]), int(ks[0][1].split()[3])
            c1, t1 = int(ks[1][1].split()[2]), int(ks[1][1].split()[3])
            dcyc = (c1 - c0) & 0xFFFFFFFF
            one.update(
                {
                    "coreclk": consts.get("coreclk"),
                    "systick_load": consts.get("systick_load"),
                    "tick_hz": consts.get("tick_hz"),
                    "sleep_ms": consts.get("sleep_ms"),
                    "device_delta_cycles": dcyc,
                    "device_delta_ticks": t1 - t0,
                    "device_delta_s": (
                        dcyc / consts["coreclk"] if consts.get("coreclk") else None
                    ),
                    "host_delta_s": ks[1][0] - ks[0][0],
                    "load_over_coreclk_ms": (
                        (consts["systick_load"] + 1) * 1000 / consts["coreclk"]
                        if consts.get("coreclk")
                        else None
                    ),
                }
            )
            if one["device_delta_s"]:
                one["ratio_device_over_host"] = (
                    one["device_delta_s"] / one["host_delta_s"]
                )
        runs.append(one)
        con.drain(0.3)
    ratios = [
        x["ratio_device_over_host"] for x in runs if x.get("ratio_device_over_host")
    ]
    out: dict[str, Any] = {
        "cmd": f"ATMN=clk,{ms}",
        "repeats": repeats,
        "runs": runs,
        "ratio_device_over_host": q(ratios),
    }
    (outdir / "clk.json").write_text(json.dumps(out, indent=2) + "\n")
    return out


def cmd_track(
    con: Console, outdir: Path, verb: str, n: int, ms: int, label: str, extra: str
) -> dict[str, Any]:
    """phytrack (legacy, no device timestamps) or rssitrack (device timestamps,
    call duration, rc, mode). Host arrival intervals are recorded for both;
    device intervals only where the row carries t_ms."""
    con.drain()
    cmd = f"ATMN={verb},{n},{ms}" + (f",{extra}" if extra else "")
    end = verb.upper().encode() + b" end"
    r = con.run(cmd, end, timeout=n * ms / 1000 + 30, quiet=max(5.0, ms / 1000 * 2))
    name = f"track-{label}"
    save(r, outdir, name)
    lines = lines_with_times(r["raw"], r["chunks"])
    rows = [(t, s) for t, s in lines if s.startswith("R ")]
    hdr = next((s for _, s in lines if s.startswith("[monad] ") and "n=" in s), None)
    endl = next(
        (
            s
            for _, s in lines
            if s.startswith("[monad] ")
            and s.rstrip().endswith("end")
            or (s.startswith("[monad] ") and " end " in s)
        ),
        None,
    )
    out: dict[str, Any] = {
        "cmd": cmd,
        "verb": verb,
        "label": label,
        "rows": len(rows),
        "requested_n": n,
        "period_ms": ms,
        "utc_anchor": time.time(),
        "mono_anchor": time.monotonic(),
        "t_send": r["t_send"],
        "timed_out": r["timed_out"],
        "reset_banner_seen": any(m in r["raw"] for m in RESET_MARKERS),
        "raw_bytes": len(r["raw"]),
        "raw_sha256": hashlib.sha256(r["raw"]).hexdigest(),
        "banner": hdr,
        "end_line": endl,
        "header": next((s for _, s in lines if s.startswith("H ")), None),
        "host_arrivals": [t for t, _ in rows],
        "lines": [s for _, s in rows],
    }
    if rows:
        out["bytes_per_row_mean"] = sum(len(s) + 2 for _, s in rows) / len(rows)
    if len(rows) >= 2:
        stamped = [t for t, _ in rows if t is not None]
        iv = [stamped[i + 1] - stamped[i] for i in range(len(stamped) - 1)]
        out["host_interval_s"] = q(iv)
    if verb == "rssitrack" and rows:
        cols = [s.split() for _, s in rows]
        t_ms = [int(c[2]) for c in cols if len(c) > 6]
        dt_cyc = [int(c[3]) for c in cols if len(c) > 6]
        rc = [int(c[4]) for c in cols if len(c) > 6]
        ready = [int(c[5]) for c in cols if len(c) > 6]
        rssi = [int(c[6]) for c in cols if len(c) > 6]
        consts = {k: int(v) for k, v in KV.findall(hdr)} if hdr else {}
        cc = consts.get("coreclk")
        div = [t_ms[i + 1] - t_ms[i] for i in range(len(t_ms) - 1)]
        out["device"] = {
            "mode": consts.get("mode"),
            "coreclk": cc,
            "interval_ms": q([float(v) for v in div]),
            "late_intervals_over_1p5x": sum(1 for v in div if v > 1.5 * ms),
            "call_duration_us": q([c * 1e6 / cc for c in dt_cyc]) if cc else None,
            "rc_nonzero": sum(1 for v in rc if v != 0),
            "ready_zero": sum(1 for v in ready if v == 0),
            "rssi": q([float(v) for v in rssi]),
            "rssi_invalid": sum(1 for v in rssi if v >= 0 or v < -120),
            "end_counters": {k: int(v) for k, v in KV.findall(endl)} if endl else None,
        }
    (outdir / f"{name}.json").write_text(json.dumps(out, indent=2) + "\n")
    return out


# --------------------------------------------------------------- summary
def q(xs: list[float]) -> dict[str, Any] | None:
    if not xs:
        return None
    s = sorted(xs)
    med = statistics.median(s)
    if len(s) >= 4:
        qs = statistics.quantiles(s, n=4)
        q1, q3 = qs[0], qs[2]
    else:
        q1, q3 = s[0], s[-1]
    return {"n": len(s), "median": med, "q1": q1, "q3": q3, "min": s[0], "max": s[-1]}


def cmd_summarize(root: Path) -> dict[str, Any]:
    sessions: list[dict[str, Any]] = []
    out: dict[str, Any] = {"root": str(root), "sessions": sessions}
    for sdir in sorted(
        p for p in root.iterdir() if p.is_dir() and (p / "session.json").exists()
    ):
        sess = json.loads((sdir / "session.json").read_text())
        trials = sess["trials"]
        by_pair: dict[int, dict[str, dict[str, Any]]] = {}
        for t in trials:
            by_pair.setdefault(t["pair"], {})[t["mode"]] = t
        complete_pairs = [
            p
            for p in by_pair.values()
            if len(p) == 2 and p["hal"]["complete"] and p["direct"]["complete"]
        ]

        def col(mode: str, key: str) -> list[float]:
            return [
                p[mode][key] for p in complete_pairs if p[mode].get(key) is not None
            ]

        ratios_acq = [
            p["hal"]["acquisition_time_s"] / p["direct"]["acquisition_time_s"]
            for p in complete_pairs
        ]
        ratios_del = [
            p["hal"]["complete_delivery_s"] / p["direct"]["complete_delivery_s"]
            for p in complete_pairs
        ]
        s = {
            "session": sess["session"],
            "workload": sess["workload"],
            "seed": sess["seed"],
            "attempted_commands": sess.get("attempted"),
            "scored_trials": len(trials),
            "failed_trials": sum(1 for t in trials if not t["complete"]),
            "complete_pairs": len(complete_pairs),
            "pairs_requested": sess["pairs"],
            "hal": {
                k: q(col("hal", k))
                for k in (
                    "acquisition_time_s",
                    "acquisition_rate_hz",
                    "complete_delivery_s",
                    "delivered_throughput_rows_per_s",
                    "export_interval_s",
                    "raw_bytes",
                )
            },
            "direct": {
                k: q(col("direct", k))
                for k in (
                    "acquisition_time_s",
                    "acquisition_rate_hz",
                    "complete_delivery_s",
                    "delivered_throughput_rows_per_s",
                    "export_interval_s",
                    "raw_bytes",
                )
            },
            "paired_ratio_hal_over_direct_acquisition_time": q(ratios_acq),
            "paired_ratio_hal_over_direct_complete_delivery": q(ratios_del),
            "completeness": {
                "missing_rows_total": sum(t["missing_count"] for t in trials),
                "duplicate_rows_total": sum(t["duplicate_count"] for t in trials),
                "malformed_rows_total": sum(t["malformed_count"] for t in trials),
                "end_marker_missing": sum(
                    1 for t in trials if not t["end_marker_seen"]
                ),
                "timeouts": sum(1 for t in trials if t["timed_out"]),
                "reset_banners": sum(1 for t in trials if t["reset_banner_seen"]),
            },
            "ip_before": sess.get("ip_before"),
            "ip_after": sess.get("ip_after"),
        }
        sessions.append(s)
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument(
        "action",
        choices=["identify", "timebase", "clk", "bench1", "track", "summarize"],
    )
    ap.add_argument("--repeats", type=int, default=5)
    ap.add_argument(
        "--traffic",
        default="",
        help="COUNT,PERIOD_MS for the bgping workload (bench1 only)",
    )
    ap.add_argument("--out", required=True)
    ap.add_argument("--session", default="s1")
    ap.add_argument("--seed", type=int, default=20260916)
    ap.add_argument("--pairs", type=int, default=10)
    ap.add_argument("--n", type=int, default=4096)
    ap.add_argument("--ms", type=int, default=1000)
    ap.add_argument("--index", default="0x0")
    ap.add_argument("--workload", default="quiet")
    ap.add_argument("--verb", default="phytrack")
    ap.add_argument("--label", default="block")
    ap.add_argument("--extra", default="")
    ap.add_argument("--baud", type=int, default=115200)
    a = ap.parse_args()
    root = Path(a.out)
    if a.action == "summarize":
        res = cmd_summarize(root)
        (root / "summary.json").write_text(json.dumps(res, indent=2) + "\n")
        print(json.dumps(res, indent=2))
        return 0
    outdir = root / a.session
    outdir.mkdir(parents=True, exist_ok=True)
    con = Console(a.port, a.baud)
    try:
        if a.action == "identify":
            res = cmd_identify(con, outdir)
        elif a.action == "timebase":
            res = cmd_timebase(con, outdir, a.n, a.ms)
        elif a.action == "clk":
            res = cmd_clk(con, outdir, a.ms, a.repeats)
        elif a.action == "bench1":
            traffic = None
            if a.traffic:
                c, p = a.traffic.split(",")
                traffic = (int(c), int(p))
            res = cmd_bench1(
                con,
                outdir,
                a.session,
                a.seed,
                a.pairs,
                a.n,
                a.index,
                a.workload,
                traffic,
            )
        else:
            res = cmd_track(con, outdir, a.verb, a.n, a.ms, a.label, a.extra)
    finally:
        con.close()
    print(
        json.dumps(
            {
                k: v
                for k, v in res.items()
                if k
                not in (
                    "trials",
                    "warmups",
                    "lines",
                    "host_arrivals",
                    "device_intervals_ms",
                )
            },
            indent=2,
        )
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
