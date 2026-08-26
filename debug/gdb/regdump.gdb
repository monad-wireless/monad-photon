# Register-hunt commands for the RTL8721DM baseband.
#
#     source debug/gdb/regdump.gdb
#     regdump 0x800 0x2000            > paste output into a .log file
#     regwatch 0x810
#
# regdump prints EXACTLY the format src/monad_regprobe.c emits, so
# tools/regdiff.py reads GDB output and firmware output interchangeably:
#
#     R <offset> <w0> <w1> <w2> <w3>
#
# That means the whole analysis pipeline works with no firmware flashed.

set $WIFI = 0x40080000

# regdump <start_off> <end_off>
define regdump
  if $argc != 2
    echo usage: regdump <start_off> <end_off>\n
  else
    set $_off = $arg0
    printf "[monad] DUMP slot=0 base=0x%08x\n", $WIFI
    while $_off < $arg1
      printf "R %04x %08x %08x %08x %08x\n", $_off, \
        *(unsigned int *)($WIFI + $_off + 0), \
        *(unsigned int *)($WIFI + $_off + 4), \
        *(unsigned int *)($WIFI + $_off + 8), \
        *(unsigned int *)($WIFI + $_off + 12)
      set $_off = $_off + 16
    end
    printf "[monad] DUMP end\n"
  end
end
document regdump
Dump a WLAN register range in tools/regdiff.py format.
Usage: regdump <start_off> <end_off>   e.g. regdump 0x800 0x2000
end

# regwatch <off> — the single most valuable command here.
#
# A hardware watchpoint makes the SILICON report when the baseband writes a
# register. That answers "does the PHY ever write here, and when relative to a
# frame" directly. A polling loop can only infer it.
#
# KM4 has 4 watchpoints. Spend them carefully.
define regwatch
  if $argc != 1
    echo usage: regwatch <offset>\n
  else
    watch *(unsigned int *)($WIFI + $arg0)
    printf "watchpoint set on 0x%08x. `continue`, then see if it fires.\n", \
      $WIFI + $arg0
    printf "Fires continuously => a counter. Fires per frame => look harder.\n"
  end
end
document regwatch
Set a hardware watchpoint on one WLAN register offset.
Usage: regwatch <offset>    e.g. regwatch 0x810
end

# regdiff2 <off> <n> — read a range twice and print only what changed.
# Cheap way to separate live registers from constants without leaving GDB.
define regdiff2
  if $argc != 2
    echo usage: regdiff2 <start_off> <count_words>\n
  else
    set $_i = 0
    set $_n = $arg1
    while $_i < $_n
      set $_a = *(unsigned int *)($WIFI + $arg0 + $_i * 4)
      set $_b = *(unsigned int *)($WIFI + $arg0 + $_i * 4)
      if $_a != $_b
        printf "D %04x %08x %08x  (changed between two adjacent reads)\n", \
          $arg0 + $_i * 4, $_a, $_b
      end
      set $_i = $_i + 1
    end
    printf "[monad] adjacent-read scan done over %d words\n", $_n
  end
end
document regdiff2
Read each register twice back-to-back and report any that differ.
A register that changes between two adjacent reads is free-running.
Usage: regdiff2 <start_off> <count_words>
end

echo regdump / regwatch / regdiff2 loaded. Try: regdump 0x800 0x1000\n
