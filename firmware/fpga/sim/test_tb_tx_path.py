"""cocotb test of the transmit chain as rtl/trx.sv wires it (tb_tx_path.sv:
sport_in.sv, then tx.sv), fed bit by bit on the SPORT2A line as the SHARC
sends: pairs (Re z, -Im z) as sport_out.sv frames them, slot 0 then the
slot 1 after it. test_tx.py hands tx.sv its slots directly; this goes
through sport_in.sv too.

z = e^(+j 2 pi 3 kHz t) must come out at f + 3 kHz with the other side far
down, as in test_tx.py. With Q one frame late against I, the other side is
only tan(pi 3 kHz / 48 kHz) = -14 dB down.

X_T9 is 16 ns and MCLK 84 ns: exactly pll_mclk.sv's 21 / 4, so a frame is
1344 X_T9 clocks as on the radio; the tones are in those terms."""
import math

import cocotb
import numpy as np
from cocotb.clock import Clock
from cocotb.triggers import FallingEdge, RisingEdge, ReadOnly, Timer

from test_tx import FS, GAIN, droop, word, inc_of, level


async def feed(dut, z):
    """the SHARC's pairs: z(k) taken at count 127 of frame k"""
    k = 0
    while True:
        await FallingEdge(dut.mclk)
        v = z(k)
        dut.w0.value = word(v.real)
        dut.w1.value = word(-v.imag)
        if int(dut.count.value) == 127:         # the coming edge takes z(k)
            k += 1


async def run(dut, z, n, inc, skip=12 * 1344):
    cocotb.start_soon(Clock(dut.clk, 16, unit="ns").start())
    await Timer(5, unit="ns")                   # MCLK's edges between X_T9's
    cocotb.start_soon(Clock(dut.mclk, 84, unit="ns").start())
    dut.inc.value = inc
    dut.on.value = 1
    dut.w0.value = 0
    dut.w1.value = 0
    cocotb.start_soon(feed(dut, z))
    out = []
    for c in range(skip + n):
        await RisingEdge(dut.clk)
        await ReadOnly()
        if c >= skip:
            out.append(int(dut.code.value))
    return np.array(out, dtype=float) - 2048


@cocotb.test()
async def upper_sideband_through_sport_in(dut):
    f, fa = 7.2e6, 3000.0
    x = await run(dut, lambda k: 0.5 * complex(math.cos(2 * math.pi * fa * k / 48000),
                                               math.sin(2 * math.pi * fa * k / 48000)),
                  4 * 21504, inc_of(f))             # four cycles of 3 kHz
    up, down = level(x, f + fa), level(x, f - fa)
    db = 20 * math.log10(max(down, 1e-9) / up)
    dut._log.info(f"f + {fa:.0f} Hz: {up:.2f}, f - {fa:.0f} Hz: {down:.4f} (codes); other sideband {db:.1f} dB")
    assert db < -50, f"other sideband {db:.1f} dB (Q one frame late: " \
        f"{20 * math.log10(math.tan(math.pi * fa / 48000)):.1f} dB); up {up:.1f}, down {down:.1f}"
    assert abs(up - 0.5 * GAIN * droop(fa) * 2048) < 3, up
