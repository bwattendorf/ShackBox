"""cocotb test of trx.sv's transmit chain at its pins (tb_tx_link.sv): the
level of an FM carrier at the DAC, keyed as on the radio, against the level
the shipped design (5c13e93) gives: |z| x 0.742 (cic_interp.sv's gain) x
the CIC's droop at the carrier's offset, of 2048 codes.

test_tx.py and test_tb_tx_path.py check the level too, but with the
transmit bit on from the first clock and ideal clocks. On the radio
(bench, 2026-12-20) the build with fpga-fix2-txcic gave no RF at all (FORL
1-4, "as with no signal") where the shipped one gave FORL 30-61. Its tx.sv
cleared the interpolators on any toggle more than 2 clocks off its frame
counter and whenever the transmit bit was low, even for one clock: each
such event costs 5 frames (104 us) of output, so a disturbance about once a
frame leaves nothing. The shipped tx.sv loses only the clocks the bit is
low, and nothing from an X_T9 clock slip with a steady carrier.

The radio's sequence, as the FPGA sees it:
- configuration: X_T9 runs; pll_mclk.sv's MCLK is locking (its period
  wanders) for the first LOCK_US; the SHARC is held in reset (its SPORT2A
  pin high) until SHARC_US;
- the SHARC runs: zeros while receiving;
- the ARM's 00 word sets the transmit bit at an arbitrary clock (KEY_US);
  the SHARC sends FM from then: z = FM_LEVEL e^(j phase) as src/dsp/tx.c
  sends it (slot 0 Re z, slot 1 -Im z), the phase turning slowly;
- the carrier's level at the DAC is measured some frames later.

The SHARC's SPORT2A: 32-bit I2S on the FPGA's BCLK and FRM, I (buf_x[2k])
in an FRM-low half and Q (buf_x[2k+1]) in the FRM-high half after it, the
line changed as BCLK falls (src/dsp/board.c, main.c).

X_T9 is 15.5 ns and MCLK exactly 21/4 of it once locked, its rising edges
PHASE_PS after a fixed set of X_T9's (environment, default 3000 ps)."""
import math
import os
import random

import cocotb
import numpy as np
from cocotb.triggers import FallingEdge, RisingEdge, ReadOnly, Timer
from cocotb.utils import get_sim_time

T9_PS = 15500                   # X_T9 (64.5 MHz: the 21:4 ratio exact)
MCLK_PS = T9_PS * 21 // 4       # 81375
R = 1344
GAIN = R**4 / 2**42             # 0.742
FM_LEVEL = 0.25                 # src/dsp/tx.c
FS_IN = 48000.0
FA_HZ = 200.0                   # the carrier's offset from its centre
LOCK_US, SHARC_US, KEY_US = 60.0, 300.0, 700.0
PHASE_PS = int(os.environ.get("PHASE_PS", "3000"))


def word(v):
    """a float in -1 .. 1 as the SHARC's 32-bit slot"""
    return int(round(max(-1.0, min(1.0 - 2**-31, v)) * 2**31)) & 0xFFFFFFFF


def droop(fa):
    x = math.pi * fa / FS_IN
    return 1.0 if x == 0 else (math.sin(x) / x) ** 5


async def x9(dut, st, rnd):
    """X_T9 on a fixed 15.5 ns grid; while st['keyed'], at st['slip'] a
    frame, one extra rising edge (a glitch 3 ns into the low half)"""
    await Timer(T9_PS - get_sim_time("ps") % T9_PS, unit="ps")
    p = st["slip"] / R
    while True:
        extra = st["keyed"] and p > 0 and rnd.random() < p
        dut.X_T9.value = 1
        await Timer(T9_PS // 2, unit="ps")
        dut.X_T9.value = 0
        if extra:
            await Timer(3000, unit="ps")
            dut.X_T9.value = 1
            await Timer(1500, unit="ps")
            dut.X_T9.value = 0
            await Timer(T9_PS - T9_PS // 2 - 4500, unit="ps")
        else:
            await Timer(T9_PS - T9_PS // 2, unit="ps")


async def mclk(dut, t0, rnd):
    """pll_mclk's output: wandering while it locks, then X_T9 x 4 / 21"""
    p = 60000                                   # the VCO starts fast
    while get_sim_time("ps") < t0 + LOCK_US * 1e6:
        p += (MCLK_PS - p) // 8 + rnd.randint(-3000, 3000)
        dut.MCLK.value = 1
        await Timer(p // 2, unit="ps")
        dut.MCLK.value = 0
        await Timer(p - p // 2, unit="ps")
    n = get_sim_time("ps") // MCLK_PS + 1
    while True:
        await Timer(n * MCLK_PS + PHASE_PS - get_sim_time("ps"), unit="ps")
        dut.MCLK.value = 1
        await Timer(40688, unit="ps")
        dut.MCLK.value = 0
        n += 1


async def sharc(dut, z_of):
    """SPORT2A: held high in reset, then frame c's I (FRM low, count 128 ..
    255) and its Q (FRM high, count 0 .. 127 of the next turn), MSB one
    BCLK after FRM changes, changed as BCLK falls (count[1:0] 11 -> 00).
    z_of(t_ps): the sample of the frame that starts then (None: reset)."""
    cur_i = cur_q = nxt_q = 0
    reset = True
    while True:
        await RisingEdge(dut.MCLK)
        await ReadOnly()
        cnt = int(dut.count.value)
        await Timer(1000, unit="ps")            # the SHARC's own delay
        if cnt & 3 != 3:
            continue
        nxt = (cnt + 1) & 255                   # BCLK falls: count is now nxt
        m = nxt >> 2
        if nxt == 128:                          # FRM falls: a new frame's I
            z = z_of(get_sim_time("ps"))
            reset = z is None
            if not reset:
                cur_i, nxt_q = word(z.real), word(-z.imag)
        if reset:
            dut.sd.value = 1                    # the pin pulled high
            continue
        if nxt == 0:
            cur_q = nxt_q
        if 33 <= m <= 63:
            dut.sd.value = cur_i >> (31 - (m - 33)) & 1
        elif m == 0:
            dut.sd.value = cur_i & 1
        else:                                   # 1 .. 32
            dut.sd.value = cur_q >> (31 - (m - 1)) & 1


async def on_blips(dut, st, rnd):
    """the transmit bit low for one clock, at st['blip'] a frame"""
    p = st["blip"] / R
    while True:
        await FallingEdge(dut.X_T9)
        if st["keyed"] and rnd.random() < p:
            dut.on.value = 0
            await FallingEdge(dut.X_T9)
            dut.on.value = 1


def tone(x, hz, fs):
    k = np.arange(len(x))
    return 2 * abs(np.sum(x * np.exp(-2j * math.pi * hz * k / fs))) / len(x)


async def keyed_carrier(dut, slip=0.0, blip=0.0, measure_frames=48, wait_frames=12):
    """configure, receive, key; the carrier's level (codes), the RMS, the
    level expected and the codes"""
    t0 = get_sim_time("ps")
    st = {"keyed": False, "slip": slip, "blip": blip}
    fs = 1e12 / T9_PS
    fc = fs / 64
    dut.inc.value = 1 << 26                     # fc = 1.008 MHz
    dut.on.value = 0
    dut.sd.value = 1
    dut.MCLK.value = 0
    tasks = [cocotb.start_soon(x9(dut, st, random.Random(9))),
             cocotb.start_soon(mclk(dut, t0, random.Random(705)))]
    sharc_ps, key_ps = t0 + SHARC_US * 1e6, t0 + KEY_US * 1e6

    def z_of(t):
        if t < sharc_ps:
            return None
        if t < key_ps:
            return 0j
        k = (t - key_ps) / (1e12 / FS_IN)
        return FM_LEVEL * complex(math.cos(2 * math.pi * FA_HZ * k / FS_IN),
                                  math.sin(2 * math.pi * FA_HZ * k / FS_IN))
    tasks += [cocotb.start_soon(sharc(dut, z_of)),
              cocotb.start_soon(on_blips(dut, st, random.Random(3)))]
    await Timer(int(key_ps - get_sim_time("ps")) + 7 * T9_PS, unit="ps")
    await FallingEdge(dut.X_T9)
    dut.on.value = 1
    st["keyed"] = True
    for _ in range(wait_frames * R):
        await RisingEdge(dut.X_T9)
    n = measure_frames * R
    out = np.empty(n)
    for c in range(n):
        await RisingEdge(dut.X_T9)
        await ReadOnly()
        out[c] = int(dut.code.value)
    for t in tasks:                             # the next test starts its own
        t.cancel()
    x = out - 2048
    want = FM_LEVEL * GAIN * droop(FA_HZ) * 2048
    return tone(x, fc + FA_HZ, fs), float(np.sqrt(np.mean(x * x))), want


def check(dut, what, got, rms, want):
    db = 20 * math.log10(max(got, 1e-6) / want)
    dut._log.info(f"{what}: carrier {got:.2f} codes (expected {want:.2f}: {db:+.2f} dB), "
                  f"RMS {rms:.2f} (a clean carrier {want / math.sqrt(2):.2f})")
    assert abs(db) < 1.0, f"{what}: carrier {db:+.2f} dB from the shipped design's level " \
        f"({got:.2f} of {want:.2f} codes)"


@cocotb.test()
async def fm_carrier_level_keyed_as_on_the_radio(dut):
    """the keyed carrier at the DAC: within 1 dB of the shipped design's"""
    check(dut, "keyed", *await keyed_carrier(dut))


@cocotb.test()
async def fm_carrier_level_with_the_transmit_bit_blipping(dut):
    """the transmit bit low for single clocks, about once a frame: the
    shipped design loses those clocks only"""
    check(dut, "transmit bit low for a clock about once a frame", *await keyed_carrier(dut, blip=1.0))


@cocotb.test()
async def fm_carrier_level_with_x9_slips(dut):
    """an extra X_T9 edge about once in 10 frames while keyed: an extra
    integrator clock costs a steady carrier nearly nothing, unless the
    design re-phases and clears its interpolators on it (fpga-fix2-txcic:
    -3.3 dB here, nothing at one slip a frame). The shipped tx.sv fails
    this one in this module too, for its own reason: the earlier tests'
    re-locking MCLK, with the SHARC's line high, leave its interpolators
    an error that never goes (FPGA_REVIEW2 P1-2)."""
    check(dut, "an X_T9 slip about every 10 frames", *await keyed_carrier(dut, slip=0.1))
