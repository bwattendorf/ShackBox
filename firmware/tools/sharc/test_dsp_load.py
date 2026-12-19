#!/usr/bin/env python3
"""Run our SHARC program (src/dsp) in the upstream SHARC simulator and check
its load numbers: main.c's load_avg and load_max, and status.c's DB000026
and DB000027 answers.

    python3 tools/sharc/test_dsp_load.py src/build/dsp/dsp.dump [--frames N]

The program is loaded straight from build_dsp.py's dump and started at
___sharc_entry (no boot kernel: test_dsp_boot.py's job), with the
simulator's SPORT DMAs giving it a frame every PERIOD steps, its TWI (the
codecs), SPI (rf.c) and SPIB (the ARM's words). The simulator counts one
cycle an instruction, so EMUCLK (board.c's cycles()) is its step count.

Checked, once the loop runs and has done N frames (default 1700, more than
one band scope block of 1600):
- load_avg, the busy cycles a frame on average, is above 0, no more than
  load_max (the most one frame took), and below PERIOD: the loop kept up;
- every frame's busy cycles (load_max read and cleared at each frame)
  average to about load_avg (the same frames, so within 10 %);
- DB000026 and DB000027 answer 0x46 and 0x47 with load_avg and load_max
  (the ARM's drivers/dsp_load.c reads them so), and DB0001F0 clears
  load_max (set above any frame's first: it must come down).

Exit status 0 when every check passed. Nothing here touches a radio.
"""
import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import sharc_boot as B          # noqa: E402
import test_dsp_boot as T       # noqa: E402  (the simulator, fetched the first time)

S = T.S
M32 = 0xFFFFFFFF
PERIOD = 3000                   # steps a frame (the radio has 5120 cycles)

checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
    print(("ok   " if ok else "FAIL ") + what, flush=True)


class Sharc(T.Sharc):
    def get_ureg(self, c):
        """EMUCLK (group 6, register 9), the core's cycle counter that
        board.c's cycles() reads: the step count (the upstream simulator
        reads it as 0)."""
        if c & 0x7F == 0x69:
            return self.cycles & M32
        return super().get_ureg(c)


class FrameProbe:
    """At each frame (after the DMA's tick): load_max read, then cleared, so
    each reading is the busy cycles of the frame(s) done in that period."""

    def __init__(self, at, frames_at):
        self.at, self.frames_at = at, frames_at
        self.n = 0
        self.on = False
        self.rec = []
        self.f0 = 0

    def tick(self, sim):
        self.n += 1
        if self.n < PERIOD:
            return
        self.n = 0
        if self.on:
            f = sim.rd(self.frames_at)
            self.rec.append((sim.rd(self.at), f - self.f0))
            self.f0 = f
            sim.wr(self.at, 0)


def start(dump):
    """The program loaded and running its loop: (sim, syms, spib, run)"""
    T.FrameDma.PERIOD = PERIOD
    records, syms = B.read_dump(dump)
    sim = Sharc()
    for a, kind, v, _ in records:
        if kind == "i":
            sim.wr48(a, v)
        else:
            sim.wr(a, v)
    sim.goto(syms["___sharc_entry"])
    sim.iop[0x1000] = T.SpiDma([])
    sim.iop[0x4400] = S.Twi()
    sim.iop[0x1C32] = S.Dpi()
    spib = S.SpibLink()
    sim.iop[0x2800] = spib
    got = {}
    sim.tickers.append(T.FrameDma(T.source, lambda x, ch, w: got.setdefault((x, ch), []).append(w)))

    def run(steps):
        for _ in range(steps):
            sim.step()

    for _ in range(40_000_000):
        sim.step()
        if len(got.get((2, "B"), [])) >= 512:
            break
    return sim, syms, spib, run


def word(spib, sim, run, w):
    """One word from the ARM on SPIB, a byte every 60 steps; the DSP's
    bytes back"""
    out = 0
    for k in (24, 16, 8, 0):
        out = out << 8 | spib.xfer(sim, w >> k & 0xFF)
        run(60)
    run(1500)
    return out


def answer(spib, sim, run, ask, tag):
    """The DSP's answer to the debug word @ask: polls (80000000, then the
    frame clocked out with FFFFFFFF words up to the word that ends it, as
    the ARM's radio.c reads it: types 1, 2, 8 and F end a frame) until a
    word with the top byte @tag comes (the ARM's "dsp load" looks for it
    so); the last word read if none"""
    word(spib, sim, run, ask)
    w = None
    for _ in range(20):
        word(spib, sim, run, 0x80000000)
        run(3 * PERIOD)
        found = None
        for _ in range(4):
            w = word(spib, sim, run, 0xFFFFFFFF)
            if w >> 24 == tag:
                found = w
            if w >> 28 in (1, 2, 8, 0xF):
                break
        if found is not None:
            return found
    return w


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("dump")
    ap.add_argument("--frames", type=int, default=1700)
    args = ap.parse_args()
    sim, syms, spib, run = start(args.dump)
    print(f"running after {sim.cycles} steps, {sim.rd(syms['_frames'])} frames", flush=True)
    check(sim.rd(syms["_frames"]) > 0, "the loop runs")
    probe = FrameProbe(syms["_load_max"], syms["_frames"])
    sim.tickers.append(probe)
    run(200 * PERIOD)                    # past the start's set-up
    probe.f0 = sim.rd(syms["_frames"])
    probe.on = True
    run(args.frames * PERIOD)
    probe.on = False
    busy = [b for b, n in probe.rec if n == 1]
    avg, most = sim.rd(syms["_load_avg"]), sim.rd(syms["_load_max"])
    mean = sum(busy) / max(1, len(busy))
    print(f"load_avg {avg}; frame by frame: {len(busy)} frames, mean {mean:.0f}, "
          f"most {max(busy, default=0)}, of {PERIOD}", flush=True)
    check(len(busy) >= args.frames * 9 // 10, f"{len(busy)} of {args.frames} periods held one frame")
    check(0 < avg < PERIOD, f"load_avg {avg} above 0 and below the frame's {PERIOD} steps")
    check(abs(avg - mean) <= 0.1 * mean, f"load_avg {avg} within 10 % of the frames' mean {mean:.0f}")
    check(max(busy, default=0) >= avg, "the most a frame took is no less than the average")

    # the debug words, as the ARM's "dsp load" asks for them
    run(10 * PERIOD)
    w = answer(spib, sim, run, 0xDB000026, 0x46)
    check(w is not None and w >> 24 == 0x46 and w & 0xFFFFFF == sim.rd(syms["_load_avg"]),
          f"DB000026 answers 0x46 with load_avg: {w if w is None else hex(w)}")
    word(spib, sim, run, 0xDB0001F1)
    w = answer(spib, sim, run, 0xDB000027, 0x47)
    most = sim.rd(syms["_load_max"])
    check(w is not None and w >> 24 == 0x47 and 0 < w & 0xFFFFFF,
          f"DB000027 answers 0x47 with load_max: {w if w is None else hex(w)} (now {most})")
    word(spib, sim, run, 0xDB0001F1)
    big = 0x7FFFFFF                     # more than any frame here takes
    sim.wr(syms["_load_max"], big)
    word(spib, sim, run, 0xDB0001F0)
    check(sim.rd(syms["_load_max"]) < big, f"DB0001F0 clears load_max: {sim.rd(syms['_load_max'])}")
    print(f"all: {checks} checks, {failed} failed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
