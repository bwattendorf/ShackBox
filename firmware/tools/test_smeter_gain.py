#!/usr/bin/env python3
"""The receiver's gain byte (src/drivers/radio.c, CAL_RXGAIN) follows the
preamplifier on every band. The EEPROM has two a group, without and with a
preamp; V/UHF took the second one always, from before P.AMP could be
switched off there, so with P.AMP OFF the S-meter read about 7 dB low on
2 m. radio.c has no host build (hardware throughout), so the functions
themselves are cut out of it and compiled here. Exit 1 on a failed check."""
import math
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parent.parent / "src"
src = (root / "drivers" / "radio.c").read_text(errors="replace")
checks = failed = 0


def ok(c, what):
    global checks, failed
    checks += 1
    if not c:
        failed += 1
        print("FAIL: " + what)


def cut(pattern):
    """the definition starting with @pattern, to the line that closes it"""
    m = re.search(r"^" + pattern + r".*?^\}[^\n]*\n", src, flags=re.M | re.S)
    if not m:
        print("FAIL: not found in radio.c: " + pattern)
        print("test_smeter_gain: 1 checks, 1 failed")
        sys.exit(1)
    return m.group(0)


parts = [cut(p) for p in (r"static uint16_t cal_sm\[", r"static uint8_t cal_gain\[", r"static int band_group\(",
                          r"static uint8_t rx_gain\(", r"static int field_shift\(")]
ref = re.search(r"^#define GAIN_REF[^\n]*\n", src, flags=re.M).group(0)
prog = """#include <stdint.h>
#include <stdio.h>
#include "drivers/radio.h"
static struct { int band, preamp; } now;
#define radio now
""" + "".join(parts) + ref + "static int cal_shift[4][2];\n" + cut(r"static uint32_t preamp_word\(") \
    + cut(r"int radio_smeter_scaled\(") + """
int main(void)
{
    for (int g = 0; g < 4; g++)
        for (int p = 0; p < 2; p++)
            cal_shift[g][p] = field_shift(cal_gain[g][p], GAIN_REF);
    for (int band = 0; band < RADIO_BAND_RECORDS; band++)
        for (int pre = 0; pre < RADIO_PREAMPS; pre++) {
            int g = band_group(band);

            now.band = band;
            now.preamp = pre;
            printf("%d %d %d %d %d %d %d %d\\n", band, pre, pre == RADIO_PAMP1 || pre == RADIO_PAMP2,
                   cal_gain[g][0], cal_gain[g][1], (int)(preamp_word(band, pre) >> 8 & 0xFF),
                   radio_smeter_scaled(0x180), cal_sm[g][2] - cal_sm[g][1]);
        }
    return 0;
}
"""
band_h = (root / "drivers" / "radio_band.h").read_text(errors="replace")
if "RADIO_BAND_RECORDS" in band_h:
    prog = prog.replace('#include "drivers/radio.h"\n', '#include "drivers/radio.h"\n#include "drivers/radio_band.h"\n')

with tempfile.TemporaryDirectory() as d:
    c = Path(d) / "t.c"
    c.write_text(prog)
    r = subprocess.run([os.environ.get("HOSTCC", "cc"), "-std=gnu11", "-Wall", "-I", str(root), "-I", str(root / "drivers"),
                        "-I", str(root / "include"), str(c), "-o", str(Path(d) / "t")], capture_output=True, text=True)
    ok(r.returncode == 0, "the functions of radio.c compile on their own: " + r.stderr[:600])
    rows = []
    if r.returncode == 0:
        out = subprocess.run([str(Path(d) / "t")], capture_output=True, text=True).stdout
        rows = [tuple(map(int, l.split())) for l in out.splitlines()]

ok(len(rows) > 0, "a reading for every band and preamp setting")
S = {(band, pre): s for band, pre, _, _, _, _, s, _ in rows}
on = min((pre for _, pre, amp, *_ in rows if amp), default=0)       # P.AMP1
for band, pre, amp, g0, g1, word, s, span in rows:
    ok(word == (g1 if amp else g0), "band %d, preamp %d: the 27 word has the %s byte" % (band, pre, "with" if amp else "without"))
    # the same field from the DSP reads higher by the two bytes' ratio, in
    # stock's units (103.68 a decade), drawn as 8192 from S9 to S9+60 dB
    want = 0 if amp else 103.68 * math.log10(g0 / g1) * 8192 / span
    ok(abs(s - S[band, on] - want) <= 1.5 * 8192 / span,
       "band %d, preamp %d: the S-meter is %d over P.AMP1's, not %d" % (band, pre, s - S[band, on], want))

print("test_smeter_gain: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
