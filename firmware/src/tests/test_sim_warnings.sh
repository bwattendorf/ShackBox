#!/bin/sh
# Warning regression for app/dvdir_pick.c and app/wx_ui.c.
#
# Two old warnings were fixed here, each a compile-time defect that no
# host run can show (the behaviour was already right):
#
#   dvdir_pick.c:91  format("%d", e->port) with e->port an int32_t, which is
#                    'long int' on the radio's arm-none-eabi target, so %d
#                    (int) mismatches it.  Fixed by casting the bounded port
#                    to (int).  This warns ONLY on the ARM build; on the host
#                    int32_t is int, and the host/sim builds pass -Wno-format.
#
#   wx_ui.c:236      tr(cond ? A : B): the tr() macro pastes _EN onto the
#                    last token, so only the B branch became B_EN, leaving a
#                    "cond ? <enum> : <char*>" pointer/integer mismatch in the
#                    fallback argument.  Fixed by selecting between two whole
#                    tr() calls.  This warns on every target (not a format
#                    warning), so the host sim build shows it too.
#
# So this test compiles each real file with -Werror: with the old code it
# fails (the warnings become errors), with the fix it is clean.  The ARM
# check runs only when arm-none-eabi-gcc is installed (the radio's toolchain);
# the host sim check always runs and covers wx_ui.c:236.  Run from src/:
#   sh tests/test_sim_warnings.sh
# Prints the "N checks, M failed" line make test expects.

cd "$(dirname "$0")/.." || exit 2

checks=0
failed=0

HOST_INC="-Isim/include -Isim -Iapp -Iapps/hamclock -Iapps/weather -Iapps/kit -Iapps/rxkit -Itests/host -Iinclude -Ilib \
  -Idrivers -Ifs -Iremote -Irtos -Igui -Iui -Ithird_party/lvgl -Iwifi -Imodes -Ivocoder"
HOST_CFLAGS="-O1 -Wall -Wextra -Wno-unused-parameter -Wno-format -fno-builtin -Werror \
  -include sim/include/sim_pre.h $HOST_INC -DSIM=1"

ARM_INC="-Iinclude -Ilib -Idrivers -Ifs -Iremote -Irtos -Iapps/weather -Iapps/kit -Iapps/rxkit \
  -Ithird_party/FreeRTOS-Kernel/include -Ithird_party/FreeRTOS-Kernel/portable/GCC/ARM_CA9 \
  -Igui -Iui -Ithird_party/lvgl -Iwifi -Imodes"
ARM_CFLAGS="-mcpu=cortex-a9 -marm -O2 -ffreestanding -fno-tree-loop-distribute-patterns \
  -mno-unaligned-access -ffunction-sections -fdata-sections \
  -Wall -Wextra -Wno-unused-parameter -Werror $ARM_INC -DLV_CONF_INCLUDE_SIMPLE"

try() {  # desc, compiler, cflags, file
    checks=$((checks + 1))
    if ! $2 $3 -fsyntax-only "$4" >/tmp/warn_$$.txt 2>&1; then
        failed=$((failed + 1))
        echo "test_sim_warnings: $1 FAILED"
        sed 's/^/  /' /tmp/warn_$$.txt
    fi
    rm -f /tmp/warn_$$.txt
}

# host sim build (always): catches wx_ui.c:236
try "host sim wx_ui.c -Werror"      gcc "$HOST_CFLAGS" apps/weather/wx_ui.c
try "host sim dvdir_pick.c -Werror" gcc "$HOST_CFLAGS" app/dvdir_pick.c

# ARM build (when the radio's toolchain is present): catches dvdir_pick.c:91
if command -v arm-none-eabi-gcc >/dev/null 2>&1 && \
   [ -f third_party/FreeRTOS-Kernel/include/FreeRTOS.h ]; then
    try "arm dvdir_pick.c -Werror=format" arm-none-eabi-gcc "$ARM_CFLAGS" app/dvdir_pick.c
    try "arm wx_ui.c -Werror"             arm-none-eabi-gcc "$ARM_CFLAGS" apps/weather/wx_ui.c
else
    echo "test_sim_warnings: note - arm-none-eabi-gcc or FreeRTOS headers absent;" \
         "the dvdir_pick.c:91 %d/int32_t(long) warning is ARM-only and was not checked here"
fi

echo "test_sim_warnings  $checks checks, $failed failed"
[ "$failed" -eq 0 ]
