"""cocotb test of rtl/tx.sv (with cic_interp.sv and tx_mix.sv): the SHARC's
48 kHz I/Q up to the frequency, as 12-bit offset binary for the DAC.
- a constant z: a clean carrier at the frequency, |z| x 0.742 of full scale;
- z = e^(+j 2 pi 3 kHz t), sent as the SHARC sends it (slot 1 = -Im z):
  out at f + 3 kHz, the other side far down;
- mid-scale while the transmit bit is off, when the frames stop (the
  watchdog), and from 25 MHz up;
- the frames' toggle taken a clock early or late (trx.sdc leaves the MCLK
  to X_T9 crossing untimed) or at uneven gaps while not transmitting (the
  MCLK PLL locking): the output as clean as without."""
import math
import random

import cocotb
import numpy as np
from cocotb.clock import Clock
from cocotb.triggers import RisingEdge, FallingEdge, ReadOnly

FS = 64.512e6
R = 1344
GAIN = R**4 / 2**42          # cic_interp.sv's: 0.742


def droop(fa):
    """the CIC's response at fa Hz from the carrier (sinc^5 at 48 kHz)"""
    x = math.pi * fa / 48000
    return (math.sin(x) / x) ** 5


def word(v):
    """a float in -1 .. 1 as the SHARC's 32-bit slot"""
    return int(round(max(-1.0, min(1.0 - 2**-31, v)) * 2**31)) & 0xFFFFFFFF


async def run(dut, z, n, inc, on=1, frames=True, skip=12 * R, late=lambda k: 0, on_at=None):
    """z(k): the k-th frame's complex sample; n codes after skip clocks;
    late(k): clocks the k-th frame's toggle comes after k R (late(0) >= 0);
    on_at: the transmit bit off until that clock, then on"""
    cocotb.start_soon(Clock(dut.clk, 15.5, unit="ns").start())
    dut.inc.value = inc
    dut.on.value = on if on_at is None else 0
    dut.vu_ok.value = 0
    dut.fix_step.value = 0
    dut.fix_iq.value = 0
    dut.tog.value = 0
    out = []
    tog = 0
    k = 0
    for c in range(skip + n):
        await FallingEdge(dut.clk)
        if c == on_at:
            dut.on.value = 1
        if c == k * R + late(k) and (frames or c < skip // 2):
            v = z(k)
            dut.slot0.value = word(v.real)
            dut.slot1.value = word(-v.imag)
            tog ^= 1
            dut.tog.value = tog
            k += 1
        await ReadOnly()
        if c >= skip:
            out.append(int(dut.code.value))
    return np.array(out, dtype=float) - 2048


def inc_of(hz):
    return int(round(hz * 2**32 / FS)) & 0xFFFFFFFF


def level(x, hz):
    """the amplitude of the tone at hz in x"""
    t = np.arange(len(x)) / FS
    return 2 * abs(np.sum(x * np.exp(-2j * math.pi * hz * t))) / len(x)


def rest_db(x, hz):
    """everything but the tone at hz (a whole number of cycles in x) and
    DC, in dB against the tone"""
    w = np.exp(2j * math.pi * hz * np.arange(len(x)) / FS)
    y = x - x.mean()
    tone = 2 * np.real(np.sum(y * np.conj(w)) / len(y) * w)
    return 10 * math.log10(np.mean((y - tone) ** 2) / np.mean(tone ** 2))


def tone3k(k):
    """z = 0.5 e^(+j 2 pi 3 kHz t)"""
    return 0.5 * complex(math.cos(2 * math.pi * 3000 * k / 48000),
                         math.sin(2 * math.pi * 3000 * k / 48000))


@cocotb.test()
async def carrier(dut):
    f = 1.008e6                                 # FS / 64: a whole number of cycles
    x = await run(dut, lambda k: 0.5 + 0j, 64 * 64, inc_of(f))
    a = level(x, f)
    assert abs(a - 0.5 * GAIN * 2048) < 2, a
    spec = np.abs(np.fft.rfft(x)) / len(x) * 2
    k = int(round(f / FS * len(x)))
    others = spec.copy()
    others[k] = 0
    others[0] = 0               # DC: the 12 bits' truncation, -0.5 LSB; not RF
    j = int(others.argmax())
    spur = max(others[j], 1e-9)
    assert 20 * math.log10(spur / a) < -60, (20 * math.log10(spur / a), j, k)


@cocotb.test()
async def upper_sideband(dut):
    f, fa = 7.2e6, 3000.0
    x = await run(dut, lambda k: 0.5 * complex(math.cos(2 * math.pi * fa * k / 48000),
                                               math.sin(2 * math.pi * fa * k / 48000)),
                  4 * 21504, inc_of(f))             # four cycles of 3 kHz
    up, down = level(x, f + fa), level(x, f - fa)
    assert abs(up - 0.5 * GAIN * droop(fa) * 2048) < 3, up
    assert 20 * math.log10(down / up) < -50, (up, down)


@cocotb.test()
async def off_when_not_transmitting(dut):
    x = await run(dut, lambda k: 0.5 + 0j, 2000, inc_of(7.2e6), on=0)
    assert not x.any()


@cocotb.test()
async def off_above_25_mhz(dut):
    x = await run(dut, lambda k: 0.5 + 0j, 2000, inc_of(25.67e6))
    assert not x.any()


@cocotb.test()
async def watchdog(dut):
    # frames stop half-way through skip; 2^16 clocks later the DAC is quiet
    x = await run(dut, lambda k: 0.5 + 0j, 2000, inc_of(7.2e6), frames=False, skip=2**17 + 2 * R)
    assert not x.any()


@cocotb.test()
async def toggle_a_clock_early_or_late(dut):
    # trx.sv's toggle crosses from MCLK to X_T9 untimed (trx.sdc puts the
    # two in different asynchronous groups): where it lands is the
    # placement's, and if it lands on X_T9's edge the two flip-flops take
    # it a clock early or late, frame by frame. A CIC interpolator fed
    # ticks that are not exactly R apart does not forget it: the error
    # grows as t^3 in its integrators, and the DAC gets noise.
    rnd = random.Random(705)
    jit = [0] + [rnd.choice((-1, 0, 1)) for _ in range(100)]
    f, fa = 7.2e6, 3000.0
    x = await run(dut, tone3k, 4 * 21504, inc_of(f), late=lambda k: jit[k])
    up, down, rest = level(x, f + fa), level(x, f - fa), rest_db(x, f + fa)
    dut._log.info("jittered toggle: wanted %.1f LSB, other side %.2f LSB, the rest %.1f dB",
                  up, down, rest)
    assert abs(up - 0.5 * GAIN * droop(fa) * 2048) < 3, up
    assert 20 * math.log10(max(down, 1e-9) / up) < -50, (up, down)
    assert rest < -50, rest


@cocotb.test()
async def clean_after_uneven_frames_while_off(dut):
    # Not transmitting, just after configuration: the MCLK PLL still
    # locking (frames at uneven gaps), the SHARC held in reset with its
    # line high (all ones: -1 LSB); then the SHARC's zeros. The next
    # transmission must not carry the interpolator's leftovers.
    rnd = random.Random(1)
    gaps = [0] + [rnd.randint(-40, 40) for _ in range(24)]
    x = await run(dut, lambda k: complex(-2**-31, 2**-31) if k < 30 else 0j, 20 * R,
                  inc_of(7.2e6), skip=60 * R, late=lambda k: gaps[k] if k < len(gaps) else 0,
                  on_at=60 * R)
    dut._log.info("keyed after uneven frames while off: codes %d .. %d from mid-scale",
                  x.min(), x.max())
    assert not x.any(), (x.min(), x.max())


async def weak(dut, want):
    """a signal of @want DAC steps: SSB's pauses are under one (its peak is
    0.03 of full scale, 46 steps). Cut to 12 bits plainly it came out as a
    square wave of one step, whatever its level: a floor near -35 dB, with
    products beside it (#218). Dithered it keeps its level, and the rest is
    noise spread over the whole band"""
    f = 1.008e6                                 # FS / 64
    x = await run(dut, lambda k: want / (GAIN * 2048) + 0j, 64 * 512, inc_of(f))
    a, third = level(x, f), level(x, 3 * f)
    dut._log.info("%.1f steps in: %.3f out, third harmonic %.3f, mean %.3f", want, a, third, x.mean())
    assert abs(a - want) < 0.05, (want, a)
    assert third < 0.05, (want, third)
    assert abs(x.mean()) < 0.05, (want, x.mean())


@cocotb.test()
async def weak_under_a_step(dut):
    await weak(dut, 0.3)


@cocotb.test()
async def weak_a_step_and_a_half(dut):
    await weak(dut, 1.5)


@cocotb.test()
async def full_scale_does_not_wrap(dut):
    # the dither is added before the cut: at the top it must stop, not wrap
    x = await run(dut, lambda k: complex(1.0 - 2**-31, 0), 64 * 64, inc_of(1.008e6))
    t = 2 * np.pi * np.arange(len(x)) / 64
    a, b = 2 * np.mean(x * np.cos(t)), 2 * np.mean(x * np.sin(t))
    assert np.abs(x - x.mean() - a * np.cos(t) - b * np.sin(t)).max() < 12, "a jump"
