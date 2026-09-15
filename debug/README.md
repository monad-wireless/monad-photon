# Debugging the Photon 2

Two things worth knowing before anything else.

**The register hunt needs no firmware of ours.** A stock Photon 2 on Particle's
own image brings the Wi-Fi radio up, and the WLAN block is memory-mapped at
`0x40080000`. With SWD attached you halt the core and read baseband registers
against firmware you did not write and did not flash. Zero risk, reversible.

**Flashing over SWD is a solved problem.** Particle ships a tested OpenOCD
script with a full flash loader — `scripts/rtl872x.tcl` in the Particle
`device-os` repository. This repo does **not** redistribute it (it is Particle's
work under Particle's license). Fetch it yourself and drop the two files into
`debug/particle/` (which is gitignored for exactly this reason):

```bash
mkdir -p debug/particle
# from a device-os checkout:
cp <device-os>/build/arm/tools/openocd/scripts/rtl872x.tcl debug/particle/
cp <device-os>/build/arm/tools/openocd/scripts/flash.sh    debug/particle/
```

Our thin wrapper (`debug/openocd/monad-hunt.cfg`) and the GDB scripts under
`debug/gdb/` are ours and are included. I originally hand-wrote a target config
from the datasheet; Particle's is better, so we drive theirs.

## What you need

**A CMSIS-DAP probe.** That is the only hardware requirement beyond a USB cable.

| Option | Notes |
|---|---|
| **Particle Debugger** | DAPLink/CMSIS-DAP. Officially supports Gen 4 (P2, Photon 2). **Discontinued**, but works if you have one. Ships a 10-pin ribbon and a USB-TTL serial port |
| **Raspberry Pi Debug Probe** | CMSIS-DAP, SWD + UART in one device, ~€12. The `pi5` profile already names it |
| **Generic CMSIS-DAP / DAPLink** | What Particle now recommends. NanoDAP, Pitaya-Link, MuseLab. €10–25 |
| Pi Pico + `debugprobe` firmware | Same thing, cheapest |
| J-Link | Works, but change the interface line |

Software, both installed: OpenOCD 0.12.0 and `arm-none-eabi-gdb` 17.2.

## Wiring

SWD is on the ordinary breakout pins, so no 1.27 mm adapter is needed.

Both of the Debug Probe's ports are 3-pin JST-SH, and both supplied cables use
the same three colours: **orange = TX/SC**, **black = GND**, **yellow = RX/SD**.
Colour alone therefore does not say which port a wire came from — the port does.

| Photon 2 | Signal | MCU pin | Probe port | Pad | Wire |
|---|---|---|---|---|---|
| **D7** | SWDIO | PA[27] | **D** — debug | `SD` | yellow |
| **D6** | SWCLK | PB[3] | **D** — debug | `SC` | orange |
| GND | ground | — | either | `GND` | black |
| D8 | Serial1 TX (LOGUART) | PA[7] | **U** — UART | `RX` | yellow |
| D9 | Serial1 RX (LOGUART) | PA[8] | **U** — UART | `TX` | orange |
| USB | power | — | — | — | — |

Note the UART crossover: the probe's `RX` goes to the board's TX pin.

Diagram, generated from `wiring-photon2-swd.yml` in the vault's figures
directory: `_attachments/figures/fig-photon2-swd-wiring.png`.

**On the header**, SWDIO and SWCLK are the only debug signals — **no SWO and no
VTREF there**. So no ITM trace, and the probe cannot sense target voltage. That
is a fact about the header, not about the part: VTREF and RESET do exist, but
only on the 10-pin connector. SWO exists on neither.

> **Do not wire the probe's 3V3.** Power the board from its own USB. Particle is
> explicit that the P2 must be powered externally, and that a board which seems
> to come up on debugger power alone has too little to program reliably.

### The 10-pin connector is populated on the Photon 2

Confirmed on the bench board, 2026-08-25. It sits on top of the module and it is
the standard ARM Cortex Debug footprint, 2x5 at 1.27 mm pitch.

| Pin | Standard | On the Photon 2 |
|---|---|---|
| 1 | VTREF | 3V3 (through 1k + diode on the reference design) |
| 2 | SWDIO | D7 / PA[27] |
| 3 | GND | GND |
| 4 | SWCLK | D6 / PB[3] |
| 5 | GND | GND |
| 6 | SWO | **not listed by the datasheet** |
| 7 | KEY | no contact |
| 8 | NC | — |
| 9 | GNDDetect | GND |
| 10 | nRESET | RST |

Two independent sources agree on that numbering: the Photon 2 datasheet's SWD
section, and `CONN1` on `particle-iot/p2-reference-design`, sheet "SWD and
Headers". Neither lists SWO.

Ring pin 1 out to the 0.1 in header before trusting the table. Every signal on
the connector also appears on the header, so a continuity check settles it.

The Debug Probe cannot plug into it. It presents a 3-pin JST-SH port, so
reaching the connector needs a "10-pin 2x5 socket-socket 1.27 mm" cable
(Adafruit 1675) plus an SWD 1.27 mm breakout board (Adafruit 2743), whose pads
are labelled `VREF`, `SWIO`, `CLK`, `/RST`, `GND`. Particle's passive
debugger-adapter board is an optional substitute for the breakout.

**Prefer the header anyway.** D6 and D7 carry the identical two signals to the
identical MCU pins, with no cable and no breakout. The connector is worth the
parts only when those header pins are needed elsewhere, or when nRESET must be
driven as a wire — and `rtl872x.tcl` does not need that, because it resets
through `cortex_m reset_config sysresetreq`.

## Session

```bash
openocd -f interface/cmsis-dap.cfg -c "transport select swd" \
        -f debug/particle/rtl872x.tcl \
        -f debug/openocd/monad-hunt.cfg
```

Then from another shell, `telnet localhost 4444`:

```
wlan_gated                 # is the WLAN block even powered? RUN THIS FIRST
halt
wlan_live 0x800 0x2000     # strike off free-running registers
wlan_dump 0x800 0x2000     # dump in tools/regdiff.py format
```

`wlan_live` reads every word twice back to back and reports only those that
differ. A register changing between two adjacent reads is a counter or a timer
and leaves the candidate list immediately — no static-versus-moving capture, no
analysis pass. Run it before anything else.

`wlan_gated` exists because an unpowered block reads as plausible-looking
rubbish, which is the easiest way to waste a session.

### GDB, for watchpoints and symbols

```bash
arm-none-eabi-gdb -x debug/gdb/attach.gdb
```

```
source debug/gdb/regdump.gdb
regwatch 0x810
continue
```

A **hardware watchpoint** makes the silicon report when the baseband writes a
register. That answers "does the PHY write here, and when relative to a frame"
directly, where polling can only infer it — and inference is exactly what the
synchronisation problem makes unreliable. KM4 has 4 watchpoints, 8 breakpoints.

| Watchpoint behaviour | Meaning |
|---|---|
| fires continuously | a counter — reject it |
| fires in bursts at frame arrival | interesting, look harder |
| never fires | the baseband does not write here |

## One format, three producers

All three emit an identical line format, so `tools/regdiff.py` reads any of them
interchangeably. All three were tested without hardware.

| Producer | Command |
|---|---|
| firmware | `ATMN=dump,0` |
| GDB | `regdump 0x800 0x2000` |
| OpenOCD | `wlan_dump 0x800 0x2000` |

```
R 0810 deadbeef 00000001 00000002 ffffffff
```

## What Particle's script settles

Two unknowns I had documented are simply gone:

- **The DAP ID is `0x6ba02477`.** My config accepted any ID.
- **`target create ... cortex_m -dap ...` takes no `-ap-num`.** I first wrote here
  that this puts KM4 on the default access port. **That was wrong.** On
  2026-09-15 the examine step reported `Cortex-M23 r1p0`, which is **KM0**. The
  Wi-Fi driver runs on KM4 (Cortex-M33), so the default target is not the core
  the register hunt cares about. **KM4 is on access port 2** (found 2026-09-15
  by reading the AP ID registers at the DP level and the CPUID through each):

  | AP | IDR | BASE | CPUID via it | Core |
  |---|---|---|---|---|
  | 0 | `0x54770002` (APB-AP) | `0x80000003` | `0x721cd200` | KM0, Cortex-M23 |
  | 1 | `0x84770001` (AHB-AP) | `0xe00ff003` | `0x721cd200` | KM0 again (alias) |
  | 2 | `0x84770001` (AHB-AP) | `0xe00ff003` | **`0x721fd220`** | **KM4** |
  | 3 | `0x54770002` (APB-AP) | — | — | not tried |

  ```
  target create rtl872x.km4 cortex_m -endian little -dap rtl872x.dap -ap-num 2
  ```
  examines and runs alongside the default target. `dap apreg <n> 0xFC` is safe
  (a DP-level register read); `dap info` is not (it walks ROM tables through the
  bus). The 6.2.1 image links `rtl8721d_query_rx_phy_status` at `0x020ca3ac`,
  the breakpoint the frame-synchronous phy-status read (R3) would use.

> **Do not read the WLAN block from the debugger.** On 2026-09-15 a single
> `mdw 0x40083000` through KM0's access port stalled the AP ("stalled AP
> operation, issuing ABORT"). After that the DAP stayed dead: `init` could not
> find a MEM-AP, a DP ABORT and a `CDBGRSTREQ` pulse did not clear it, and only a
> power cycle of the board recovers it. This is the same failure the `dap info`
> warning describes. The WLAN window (`0x40080000`–`0x400fffff`) is safe only
> from KM4 firmware with power save off, which is what the `ATMN` verbs do. The
> `wlan_*` procs in `monad-hunt.cfg` are therefore retired; they are kept for the
> record.

It also provides, ready to call:

```
rtl872x_flash_read_id      rtl872x_flash_dump       rtl872x_flash_erase_all
rtl872x_flash_write_bin    rtl872x_flash_read       rtl872x_flash_erase_sector
rtl872x_read_efuse_mac     rtl872x_wdg_reset
openocd_read_register      openocd_write_register   openocd_print_memory
```

## Flashing

Particle's own `flash.sh` is the pattern:

```bash
openocd -f interface/cmsis-dap.cfg -c "transport select swd" \
    -f debug/particle/rtl872x.tcl \
    -c init -c "reset halt" \
    -c "rtl872x_flash_write_bin <image.bin> <address>" \
    -c "rtl872x_wdg_reset" -c shutdown
```

Untested by us. Two cautions.

> **Two writes are unrecoverable, and one of them is a proc listed above.**
> Never call `rtl872x_flash_erase_all` on this part, and never write anything to
> address `0x0`. Particle's instruction is literal: "Do not chip erase the
> RTL872x under any circumstances." Address `0x0` holds `prebootloader-mbr`,
> which is encrypted and unique per device and carries the secure-boot keys.
> Erase or overwrite it and the device can never be programmed or booted again —
> ISP included.

> **Flashing replaces Particle's bootloader.** The recovery route is
> **D8 = PA[7] = UART_DOWNLOAD**: pull D8 to GND, reset, and the mask ROM takes
> a download over LOGUART (AN0400 §10.3). Confirm that works on your board
> before the first write, and never flash your last working unit.

> The address matters. `km0_km4_image2_mp.bin` is the combined image; the
> bootloader is separate. Get the offsets from the SDK's image tool, not from
> memory.

## Order of operations

Attach first, flash second. Attaching is reversible and answers the central
question — *does the baseband ever expose a channel estimate* — better than our
firmware can.
