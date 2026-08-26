# Attach to a halted RTL8721DM through OpenOCD.
#
#     arm-none-eabi-gdb -x debug/gdb/attach.gdb
#
# No ELF is loaded, on purpose: this works against ANY firmware on the board,
# including the stock Particle image. Symbols are optional — see symbols.gdb.

set confirm off
set pagination off
set print pretty on

target extended-remote localhost:3333
monitor halt

# The WLAN block, memory-mapped. hal_platform_rtl.h: WIFI_REG_BASE 0x40080000
set $WIFI = 0x40080000

echo \n=== attached, core halted ===\n
info registers pc sp lr
echo \nWLAN block, first 8 words at 0x40080800:\n
x/8xw $WIFI + 0x800
echo \nAll 0xffffffff means the block is clock-gated. Let the radio come up.\n
echo Commands: source debug/gdb/regdump.gdb  then  regdump 0x800 0x2000\n\n
