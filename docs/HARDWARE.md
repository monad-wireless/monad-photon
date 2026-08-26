# Hardware notes

## Verified from documents

From `UM0401 RTL872xD Datasheet v2.6` (ships in the SDK under `doc/`):

| Property | Value |
|---|---|
| Wi-Fi | 802.11 a/b/g/n, 1x1 (1T1R), 2.4 GHz + 5 GHz |
| Bandwidth | 20 MHz / 40 MHz, up to MCS7 |
| Antenna | Diversity — one chain, selectable ports |
| Bluetooth | BLE 5.0, central + peripheral, 8 dBm high-power |
| BLE/Wi-Fi | Shared PA and shared antenna, internal PTA arbitration |
| KM4 | Cortex-M33 compatible, up to 200 MHz, FPU, DSP, TrustZone-M |
| KM0 | Cortex-M23 compatible, up to 20 MHz |
| Debug | SWD, with debug-port protection and prohibition modes |

From the Photon 2 datasheet: 3 MB RAM available to applications, 2 MB
application flash plus a 2 MB flash filesystem, integrated PCB antenna, U.FL
connector, and an integrated RF switch. SWD is on the 10-pin micro JTAG
connector.

From `component/soc/realtek/amebad/fwlib/include/hal_platform_rtl.h`:

```c
#define WIFI_REG_BASE   0x40080000
```

The WLAN block is directly memory-mapped. That is what makes the register
sweep possible without a driver call.

## Two antenna selectors, not one

This catches people.

- **`mp_ant_tx a|b|ab`** selects the *chip's* antenna-diversity path.
- **The board's RF switch** selects the *physical* antenna — PCB trace or
  U.FL connector.

They are different mechanisms. Setting the first correctly while the second
points at an unconnected U.FL costs most of the link budget, silently.

`device-os` holds the board knowledge in `hal/src/rtl872x/radio_common.h`,
which exposes `selectRadioAntenna()`, `initRadioAntenna()` and friends over a
`radio_antenna_type`. The setting is persisted in Particle's DCT.

**This firmware does not drive the RF switch.** Until it does, either accept
whatever state the previous firmware left the switch in, or read
`radio_common.h` and its implementation, find the GPIO, and add it to
`monad_config.h`. Treat the GPIO number as unknown until you have read the
implementation or the schematic — do not guess it.

## Unverified, and worth resolving

1. **Whether the marketing page is wrong or the docs are.**
   `aiot.realmcu.com/en/solution/csi.html` lists `RTL872xD` among CSI-capable
   parts. The CSI development documentation does not. One question to a
   Realtek FAE settles it, and it is worth asking, because 20,000 units hang
   on the answer.
2. **MP packet length and real airtime.** See `SPECTRUM-ETIQUETTE.md`.
3. **Whether `mp_ctx count=N` self-terminates.** AN0004 does not say.
   `MONAD_ILLUM_STOP_EACH_BURST` defaults to 1 for that reason.
4. **Whether BLE can advertise while Wi-Fi sits in MP mode.** The parts share
   one PA and one antenna through a PTA arbiter. Normal coexistence is
   documented. MP mode is a test mode and may not participate in the
   arbitration. If BLE does survive, it becomes the control channel for an
   illuminating node, which would be worth having.
5. **Argument syntax for the undocumented private commands** — `read_reg`,
   `write_reg`, `read_rf`, `write_rf`, `read_sys`, `write_sys`, `mp_dump`.
   A format string near the dispatch table reads `%d,%x,%x`, which suggests
   `<length>,<address>,<value>`. That is an inference from a string, not a
   fact. `ATMN=priv` exists to test it.
