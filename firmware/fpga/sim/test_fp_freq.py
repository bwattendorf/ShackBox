"""cocotb test of rtl/fp_freq.sv: the testbench plays the sub-CPU's
USART1 (synchronous, about 2 MHz, each byte LSB first, the bytes
big-endian, FP_STB raised after the last bit) and checks the NCO's step
against fpga/model/ddc.py."""
import random
import sys
from pathlib import Path

import cocotb
from cocotb.clock import Clock
from cocotb.triggers import Timer, ClockCycles

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "model"))
import ddc  # noqa: E402

ACLK_NS = 15.5                          # the ADC's clock, near enough
HALF_NS = 250                           # FP_CLK: 2 MHz


async def send_hz(dut, hz):
    """the four bytes of @hz as the sub-CPU sends them, then FP_STB"""
    for byte in hz.to_bytes(4, "big"):
        for b in range(8):              # LSB first; the bit stands around the rising edge
            dut.FP_TXD.value = (byte >> b) & 1
            await Timer(HALF_NS, "ns")
            dut.FP_CLK.value = 1
            await Timer(HALF_NS, "ns")
            dut.FP_CLK.value = 0
        await Timer(2 * HALF_NS, "ns")  # the stop and start bits: no clock
    await Timer(1000, "ns")
    dut.FP_STB.value = 1
    await Timer(2000, "ns")
    dut.FP_STB.value = 0
    await Timer(1000, "ns")


async def idle(dut):
    dut.FP_CLK.value = 0
    dut.FP_TXD.value = 1
    dut.FP_STB.value = 0


@cocotb.test()
async def step_follows_each_word(dut):
    await idle(dut)
    cocotb.start_soon(Clock(dut.clk, ACLK_NS, unit="ns").start())
    await ClockCycles(dut.clk, 10)
    assert int(dut.inc.value) == 0
    for hz in (14_104_810, 7_074_000, 1, 25_170_192 + 999_999, 0, 32_256_000):
        await send_hz(dut, hz)
        await ClockCycles(dut.clk, 4)
        assert int(dut.inc.value) == ddc.inc_of(hz) % (1 << 32), (hz, int(dut.inc.value))
        # the step is the frequency to well under 0.1 Hz
        assert abs(int(dut.inc.value) * ddc.FS / 2**32 - hz) < 0.02


@cocotb.test()
async def no_strobe_no_change(dut):
    await idle(dut)
    cocotb.start_soon(Clock(dut.clk, ACLK_NS, unit="ns").start())
    await send_hz(dut, 3_573_000)
    before = int(dut.inc.value)
    for byte in (0x01, 0x02, 0x03, 0x04):       # bits without FP_STB
        for b in range(8):
            dut.FP_TXD.value = (byte >> b) & 1
            await Timer(HALF_NS, "ns")
            dut.FP_CLK.value = 1
            await Timer(HALF_NS, "ns")
            dut.FP_CLK.value = 0
    await ClockCycles(dut.clk, 10)
    assert int(dut.inc.value) == before


async def spiky_hz(dut, hz, glitches, width_ns, seed):
    """send_hz with @glitches short spikes on the lines at random places in
    the word: FP_CLK or FP_STB the wrong way for @width_ns (what a real
    board does: a deaf receiver after about 1 retune in 150, ShackBox #162)"""
    rnd = random.Random(seed)
    at = {}
    for _ in range(glitches):
        at.setdefault(rnd.randrange(64), []).append(rnd.choice(("FP_CLK", "FP_CLK", "FP_STB")))

    async def half(k, level):
        spikes = at.get(k, [])
        first = rnd.randrange(80, 120)          # never on the edge itself
        await Timer(first, "ns")
        used = first
        for name in spikes[:1]:
            sig, was = getattr(dut, name), level if name == "FP_CLK" else 0
            sig.value = 1 - was
            await Timer(width_ns, "ns")
            sig.value = was
            used += width_ns
        await Timer(HALF_NS - used, "ns")

    k = 0
    for byte in hz.to_bytes(4, "big"):
        for b in range(8):
            dut.FP_CLK.value = 0
            dut.FP_TXD.value = (byte >> b) & 1
            await half(k, 0)
            dut.FP_CLK.value = 1
            await half(k + 1, 1)
            k += 2
        dut.FP_CLK.value = 0
        await Timer(2 * HALF_NS, "ns")
    await Timer(1000, "ns")
    dut.FP_STB.value = 1
    await Timer(2000, "ns")
    dut.FP_STB.value = 0
    await Timer(1000, "ns")


@cocotb.test()
async def spikes_do_not_change_the_word(dut):
    """spikes up to 40 ns on FP_CLK and FP_STB: every word still right"""
    await idle(dut)
    cocotb.start_soon(Clock(dut.clk, ACLK_NS, unit="ns").start())
    await ClockCycles(dut.clk, 10)
    wrong = []
    for n in range(120):
        hz = random.Random(n).randrange(25_170_192, 26_170_192)
        await spiky_hz(dut, hz, 1 + n % 3, 20 + n % 3 * 10, n)
        await ClockCycles(dut.clk, 4)
        if int(dut.inc.value) != ddc.inc_of(hz):
            wrong.append((hz, round(int(dut.inc.value) * ddc.FS / 2**32)))
    dut._log.info("%d of 120 words wrong, first %s", len(wrong), wrong[:4])
    assert not wrong


@cocotb.test()
async def spike_between_words(dut):
    """a spike on FP_CLK while nothing is sent does not spoil the next word,
    nor a slow edge's chatter any word"""
    await idle(dut)
    cocotb.start_soon(Clock(dut.clk, ACLK_NS, unit="ns").start())
    await ClockCycles(dut.clk, 10)
    for hz in (25_570_192, 14_074_000, 3_573_000):
        for w in (10, 40, 200):                 # 200 ns: long enough to count as a bit
            dut.FP_CLK.value = 1
            await Timer(w, "ns")
            dut.FP_CLK.value = 0
            await Timer(700, "ns")
        await send_hz(dut, hz)
        await ClockCycles(dut.clk, 4)
        assert int(dut.inc.value) == ddc.inc_of(hz), hz


@cocotb.test()
async def cut_word_is_left_out(dut):
    """FP_STB after fewer than 32 bits, or a word past the ADC's range: the
    step stays as it was"""
    await idle(dut)
    cocotb.start_soon(Clock(dut.clk, ACLK_NS, unit="ns").start())
    await ClockCycles(dut.clk, 10)
    await send_hz(dut, 7_074_000)
    was = ddc.inc_of(7_074_000)
    for _ in range(31):
        dut.FP_CLK.value = 1
        await Timer(HALF_NS, "ns")
        dut.FP_CLK.value = 0
        await Timer(HALF_NS, "ns")
    dut.FP_STB.value = 1
    await Timer(2000, "ns")
    dut.FP_STB.value = 0
    await Timer(1000, "ns")
    assert int(dut.inc.value) == was
    await send_hz(dut, 0x80D738EA)
    assert int(dut.inc.value) == was
    await send_hz(dut, 14_104_810)
    assert int(dut.inc.value) == ddc.inc_of(14_104_810)
