# Build and flash

Nothing here is verified on hardware. Every command is derived from the SDK's
own makefiles, and the places where I am inferring are marked.

## 1. Toolchain

The Realtek ASDK is **not needed on macOS**. The SDK's own makefile falls back
to whatever `arm-none-eabi-gcc` is on PATH:

```make
else ifeq ($(COMPILEOS),$(DARWIN_OS))
ASDK_TOOLCHAIN = $(dir $(shell which arm-none-eabi-gcc))../.
```

The commented-out line above it points at `asdk-6.5.0-darwin-newlib-...-10.13`,
a macOS 10.13 Intel build that Realtek no longer ships. So the fallback is the
supported path, not a hack.

**Homebrew's `arm-none-eabi-gcc` is not enough, and this was tested.** It ships
`libgcc` but **no C library** — no newlib headers, no `libc.a`, no `libm.a`.
Homebrew-core has no `arm-none-eabi-newlib` formula at all. The build dies on
the first file:

```
fatal error: stdlib.h: No such file or directory
```

So use Arm's own toolchain, which bundles newlib. It is a `.pkg`, so it needs
your password:

```bash
brew install --cask gcc-arm-embedded          # 15.3.rel1, includes newlib
export PATH=/Applications/ArmGNUToolchain/15.3.rel1/arm-none-eabi/bin:$PATH
arm-none-eabi-gcc --version
```

The blob was compiled by **Realtek ASDK-6.4.1 Build 2778** (GCC 6.4.1
20180307) for `armv8-m.main+dsp`, `-mthumb -mcmse -mfloat-abi=hard
-mfpu=fpv5-sp-d16 -mabi=aapcs`. Homebrew currently ships GCC 16. The ABI flags
match, so it may link — but this is the least certain step in the whole
document.

**The hardcoded libm path — already fixed by the overlay.** The stock makefile
names the Realtek ASDK's own multilib layout:

```make
LINK_APP_LIB = $(ASDK_TOOLCHAIN)/arm-none-eabi/lib/v8-m.main/fpu/fpv5-sp-d16/libm.a
```

Arm's toolchain calls that directory `thumb/v8-m.main+fp/hard`. Rather than
swap one hardcoded path for another, `integration/apply.sh` replaces it with a
question to the compiler:

```make
LINK_APP_LIB = $(shell arm-none-eabi-gcc -march=armv8-m.main+dsp -mthumb \
  -mfloat-abi=hard -mfpu=fpv5-sp-d16 -print-file-name=libm.a) ...
```

That is correct for any toolchain, so the path stops being a guess. Check it
resolves before building — if it prints just `libm.a`, there is no C library
and nothing will compile:

```bash
arm-none-eabi-gcc -march=armv8-m.main+dsp -mthumb \
  -mfloat-abi=hard -mfpu=fpv5-sp-d16 -print-file-name=libm.a
```

## 2. What a complete image actually is

This part has **two CPUs**, and a flashable image contains both.

| Piece | Core | Built in | Product |
|---|---|---|---|
| Bootloader | KM4 | `project_hp` | `km4_boot_all.bin` |
| KM0 application | KM0 (Cortex-M23, 20 MHz) | `project_lp` | KM0 image |
| KM4 application | KM4 (Cortex-M33, 200 MHz) | `project_hp` | `km4_image2_all.bin` |
| **Combined** | — | `imagetool.sh` | **`km0_km4_image2.bin`** |

`imagetool.sh` is invoked by the makefile at the end of the KM4 link, and it
reads the KM0 image out of `$(KM0_BUILDDIR)/asdk/image`. So **KM0 must be built
first**, or the combine step has nothing to fold in.

For an MP build the makefile renames the result to `km0_km4_image2_mp.bin`.
Our firmware is an MP build, because the MP command dispatcher lives only in
`lib_wlan_mp.a`.

## 3. Build order

```bash
SDK=repos/realtek_ambd_sdk
P=$SDK/project/realtek_amebaD_va0_example/GCC-RELEASE

# our sources into the SDK (idempotent)
./integration/apply.sh

# 1. KM0 first — the combine step reads its image
cd $P/project_lp/asdk
make image2

# 2. bootloader
cd ../../project_hp/asdk
make bootloader

# 3. KM4 application, MP variant
make mp_image2_ns

ls image/
```

**KM0 is `make image2`, never `make all`.** Tested: the `all` target runs
`copy_ld_ram`, which copies `ld/rlx8721d_ram.ld` — a file that **does not exist
in this SDK version**. Only `rlx8721d_img2.ld` ships. `all` is a latent bug in
the vendor makefile and fails in the first second with a `cp` error.

**`mp_image2_ns`, never `image2_ns`.** The normal target links `lib_wlan.a`,
which has no MP command dispatcher, and then every `iwpriv` fails in a way that
looks exactly like a bug in this firmware. That confusion costs an afternoon.

If a target complains about a missing toolchain it will try to extract one into
`$SDK/project/realtek_amebaD_va0_example/toolchain`, which does not exist in
this checkout. Set `ASDK_TOOLCHAIN` explicitly to stop it trying:

```bash
make mp_image2_ns ASDK_TOOLCHAIN=/opt/homebrew
```

## 4. Flashing

Two routes. The second is the one that fits this bench.

### Realtek Image Tool

`$SDK/tools/AmebaD/Image_Tool` — a Windows GUI that speaks the UART download
protocol. Works, but needs Windows and a UART in download mode.

### SWD, which is what you have

The Photon 2 exposes **SWD on the 10-pin micro JTAG connector**. The datasheet
lists SWD with 8 breakpoints and 4 watchpoints on KM4, and separately on KM0.

The SDK ships exactly one probe configuration:
`gnu_utility/jtag_cfg/rlx_probe0_for_flash_download.cfg`.

Your `pi5` device profile already describes a **Raspberry Pi Debug Probe
(CMSIS-DAP)**, which is an SWD adapter. That is the probe to use.

```bash
brew install open-ocd
openocd -f interface/cmsis-dap.cfg -c "transport select swd" \
        -f target/<amebad-or-generic-cortex_m>.cfg
```

**Unverified, and the biggest open question in this file.** I do not know that
OpenOCD has an AmebaD target script, or that the flash driver understands this
part's SPI flash controller. If it does not, the options are:

1. Attach for **debugging only** — halt, read memory, read registers, single
   step. That needs no flash driver, and it is enormously useful on its own
   (see below).
2. Flash over UART with the Image Tool, and use SWD purely to inspect.

### Debug-only is not a consolation prize

With SWD attached and no flash driver at all you can still:

- read `WIFI_REG_BASE` (`0x40080000`) directly from the debugger, with the
  firmware halted — no `ATMN` command needed, no UART parsing
- watch `monad_probe_last_off` after a fault to see which register killed the
  board
- set a watchpoint on a candidate register and let the hardware tell you when
  the PHY writes to it

That last one is worth more than the whole polling approach. A watchpoint
answers "does the baseband ever write here, and when relative to a frame"
directly, which is the question the register hunt is really asking.

## 4a. Verified build — upstream SDK

**The firmware builds and links.** Toolchain: Arm GNU Toolchain 15.3.rel1 from
the cask. SDK: **upstream `Ameba-AIoT/ameba-rtos-d`**, not Particle's fork.

```bash
brew install --cask gcc-arm-embedded
export PATH=/Applications/ArmGNUToolchain/15.3.rel1/arm-none-eabi/bin:$PATH
export T=/Applications/ArmGNUToolchain/15.3.rel1/arm-none-eabi

git clone --depth 1 git@github.com:Ameba-AIoT/ameba-rtos-d.git
cd repos/monad-photon && ./integration/apply.sh ../ameba-rtos-d

P=../ameba-rtos-d/project/realtek_amebaD_va0_example/GCC-RELEASE
cd $P/project_lp/asdk  && make image2      ASDK_TOOLCHAIN=$T
cd ../../project_hp/asdk && make bootloader  ASDK_TOOLCHAIN=$T
                            make mp_image2_ns ASDK_TOOLCHAIN=$T
```

Result:

| Image | Size |
|---|---|
| `km0_image2_all.bin` (KM0) | 94 KB |
| `km4_boot_all.bin` (bootloader) | 4 KB |
| `km4_image2_all.bin` (KM4 app) | 580 KB |
| **`km0_km4_image2_mp.bin`** — flash this | **672 KB** |

`text 588416 · data 33232 · bss 45176`.

Our code is in it — 30 symbols, verified with `nm`:

```
0e0065f4 T monad_entry          0e0068f8 T monad_psd_probe
0e006778 T monad_illum_start    0e006984 T monad_psd_once
0e0066f4 T monad_illum_report   0e006a1c T monad_psd_sweep
0e006850 T monad_priv           0e006c70 T monad_probe_diff
```

and the ATMN help text is present in the flashable binary itself.

## 4b. Why the fork does not work, and upstream does

Particle's fork reaches the final link and stops on symbols that are **called
but never defined anywhere in it**, none of which `lib_wlan_mp.a` exports:

```
rtl_wifi_log · rltk_wlan_get_link_err
link_psram_code_start · link_dynalib_start · link_dynalib_flash_start
```

The `link_*` ones are **device-os linker-script symbols** — its dynamic library
table and its PSRAM layout. `rtl_wifi_log` is a Particle logging shim. The fork
has been modified to be consumed by device-os, so the vendor example project
cannot link standalone any more.

Upstream has **zero occurrences of any of them**, which is why it links.

Do not try to stub them. `rtl_wifi_log` is trivial, but `link_dynalib_*` are
*addresses describing a memory layout*. Faking them gives firmware whose memory
map nobody knows.

### Which overlay fixes were fork-only

`apply.sh` reports what it can and cannot find, and skips absent targets.

| Fix | Fork | Upstream |
|---|---|---|
| `-DREALTEK_AMBD_SDK` | **required** — three headers gated, nothing defines it | guard absent |
| GCC 14 diagnostic flags | required | required |
| libm via `-print-file-name` | required | required |
| lwIP `sys/types.h` | required | required |
| pinmux `(30)PAD_BIT_MASK…` typo | required | **file absent** — defect is fork-only |
| explicit `vpath` for our symlink | required | required |
| KM0 `image2` not `all` | required | required (`rlx8721d_ram.ld` missing in both) |

## 5. First-boot checklist

In order. Stop at the first failure.

1. `make mp_image2_ns` produces `image/km0_km4_image2_mp.bin`.
2. The board boots and the log UART prints
   `[monad] monad-photon on RTL8721DM`.
3. `ATMN=?` lists the commands.
4. `ATMN=mp,start` returns without error. If it fails, the build linked the
   non-MP driver.
5. `ATMN=rd,0x0800` returns something that is not `0xFFFFFFFF`.
6. `ATMN=psd,probe` — read the first two replies. If `mp_psd` prints a usage
   string, the syntax question is answered.
7. `ATMN=illum,info` reports a duty cycle under the cap.

Only then transmit.

## 6. Route A — Device OS host. VERIFIED ON HARDWARE 2026-08-25

Everything above §4a assumed the stock AmebaD flash layout. The Photon 2 does
not have it (see the 2026-08-25 bench note in the vault): Particle's MBR loads
KM0 code in Particle's own module format and serves the Wi-Fi firmware to KM4
from there, so a KM4 image must be a Device OS image. `deviceos/` builds one:
a **monolithic** Device OS with the `monad_*` sources linked in, flashed into
the system-part1 slot at `0x08060000`. MBR, KM0 part1 and the bootloader stay
untouched, and DFU (hold MODE, tap RESET) restores Particle's system-part1.

### Where things actually are (2026-09-15)

The `..` in the paths below is the parent of `monad-knowledge`, not of this
repo. On the bench Mac: toolchain
`/Users/jdubec/Projects/MonadCount/toolchains/gcc-arm-none-eabi-10-2020-q4-major/bin`,
clean checkout `/Users/jdubec/Projects/MonadCount/device-os-clean`
(`v6.2.1-143-ge94773ad3`, only `third_party/ambd_sdk/include.mk` modified). The
incremental build with those absolute paths and the `make` line below took under
ten minutes and produced `deviceos/target-nomp/deviceos.bin` (1,209,912 bytes).

### Toolchain

Device OS pins **gcc-arm 10.2.1**. GCC 15/16 fails in three independent ways
(new `-Werror` warnings, `std_mutex` gthread mismatch, and more). The ARM
archive still serves the 10-2020-q4 macOS build, x86_64 under Rosetta:

```bash
mkdir -p ../toolchains && cd ../toolchains
curl -L -o gcc10.tar.bz2 https://developer.arm.com/-/media/Files/downloads/gnu-rm/10-2020q4/gcc-arm-none-eabi-10-2020-q4-major-mac.tar.bz2
tar xjf gcc10.tar.bz2 && rm gcc10.tar.bz2
export TC=$PWD/gcc-arm-none-eabi-10-2020-q4-major/bin
```

### Device OS checkout

`../device-os` (v6.2.1-143-ge94773ad3) carries half-finished local edits that
strip `communication/`, and they break the build. Build from a clean copy:

```bash
cp -a ../device-os ../device-os-clean && cd ../device-os-clean
git reset --hard HEAD && rm -rf build/target
git apply ../monad-knowledge/repos/monad-photon/integration/deviceos-include.mk.patch
```

The patch makes `third_party/ambd_sdk/include.mk` link `lib_wlan_mp.a` when
`MONAD_MP=y`. **Leave `MONAD_MP` off for now** — see the MP note below.

### Build

Sequential. `-j8` races the `wiring` archive against the final link.

```bash
cd ../device-os-clean
PATH=$TC:$PATH make -C main PLATFORM=p2 MODULAR=n MONAD_MP=n \
    APPDIR=$PWD/../monad-knowledge/repos/monad-photon/deviceos \
    TARGET_DIR=$PWD/../monad-knowledge/repos/monad-photon/deviceos/target-nomp
```

Output: `deviceos/target-nomp/deviceos.bin`, ~1.18 MB, `module_info` at
offset 0 (`start 0x08060000`, platform 32, CRC32 trailer), entry at `+0x18`.

### Flash over the Debug Probe

```bash
openocd -f interface/cmsis-dap.cfg -c "transport select swd" \
        -f debug/particle/rtl872x.tcl -f debug/openocd/monad-hunt.cfg
# telnet localhost 4444
rtl872x_flash_write_bin <abs path>/deviceos.bin 0x08060000
rtl872x_wdg_reset
```

Erase 10 s, program 38 s (30 KB/s), CRC verify. **One write per OpenOCD
session**: `rtl872x_init` caches `rtl872x_ready=1`, so a second write in the
same session skips loading the flash loader and fails with
`read at 0x00083400 failed`. Restart OpenOCD between writes.

### Console

The SDK's `printf` is `_rtl_printf`, which Device OS mutes, so
`monad_config.h` redirects every `printf` in the `monad_*` sources to
`monad_printf` (`MONAD_HOST_DEVICEOS`), which writes to `Serial1` — the
LOGUART on **D8 (TX) / D9 (RX)**, i.e. the Debug Probe's UART — and mirrors to
USB `Serial`. Input is read from both. 115200 8N1. `ATMN=?` lists the verbs.

### What was measured on the first day

| Step | Result |
|---|---|
| `WiFi.on()` alone | MAC offsets `0x0000-0x00ff` read, everything from `0x0100` up **hangs the bus** (app thread stuck, no reset, USB stays up) |
| + `wifi_disable_powersave()` | whole MAC window reads; TSF at `0x0560` counts 1 MHz; `0x0800-0x1ffc` read as the poison pattern `eaeaeaea` |
| `rtw_hal_read_bbreg(dev->priv, …)` | hangs — `dev->priv` is a `rtw_netdev_priv_indicator`, the adapter is its **first word** |
| `rtw_hal_read_bbreg(*(void**)dev->priv, …)` | baseband reads: `0xC00=48071d40`, `0xC50=6955341c`, `0xE00=5f5f5f5f`; RF `0x18=0xc01` |
| `snap,0 · snap,1 · diff` (still room, seconds apart) | 49 of 512 BB words change, at `0xDD8-0xDF4` and `0xF84-0xFD8` |

New verbs for this: `bb,<hexaddr>`, `rf,<path>,<hexaddr>`, `wake` (one scan),
`romlog,<0|1>` (un-mute the ROM printer), `bbdump` (the driver's own
`bb_reg_dump` — accepted, prints nothing yet). `rd` is the direct bus and stops
at `0x07ff`; `snap`/`dump`/`diff`/`watch` route `0x0800-0x0fff` through the
driver accessor automatically. Unaligned offsets are snapped (a raw `rd,0x0002`
reset the board once).

### The MP blob — why illuminator and PSD are still blocked

`lib_wlan_mp.a` in Particle's fork is the **stock** Realtek build. It has
`mp_start`/`mp_psd`, but lacks twelve symbols Particle added to its rebuilt
`lib_wlan.a` (`pcoex`, `rtw_coex_*`, `rltk_wlan_{get,set}_link_err`,
`rltk_wlan_set_wpa_mode`, `rltk_wlan_btcoex_lps_enabled`, `gk_rekey*`,
`rtw_enable_80211k`) and wants the old name `wifi_config` for
`rtk_wifi_config`. `deviceos/monad_stubs.cpp` + `monad_wificfg.c` supply them
and the image links — but it **boots into a reset loop** (174 resets logged
before the baseline image was flashed back). Particle's `lib_wlan.a` has no
`mp_start`. So `ATMN=mp,start`, `illum,*` and `psd,*` do not work under Device
OS yet. The register hunt does not need them; the illuminator does.

### Recovery

Any bad system-part1 → hold MODE, tap RESET, keep MODE until yellow blink, then
`dfu-util -d 2b04:d020 -a 0 -s 0x08060000:leave -D <particle system-part1>`,
or write the slice `0x08060000..0x0815b074` of
`captures/photon2-boardA-flash-2026-08-25.bin` back with
`rtl872x_flash_write_bin`. The MBR at `0x08000000` is never written.
