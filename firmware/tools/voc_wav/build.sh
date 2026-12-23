#!/bin/sh
# Builds voc_wav (ShackBox's AMBE vocoders on the PC, WAV in and out) with the host's gcc, the vocoder flags of
# the firmware's host tests (src/Makefile, TEST_SRC_voc_bench): no FMA contraction, single-precision constants.
# Usage: tools/voc_wav/build.sh [OUT]   (default OUT: ./voc_wav next to this script)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SRC="$HERE/../../src"
OUT=${1:-"$HERE/voc_wav"}
${CC:-gcc} -O2 -Wall -Wextra -ffp-contract=off -fsingle-precision-constant -I"$SRC/vocoder" \
    "$HERE/voc_wav.c" "$SRC"/vocoder/ambe_*.c "$SRC/vocoder/vmath.c" -lm -o "$OUT"
echo "built $OUT"
