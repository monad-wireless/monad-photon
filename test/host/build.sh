#!/usr/bin/env bash
#
# Compile the firmware for the host and run a scenario. No board needed.
#
#   ./test/host/build.sh                 # build + smoke scenario
#   ./test/host/build.sh dump-static     # emit a static-scene register dump
#   ./test/host/build.sh dump-moving     # emit a moving-scene register dump
#   ./test/host/build.sh diff            # firmware-side diff of two snapshots
#
# A second argument is a run index; it varies the fake radio's values so
# successive captures differ the way real ones do.
#   ./test/host/build.sh dump-moving 3
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="$HERE/test/host/build"
mkdir -p "$OUT"

CC="${CC:-cc}"

# RUN_SECONDS and PERIOD_MS are pinned so the illuminator loop terminates.
# ANNOUNCE_BLOCKS is off so a dump stays machine-readable.
"$CC" -std=c11 -Wall -Wextra -Werror -O0 -g \
	-DMONAD_ILLUM_RUN_SECONDS=1 \
	-DMONAD_PROBE_ANNOUNCE_BLOCKS=0 \
	-I"$HERE/test/host/stubs" \
	-I"$HERE/src" \
	"$HERE/test/host/host_main.c" \
	"$HERE/src/monad_entry.c" \
	"$HERE/src/monad_priv.c" \
	"$HERE/src/monad_illuminator.c" \
	"$HERE/src/monad_regprobe.c" \
	"$HERE/src/monad_psd.c" \
	-o "$OUT/monad-host"

echo "built $OUT/monad-host"
exec "$OUT/monad-host" "${1:-smoke}" "${2:-0}"
