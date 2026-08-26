#!/usr/bin/env bash
#
# Overlay monad-photon onto a Realtek AmebaD SDK checkout.
#
# Every edit is guarded by a marker, so the script is idempotent. Run it
# again after an SDK update and it will only add what is missing.
#
#   ./integration/apply.sh [--check|--revert] [path/to/ambd_sdk]
#
# Default SDK path is ../realtek_ambd_sdk, i.e. the sibling checkout.
set -euo pipefail

MODE="apply"
case "${1:-}" in
	--check)  MODE="check";  shift ;;
	--revert) MODE="revert"; shift ;;
esac

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SDK="${1:-$HERE/../realtek_ambd_sdk}"

if [ ! -d "$SDK/component/common/example" ]; then
	echo "not an AmebaD SDK: $SDK" >&2
	exit 1
fi

PROJ="$SDK/project/realtek_amebaD_va0_example"
AUTOCONF="$SDK/component/common/drivers/wlan/realtek/include/autoconf.h"
EXAMPLE_MK="$PROJ/GCC-RELEASE/project_hp/asdk/make/utilities_example/Makefile"
HP_MK="$PROJ/GCC-RELEASE/project_hp/asdk/Makefile"
HP_GEN="$PROJ/GCC-RELEASE/project_hp/asdk/Makefile.include.gen"
LP_GEN="$PROJ/GCC-RELEASE/project_lp/asdk/Makefile.include.gen"
LWIP_CC="$SDK/component/common/network/lwip/lwip_v2.0.2/port/realtek/arch/cc.h"
PINMUX_H="$SDK/component/soc/realtek/amebad/fwlib/include/rtl8721d_pinmux_defines.h"
ENTRY_C="$SDK/component/common/example/example_entry.c"
OPTS_H="$PROJ/inc/inc_hp/platform_opts.h"
LINK="$SDK/component/common/example/monad"

# Required: the overlay cannot work without these.
for f in "$AUTOCONF" "$EXAMPLE_MK" "$ENTRY_C" "$OPTS_H" "$HP_MK" "$HP_GEN" "$LP_GEN"; do
	[ -f "$f" ] || { echo "missing SDK file: $f" >&2; exit 1; }
done

# Optional: these fix problems that exist only in some forks. Particle's fork
# needs both; upstream ameba-rtos-d has neither file at the same path, because
# neither defect is upstream. A missing optional file is reported, not fatal.
for f in "$LWIP_CC" "$PINMUX_H"; do
	[ -f "$f" ] || echo "note: optional target absent, skipping its fix: ${f#$SDK/}"
done

echo "SDK      : $SDK"
echo "overlay  : $HERE/src"
echo "mode     : $MODE"
echo

python3 - "$MODE" "$HERE" "$LINK" "$AUTOCONF" "$EXAMPLE_MK" "$ENTRY_C" "$OPTS_H" "$HP_MK" "$HP_GEN" "$LP_GEN" "$LWIP_CC" "$PINMUX_H" <<'PYEOF'
import os, sys, pathlib

(mode, here, link, autoconf, example_mk, entry_c, opts_h, hp_mk,
 hp_gen, lp_gen, lwip_cc, pinmux_h) = sys.argv[1:13]
MARK = "monad-photon"
changed = []


def report(what, state):
    print(f"  [{state}] {what}")


def read_keep(path):
    """Read without translating line endings, so a CRLF vendor file stays CRLF."""
    with open(path, "r", newline="") as fh:
        return fh.read()


def write_keep(path, text):
    with open(path, "w", newline="") as fh:
        fh.write(text)


def crlf(block, text):
    """Match an inserted block's line endings to the file it lands in."""
    return block.replace("\n", "\r\n") if "\r\n" in text else block


def edit(path, marker, adder, remover):
    """adder(text)->text ; remover(text)->text ; guarded by `marker`.

    A missing file is skipped, not an error: some fixes target defects that
    exist only in one fork.
    """
    if not os.path.isfile(path):
        report(f"{os.path.basename(path)}: {marker}", "file absent, skipped")
        return
    text = read_keep(path)
    present = marker in text
    name = os.path.basename(path)

    if mode == "check":
        report(f"{name}: {marker}", "present" if present else "MISSING")
        return
    if mode == "revert":
        if not present:
            report(f"{name}: {marker}", "already absent")
            return
        write_keep(path, remover(text))
        changed.append(name)
        report(f"{name}: {marker}", "removed")
        return
    if present:
        report(f"{name}: {marker}", "already applied")
        return
    new = adder(text)
    if new == text:
        report(f"{name}: {marker}", "COULD NOT APPLY — patch by hand")
        return
    write_keep(path, new)
    changed.append(name)
    report(f"{name}: {marker}", "applied")


# 1. sources visible to the SDK build ---------------------------------------
src = os.path.join(here, "src")
if mode == "check":
    report("component/common/example/monad symlink",
           "present" if os.path.islink(link) or os.path.isdir(link) else "MISSING")
elif mode == "revert":
    if os.path.islink(link):
        os.unlink(link)
        report("monad symlink", "removed")
    else:
        report("monad symlink", "already absent")
else:
    if os.path.islink(link) or os.path.isdir(link):
        report("monad symlink", "already applied")
    else:
        os.symlink(src, link)
        report("monad symlink", "applied")


# 2. MP driver enabled ------------------------------------------------------
def mp_add(t):
    return t.replace("//#define CONFIG_MP_INCLUDED",
                     f"#define CONFIG_MP_INCLUDED\t/* {MARK} */", 1)

def mp_del(t):
    return t.replace(f"#define CONFIG_MP_INCLUDED\t/* {MARK} */",
                     "//#define CONFIG_MP_INCLUDED", 1)

edit(autoconf, "CONFIG_MP_INCLUDED\t/* monad-photon", mp_add, mp_del)


# 3. our sources in the example build --------------------------------------
CSRC_BLOCK = f"""
# --- {MARK} begin ---
# Our sources reach the SDK as a symlink, and the vendor's
#   DIRS = $(shell find $(DIR) -maxdepth 2 -type d ...)
# has no -L, so find does not follow it and `vpath %.c $(DIRS)` never sees
# these files. The build then fails with "No rule to make target
# monad_entry.o". An explicit vpath is contained in this block, whereas
# adding -L to the vendor's find would change how every other directory is
# discovered.
vpath %.c $(DIR)/monad
CSRC += $(DIR)/monad/monad_entry.c
CSRC += $(DIR)/monad/monad_priv.c
CSRC += $(DIR)/monad/monad_illuminator.c
CSRC += $(DIR)/monad/monad_regprobe.c
CSRC += $(DIR)/monad/monad_psd.c
# --- {MARK} end ---
"""

def csrc_add(t):
    anchor = "CSRC += $(DIR)/example_entry.c"
    if anchor not in t:
        return t
    return t.replace(anchor, anchor + crlf(CSRC_BLOCK, t), 1)

def csrc_del(t):
    return t.replace(crlf(CSRC_BLOCK, t), "", 1)

edit(example_mk, f"--- {MARK} begin ---", csrc_add, csrc_del)


# 4. entry hook -------------------------------------------------------------
HOOK = f"""
#if defined(CONFIG_EXAMPLE_MONAD) && CONFIG_EXAMPLE_MONAD
	/* {MARK} */
	monad_entry();
#endif
"""
HOOK_DECL = f"""
#if defined(CONFIG_EXAMPLE_MONAD) && CONFIG_EXAMPLE_MONAD
#include <monad/monad_entry.h>   /* {MARK} */
#endif
"""

def hook_add(t):
    # declaration after the last include of the header block
    t = t.replace('#include "main.h"', '#include "main.h"' + crlf(HOOK_DECL, t), 1)
    # call at the very end of example_entry()
    idx = t.rfind("}")
    if idx < 0:
        return t
    return t[:idx] + crlf(HOOK, t) + t[idx:]

def hook_del(t):
    return t.replace(crlf(HOOK, t), "", 1).replace(crlf(HOOK_DECL, t), "", 1)

edit(entry_c, f"monad/monad_entry.h", hook_add, hook_del)


# 5. platform switch --------------------------------------------------------
OPT_BLOCK = f"""
/* --- {MARK} begin --- */
#define CONFIG_EXAMPLE_MONAD		1
/* --- {MARK} end --- */
"""

def opt_add(t):
    anchor = "#define CONFIG_EXAMPLE_GET_BEACON_FRAME"
    i = t.find(anchor)
    if i < 0:
        return t
    j = t.find("\n", i)
    return t[:j + 1] + crlf(OPT_BLOCK, t) + t[j + 1:]

def opt_del(t):
    return t.replace(crlf(OPT_BLOCK, t), "", 1)

edit(opts_h, f"--- {MARK} begin ---", opt_add, opt_del)


# 6. ask the toolchain where libm is, instead of hardcoding an ASDK path -----
#
# The stock line points at $(ASDK_TOOLCHAIN)/arm-none-eabi/lib/v8-m.main/fpu/
# fpv5-sp-d16/libm.a, which is the Realtek ASDK's own multilib layout. Arm's
# toolchain names that directory thumb/v8-m.main+fp/hard, and Homebrew's
# arm-none-eabi-gcc ships no C library at all. Asking gcc is correct for every
# toolchain, so the path stops being a guess.
OLD_LIBM = ("$(ASDK_TOOLCHAIN)/arm-none-eabi/lib/v8-m.main/fpu/fpv5-sp-d16/libm.a")
# No trailing comment: make comments run to end of line, and this line
# continues with $(CMSISMATHLIBDIR). The -print-file-name text IS the marker.
NEW_LIBM = ("$(shell arm-none-eabi-gcc -march=armv8-m.main+dsp -mthumb "
            "-mfloat-abi=hard -mfpu=fpv5-sp-d16 -print-file-name=libm.a)")


def libm_add(t):
    return t.replace(OLD_LIBM, NEW_LIBM, 1)


def libm_del(t):
    return t.replace(NEW_LIBM, OLD_LIBM, 1)


edit(hp_mk, "-print-file-name=libm.a", libm_add, libm_del)



# 7. pin the C dialect the SDK was written for -------------------------------
#
# GCC 6.4.1 defaulted to gnu11, where an implicit function declaration is a
# warning. GCC 14 and later default to gnu23, where implicit declarations were
# removed from the language, so the same code is a hard error:
#
#   error: implicit declaration of function 'vPortSuppressTicksAndSleep'
#
# GCC 14 promoted five diagnostics from warning to error in one release:
# implicit-function-declaration, implicit-int, int-conversion,
# incompatible-pointer-types and return-mismatch. All five are the same
# migration class and all five appear in old vendor C.
#
# The flag spelling matters. `-Wno-error=implicit-function-declaration` does
# NOT work, because GCC 14 made it a permerror — the warning has to be turned
# off outright. `-fpermissive` does not cover it either. Both were tested.
#
# -DREALTEK_AMBD_SDK is a different fix on the same line. Particle wrapped
# three vendor headers in `#ifdef REALTEK_AMBD_SDK` so device-os can suppress
# definitions that clash with its own — and NOTHING in this fork defines it.
# The vendor example project still needs those definitions (`_FAIL`, the
# pinmux defines, a BT board constant), so a standalone build of Particle's
# fork does not compile without it. Defining it says "build this as the
# Realtek SDK", which is exactly what we are doing.
DIALECT_LINE = ("GLOBAL_CFLAGS += -std=gnu11 -Wno-implicit-function-declaration -Wno-implicit-int -Wno-int-conversion -Wno-incompatible-pointer-types -Wno-return-mismatch -DREALTEK_AMBD_SDK")


def dialect_add(t):
    """Insert a whole new line after the anchor line.

    Line-based on purpose. Slicing around a bare "\\n" in a CRLF file leaves a
    stray carriage return and joins the next line onto the anchor, which
    produced `-mthumb GLOBAL_CFLAGS += -save-temps` and a compiler that tried
    to link a file called "GLOBAL_CFLAGS".
    """
    eol = "\r\n" if "\r\n" in t else "\n"
    lines = t.split(eol)
    for i, ln in enumerate(lines):
        if ln.startswith("GLOBAL_CFLAGS += -mthumb"):
            lines.insert(i + 1, DIALECT_LINE)
            return eol.join(lines)
    return t


def dialect_del(t):
    eol = "\r\n" if "\r\n" in t else "\n"
    lines = [ln for ln in t.split(eol) if ln != DIALECT_LINE]
    return eol.join(lines)


for gen in (hp_gen, lp_gen):
    edit(gen, "-Wno-implicit-function-declaration", dialect_add, dialect_del)



# 8. make lwIP's in_addr_t promise true --------------------------------------
#
# arch/cc.h says:
#
#   #if (8710C || 8721D) && defined(__GNUC__) && (__GNUC__ >= 6)
#   #define IN_ADDR_T_DEFINED 1
#
# meaning "our toolchain's newlib already typedefs in_addr_t, so lwIP must not".
# GCC 15 satisfies `__GNUC__ >= 6`, and its newlib does typedef in_addr_t — but
# behind `__BSD_VISIBLE` and `_IN_ADDR_T_DECLARED` in <sys/types.h>, which this
# include chain never pulls in. So lwIP skips its own typedef, newlib's is out
# of scope, and inet.h fails with "unknown type name 'in_addr_t'".
#
# Including the header that carries the typedef is the smallest fix that keeps
# the vendor's intent. Undefining IN_ADDR_T_DEFINED instead would risk a
# genuine redefinition in any translation unit that does see <sys/types.h>.
LWIP_ANCHOR = "#define IN_ADDR_T_DEFINED 1"
LWIP_LINE = "#include <sys/types.h>   /* monad-photon: in_addr_t */"


def lwip_add(t):
    eol = "\r\n" if "\r\n" in t else "\n"
    lines = t.split(eol)
    for i, ln in enumerate(lines):
        if ln.strip() == LWIP_ANCHOR:
            lines.insert(i, LWIP_LINE)
            return eol.join(lines)
    return t


def lwip_del(t):
    eol = "\r\n" if "\r\n" in t else "\n"
    return eol.join(ln for ln in t.split(eol) if ln != LWIP_LINE)


edit(lwip_cc, "monad-photon: in_addr_t", lwip_add, lwip_del)



# 9. an upstream typo that breaks any user of the macro ----------------------
#
#   #define PINMUX_FUNCTION_KEYSCAN_COL   (30)PAD_BIT_MASK_FUNCTION_ID
#
# A stray identifier is glued onto the value. Every neighbouring definition is
# a clean `(N)`, so this is a paste error, not a construct. It expands to
# `(30)PAD_BIT_MASK_FUNCTION_ID` and any translation unit that uses the macro
# fails with "expected ')' before numeric constant" — which is what
# touch_key.c does. device-os never compiles that file, which is why the typo
# survived in the fork.
PIN_BAD = "#define PINMUX_FUNCTION_KEYSCAN_COL\t\t(30)PAD_BIT_MASK_FUNCTION_ID"
PIN_GOOD = "#define PINMUX_FUNCTION_KEYSCAN_COL\t\t(30)   /* monad-photon: was (30)PAD_BIT_MASK_FUNCTION_ID */"


def pin_add(t):
    return t.replace(PIN_BAD, PIN_GOOD, 1)


def pin_del(t):
    return t.replace(PIN_GOOD, PIN_BAD, 1)


edit(pinmux_h, "monad-photon: was (30)PAD_BIT_MASK", pin_add, pin_del)


print()
if mode == "apply":
    print("files touched:", ", ".join(changed) if changed else "none")
PYEOF

if [ "$MODE" = "apply" ]; then
cat <<'NEXT'

Next:
  1. Put arm-none-eabi-gcc 6.4.1 (Realtek ASDK-6.4.1) on PATH.
     The blob was built with GCC 6.4.1 20180307, armv8-m.main+dsp,
     -mfloat-abi=hard -mfpu=fpv5-sp-d16. A different ABI will not link.
  2. cd <sdk>/project/realtek_amebaD_va0_example/GCC-RELEASE/project_hp/asdk
  3. make mp_image2_ns        # links lib_wlan_mp.a, not lib_wlan.a
  4. Flash over SWD on the 10-pin micro JTAG connector.
  5. Open the log UART and type: ATMN=?

Read docs/SPECTRUM-ETIQUETTE.md before the first transmit.
NEXT
fi
