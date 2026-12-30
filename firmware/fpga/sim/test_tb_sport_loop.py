"""cocotb test of rtl/sport_in.sv against rtl/sport_out.sv (tb_sport_loop.sv):
pairs taken at count 127, as every caller of sport_out.sv takes them, go
out on the line and must come back from sport_in.sv as the same pairs, in
order. sport_out.sv's pair is slot 0 (FRM low) and the slot 1 (FRM high)
after it, and the SHARC's SPORT2A sends its pairs (I, then Q: src/dsp/
main.c's buf_x[wr], buf_x[wr + 1]) the same way, its receivers' format."""
import random

import cocotb
from cocotb.clock import Clock
from cocotb.triggers import FallingEdge, RisingEdge, ReadOnly


def hx(pairs):
    return [(f"{a:08X}", f"{b:08X}") for a, b in pairs]


@cocotb.test()
async def pairs_come_back(dut):
    rnd = random.Random(5)
    pairs = [(rnd.getrandbits(32), rnd.getrandbits(32)) for _ in range(12)]
    cocotb.start_soon(Clock(dut.clk, 81.4, unit="ns").start())
    dut.w0.value = 0
    dut.w1.value = 0
    sent, got = [], []
    k = 0
    for _ in range(256 * 10):
        await FallingEdge(dut.clk)
        dut.w0.value, dut.w1.value = pairs[k]
        await RisingEdge(dut.clk)
        await ReadOnly()
        if int(dut.count.value) == 128:         # count 127 has just taken pairs[k]
            sent.append((int(dut.sent0.value), int(dut.sent1.value)))
            k += 1
        if int(dut.got.value):
            got.append((int(dut.slot0.value), int(dut.slot1.value)))
    assert sent == pairs[:len(sent)]
    want = sent[:6]
    starts = [i for i in range(len(got)) if got[i:i + len(want)] == want]
    # what came back instead: slot 0 of one pair with slot 1 of the pair before?
    late = [(s0, p1) for (s0, _), (_, p1) in zip(sent[1:], sent)]
    assert starts, ("pairs not given back whole", "sent", hx(want[:3]), "got", hx(got[:4]),
                    "slot 1 one pair late" if any(g in late for g in got) else "")
